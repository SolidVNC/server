// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <algorithm>
#include <cctype>
#include <optional>

#include "router/http.h"
#include "router/router_protocol.h"
#include "router/udp_socket.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

/**
 * Get the contents of the first XML element with a name. This is sufficient for the short and simple texts of a router.
 * @param text  The XML text.
 * @param name  The name of the element. The element can have a prefix, for example "u:".
 * @param from  The position for the start of the search. After it, the position is after the element.
 * @return The contents, or nothing.
 */
std::optional<std::string> element(const std::string& text, const std::string& name, std::size_t& from) {
    for (std::size_t at = text.find('<', from); at != text.npos; at = text.find('<', at + 1)) {
        const std::size_t end = text.find('>', at);
        if (end == text.npos) break;
        std::string tag = text.substr(at + 1, end - at - 1);
        tag = tag.substr(0, tag.find_first_of(" \t\r\n"));
        if (tag.substr(tag.find(':') + 1) != name || tag.starts_with("/")) continue;
        const std::size_t close = text.find("</" + tag + ">", end);
        if (close == text.npos) break;
        from = close + tag.size() + 3;
        const std::string value = text.substr(end + 1, close - end - 1);
        const std::size_t first = value.find_first_not_of(" \t\r\n");
        return first == value.npos ? std::string() : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
    }
    return std::nullopt;
}

/**
 * Get the contents of the first XML element with a name.
 * @param text  The XML text.
 * @param name  The name of the element.
 * @return The contents, or an empty text.
 */
std::string element(const std::string& text, const std::string& name) {
    std::size_t from = 0;
    return element(text, name, from).value_or("");
}

/** The router refused an action. */
class UpnpError : public RouterError {
public:
    /** @param number  The number from the router, or 0. */
    explicit UpnpError(int number)
        : RouterError("The router refuses, with the error " + std::to_string(number) + "."), code(number) {}
    const int code;
};

/** UPnP Internet Gateway Device, version 1 or 2. */
class Upnp : public RouterProtocol {
public:
    /** @param path  The router. */
    explicit Upnp(const RouterPath& path) : path_(path) {}

    const char* name() const override { return "UPnP"; }

    PortMapping open(std::uint16_t port, std::chrono::seconds lifetime, const std::atomic<bool>& stop) override {
        try {
            if (service_.empty()) find(stop);
            const std::string address = internetAddress(stop);
            add(port, lifetime, stop);
            return {{address, *opened_}, lifetime};
        } catch (const RouterError&) {
            service_.clear();
            throw;
        } catch (const std::exception& error) {
            // The router can have a different address after a new start.
            service_.clear();
            throw RouterError(error.what());
        }
    }

    void close(std::uint16_t) noexcept override {
        if (!opened_) return;
        try {
            const std::atomic<bool> stop{false};
            call("DeletePortMapping", mapping(*opened_), stop);
        } catch (const std::exception&) {
            // The port closes after its lifetime.
        }
        opened_.reset();
    }

private:
    /**
     * Find the service of the router that opens ports.
     * @param stop  True to end the wait.
     * @throws RouterError  There is no such service.
     */
    void find(const std::atomic<bool>& stop) {
        const Url page = findDescription(stop);
        const std::string description = httpRequest(page, "", "", stop).body;
        const std::string base = element(description, "URLBase");
        const Url start = base.empty() ? page : page.resolve(base);
        std::size_t from = 0;
        while (const auto service = element(description, "service", from)) {
            const std::string type = element(*service, "serviceType");
            if (type.find(":WANIPConnection:") == type.npos && type.find(":WANPPPConnection:") == type.npos) continue;
            // The type goes into a header and into XML.
            if (type.find_first_of("\"<>&\r\n") != type.npos) continue;
            control_ = start.resolve(element(*service, "controlURL"));
            // The router must not send the requests to a different computer.
            if (control_.host.host != path_.router) continue;
            service_ = type;
            try {
                // A router can have one service for each type of connection, and only one of them operates.
                static_cast<void>(internetAddress(stop));
                return;
            } catch (const RouterError&) {
                service_.clear();
            }
        }
        throw RouterError("The router has no connection to the internet.");
    }

    /**
     * Search for the router with SSDP.
     * @param stop  True to end the wait.
     * @return The page that describes the router.
     */
    Url findDescription(const std::atomic<bool>& stop) {
        UdpSocket socket;
        // Send the question to all devices, and also only to the router, because some networks lose the first type.
        for (const Endpoint& target : {path_.discovery, Endpoint{path_.router, path_.discovery.port}}) {
            for (const char* version : {"1", "2"}) {
                const std::string question =
                    "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                    "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:" + std::string(version) + "\r\n\r\n";
                socket.send(target, {reinterpret_cast<const std::uint8_t*>(question.data()), question.size()});
            }
        }
        const auto end = std::chrono::steady_clock::now() + 3s;
        for (;;) {
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now());
            const auto packet = socket.receive(left, stop);
            if (!packet) throw RouterError("The router does not answer.");
            // A different computer of the network must not act as the router.
            if (packet->sender.host != path_.router) continue;
            const std::string text(packet->data.begin(), packet->data.end());
            std::string small = text;
            std::ranges::transform(small, small.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            std::size_t at = small.find("\r\nlocation:");
            if (at == small.npos) continue;
            at = text.find_first_not_of(" \t", at + 11);
            if (at == text.npos) continue;
            const Url url = Url::parse(std::string_view(text).substr(at, text.find("\r\n", at) - at));
            if (url.host.host == path_.router) return url;
        }
    }

    /**
     * Ask the router to do an action.
     * @param action     The name of the action.
     * @param arguments  The XML elements with the arguments.
     * @param stop       True to end the wait.
     * @return The XML answer.
     * @throws UpnpError  The router refuses.
     */
    std::string call(const std::string& action, const std::string& arguments, const std::atomic<bool>& stop) {
        const std::string body =
            "<?xml version=\"1.0\"?>\r\n"
            "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
            "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" +
            action + " xmlns:u=\"" + service_ + "\">" + arguments + "</u:" + action + "></s:Body></s:Envelope>\r\n";
        const HttpAnswer answer = httpRequest(control_,
                                              "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + service_ + "#" +
                                                  action + "\"\r\n",
                                              body, stop);
        if (answer.status != 200) throw UpnpError(std::atoi(element(answer.body, "errorCode").c_str()));
        return answer.body;
    }

    /**
     * Get the address of the router on the internet.
     * @param stop  True to end the wait.
     * @throws RouterError  The router has no such address.
     */
    std::string internetAddress(const std::atomic<bool>& stop) {
        const std::string address = element(call("GetExternalIPAddress", "", stop), "NewExternalIPAddress");
        if (address.empty() || address == "0.0.0.0" || address.find_first_not_of("0123456789.") != address.npos) {
            throw RouterError("The router has no connection to the internet.");
        }
        return address;
    }

    /**
     * Make the arguments that identify an open port.
     * @param port  The port of the router.
     */
    static std::string mapping(std::uint16_t port) {
        return "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(port) +
               "</NewExternalPort><NewProtocol>TCP</NewProtocol>";
    }

    /**
     * Open a port.
     * @param port      The port of this computer.
     * @param lifetime  The time that the port stays open.
     * @param stop      True to end the wait.
     */
    void add(std::uint16_t port, std::chrono::seconds lifetime, const std::atomic<bool>& stop) {
        constexpr int kInUse = 718;
        constexpr int kOnlyPermanent = 725;
        constexpr int kMaxPorts = 10;
        auto seconds = lifetime.count();
        std::uint16_t external = opened_.value_or(port);
        for (int used = 0;;) {
            try {
                call("AddPortMapping",
                     mapping(external) + "<NewInternalPort>" + std::to_string(port) + "</NewInternalPort><NewInternalClient>" +
                         path_.local + "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>SolidVNC"
                         "</NewPortMappingDescription><NewLeaseDuration>" + std::to_string(seconds) + "</NewLeaseDuration>",
                     stop);
                opened_ = external;
                return;
            } catch (const UpnpError& error) {
                if (error.code == kOnlyPermanent && seconds != 0) {
                    seconds = 0;
                } else if (error.code == kInUse && ++used < kMaxPorts && external < 65535) {
                    ++external;  // A different computer uses this port.
                } else {
                    throw;
                }
            }
        }
    }

    const RouterPath path_;
    std::string service_;  ///< The type of the service, or an empty text before the search.
    Url control_;
    std::optional<std::uint16_t> opened_;  ///< The open port of the router.
};

}  // namespace

std::unique_ptr<RouterProtocol> makeUpnp(const RouterPath& path) { return std::make_unique<Upnp>(path); }

}  // namespace solidvnc::server
