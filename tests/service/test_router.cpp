// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <functional>
#include <mutex>
#include <thread>

#include "router/http.h"
#include "router/port_keeper.h"
#include "router/udp_socket.h"
#include "solidvnc/base/tcp_listener.h"

using namespace solidvnc;
using namespace solidvnc::server;
using namespace std::chrono_literals;

namespace {

using Bytes = std::vector<std::uint8_t>;
const std::atomic<bool> kContinue{false};

/** A router that answers UDP packets. */
class UdpRouter {
public:
    /** @param answer  Makes the answer for a packet. An empty answer sends nothing. */
    explicit UdpRouter(std::function<Bytes(const Bytes&)> answer)
        : port(socket_.listen("127.0.0.1")), thread_([this, answer = std::move(answer)] {
              while (!stop_) {
                  const auto packet = socket_.receive(1s, stop_);
                  if (!packet) continue;
                  const Bytes data = answer(packet->data);
                  if (!data.empty()) socket_.send(packet->sender, data);
              }
          }) {}
    ~UdpRouter() {
        stop_ = true;
        thread_.join();
    }

private:
    UdpSocket socket_;
    std::atomic<bool> stop_{false};

public:
    const std::uint16_t port;

private:
    std::thread thread_;
};

/** A web server that gives one answer for each connection. */
class WebRouter {
public:
    /** @param answer  Makes the full answer for a request. */
    explicit WebRouter(std::function<std::string(const std::string&)> answer)
        : thread_([this, answer = std::move(answer)] {
              while (const auto stream = listener_.accept()) {
                  std::string request;
                  std::uint8_t buffer[4096];
                  // A request with contents ends with the end of the XML text.
                  while (request.find("\r\n\r\n") == request.npos ||
                         (request.starts_with("POST") && request.find("Envelope>\r\n") == request.npos)) {
                      const std::size_t length = stream->readSome(buffer);
                      if (length == 0) break;
                      request.append(reinterpret_cast<const char*>(buffer), length);
                  }
                  const std::string text = answer(request);
                  stream->write({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
              }
          }) {}
    ~WebRouter() {
        listener_.stop();
        thread_.join();
    }

    /** Get the port. */
    std::uint16_t port() const { return listener_.port(); }

private:
    TcpListener listener_{{"127.0.0.1", 0}};
    std::thread thread_;
};

/**
 * Make the path to a router of a test.
 * @param port  The UDP port.
 */
RouterPath pathTo(std::uint16_t port) {
    return {.router = "127.0.0.1", .local = "192.168.1.7", .controlPort = port, .discovery = {"127.0.0.1", port}};
}

/**
 * Make an HTTP answer.
 * @param body    The contents.
 * @param status  The status line, without the version.
 */
std::string page(const std::string& body, const std::string& status = "200 OK") {
    return "HTTP/1.1 " + status + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

/** A UPnP router with one service that has no connection, and one that has. */
class UpnpRouter {
public:
    std::string address = "203.0.113.5";
    std::string usedPort;           ///< A different computer uses this port.
    bool onlyPermanent = false;     ///< The router does not know a lifetime.
    std::vector<std::string> open;  ///< The open ports and their lifetimes.

    /** Get the path to this router. */
    RouterPath path() const { return pathTo(search_.port); }

private:
    /**
     * Get the contents of an XML element.
     * @param text  The XML text.
     * @param name  The name.
     */
    static std::string value(const std::string& text, const std::string& name) {
        const std::size_t start = text.find("<" + name + ">") + name.size() + 2;
        return text.substr(start, text.find("</", start) - start);
    }

    /**
     * Answer a request.
     * @param request  The HTTP request.
     */
    std::string answer(const std::string& request) {
        if (request.starts_with("GET /desc.xml ")) {
            const std::string description =
                "<root><device><serviceList><service><serviceType>urn:schemas-upnp-org:service:WANPPPConnection:1</serviceType>"
                "<controlURL>/ppp</controlURL></service><service>\n <serviceType> urn:schemas-upnp-org:service:WANIPConnection:1 "
                "</serviceType><controlURL>ctl/ip</controlURL></service></serviceList></device></root>";
            // Many routers use this form.
            char size[16];
            std::snprintf(size, sizeof size, "%zx", description.size() - 10);
            return "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + std::string(size) + "\r\n" +
                   description.substr(0, description.size() - 10) + "\r\na\r\n" + description.substr(description.size() - 10) +
                   "\r\n0\r\n\r\n";
        }
        const auto fault = [](int code) {
            return page("<s:Fault><errorCode>" + std::to_string(code) + "</errorCode></s:Fault>", "500 Internal Server Error");
        };
        if (request.starts_with("POST /ppp ")) return fault(501);
        if (!request.starts_with("POST /ctl/ip ")) return page("", "404 Not Found");
        const std::string port = value(request, "NewExternalPort");
        if (request.find("#GetExternalIPAddress\"") != request.npos) {
            return page("<u:GetExternalIPAddressResponse><NewExternalIPAddress>" + address + "</NewExternalIPAddress>");
        }
        if (request.find("#DeletePortMapping\"") != request.npos) {
            std::erase_if(open, [&](const std::string& entry) { return entry.starts_with(port + " "); });
            return page("");
        }
        const std::string lifetime = value(request, "NewLeaseDuration");
        if (port == usedPort) return fault(718);
        if (onlyPermanent && lifetime != "0") return fault(725);
        open.push_back(port + " " + value(request, "NewInternalClient") + ":" + value(request, "NewInternalPort") + " " + lifetime);
        return page("<u:AddPortMappingResponse/>");
    }

    WebRouter web_{[this](const std::string& request) { return answer(request); }};
    UdpRouter search_{[this](const Bytes& question) -> Bytes {
        if (!std::string(question.begin(), question.end()).starts_with("M-SEARCH * HTTP/1.1\r\n")) return {};
        const std::string text =
            "HTTP/1.1 200 OK\r\nST: x\r\nLocation: http://127.0.0.1:" + std::to_string(web_.port()) + "/desc.xml\r\n\r\n";
        return {text.begin(), text.end()};
    }};
};

/** Answer as a NAT-PMP router. It opens the port 40000. */
Bytes answerNatPmp(const Bytes& question) {
    if (question[0] != 0) return {0, static_cast<std::uint8_t>(question[1] | 0x80), 0, 1, 0, 0, 0, 0};
    if (question[1] == 0) return {0, 128, 0, 0, 0, 0, 0, 1, 203, 0, 113, 9};
    return {0, 130, 0, 0, 0, 0, 0, 1, question[4], question[5], 40000 >> 8, 40000 & 0xff, 0, 0, 0, 120};
}

}  // namespace

TEST_CASE("NAT-PMP opens a port") {
    const UdpRouter router(answerNatPmp);
    const PortMapping mapping = makeNatPmp(pathTo(router.port))->open(5900, 1h, kContinue);
    CHECK(mapping.internet == Endpoint{"203.0.113.9", 40000});
    CHECK(mapping.lifetime == 120s);
}

TEST_CASE("PCP opens a port") {
    Bytes question;
    {
        const UdpRouter router([&](const Bytes& data) {
            question = data;
            Bytes answer = data;
            answer[1] |= 0x80;
            answer[3] = 0;
            answer[42] = 0x12;
            answer[43] = 0x34;
            const std::uint8_t address[] = {203, 0, 113, 7};
            std::copy(std::begin(address), std::end(address), answer.begin() + 56);
            return answer;
        });
        const PortMapping mapping = makePcp(pathTo(router.port))->open(5900, 1h, kContinue);
        CHECK(mapping.internet == Endpoint{"203.0.113.7", 0x1234});
        CHECK(mapping.lifetime == 1h);
    }
    REQUIRE(question.size() == 60);
    CHECK(Bytes(question.begin() + 18, question.begin() + 24) == Bytes{0xff, 0xff, 192, 168, 1, 7});
    CHECK(question[36] == 6);
}

TEST_CASE("PCP finds that the router knows only NAT-PMP, or refuses") {
    const UdpRouter old(answerNatPmp);
    CHECK_THROWS_WITH_AS(makePcp(pathTo(old.port))->open(5900, 1h, kContinue), "The router does not know this method.", RouterError);
    const UdpRouter closed([](const Bytes& data) { return Bytes{2, static_cast<std::uint8_t>(data[1] | 0x80), 0, 2}; });
    CHECK_THROWS_WITH_AS(makePcp(pathTo(closed.port))->open(5900, 1h, kContinue),
                         "The router does not permit this computer to open a port.", RouterError);
}

TEST_CASE("UPnP opens and closes a port") {
    UpnpRouter router;
    const auto upnp = makeUpnp(router.path());
    SUBCASE("the same port") {
        CHECK(upnp->open(5900, 1h, kContinue).internet == Endpoint{"203.0.113.5", 5900});
        CHECK(router.open == std::vector<std::string>{"5900 192.168.1.7:5900 3600"});
    }
    SUBCASE("a different computer uses the port") {
        router.usedPort = "5900";
        CHECK(upnp->open(5900, 1h, kContinue).internet == Endpoint{"203.0.113.5", 5901});
    }
    SUBCASE("the router does not know a lifetime") {
        router.onlyPermanent = true;
        upnp->open(5900, 1h, kContinue);
        CHECK(router.open == std::vector<std::string>{"5900 192.168.1.7:5900 0"});
    }
    upnp->close(5900);
    CHECK(router.open.empty());
}

TEST_CASE("the port stays open while the keeper exists") {
    UpnpRouter router;
    bool isPrivate = false;
    SUBCASE("a router with an address on the internet") {}
    SUBCASE("a router behind a different router") {
        isPrivate = true;
        router.address = "100.64.3.4";
    }
    {
        std::atomic<int> changes{0};
        const PortKeeper keeper(5900, [&] { ++changes; }, [&] {
            RouterProtocols protocols;
            protocols.push_back(makeUpnp(router.path()));
            return protocols;
        });
        for (int i = 0; i < 100 && changes == 0; ++i) std::this_thread::sleep_for(50ms);
        CHECK(keeper.status().internet == (isPrivate ? Endpoint{} : Endpoint{"203.0.113.5", 5900}));
        CHECK(keeper.status().problem.empty() != isPrivate);
    }
    CHECK(router.open.empty());
}

TEST_CASE("the keeper ends fast when no router answers") {
    const UdpRouter router([](const Bytes&) { return Bytes{}; });
    const auto start = std::chrono::steady_clock::now();
    {
        const PortKeeper keeper(5900, [] {}, [&] { return routerProtocols(pathTo(router.port)); });
        std::this_thread::sleep_for(200ms);
    }
    CHECK(std::chrono::steady_clock::now() - start < 3s);
}

TEST_CASE("the address of a page") {
    const Url url = Url::parse("http://192.168.1.1:5000/a/root.xml");
    CHECK(url.host == Endpoint{"192.168.1.1", 5000});
    CHECK(url.path == "/a/root.xml");
    CHECK(url.resolve("/ctl").path == "/ctl");
    CHECK(url.resolve("ctl").path == "/a/ctl");
    CHECK(url.resolve("http://192.168.1.2/x").host == Endpoint{"192.168.1.2", 80});
    CHECK(Url::parse("http://10.0.0.1").path == "/");
    for (const char* wrong : {"https://10.0.0.1/", "http://router/", "http://10.0.0.1/a b", "http://10.0.0.1/a\r\nX: 1", "http://10.0.0.1:x/", ""}) {
        CAPTURE(wrong);
        CHECK_THROWS_AS(Url::parse(wrong), std::invalid_argument);
    }
}

TEST_CASE("a wrong answer of a web server is an error") {
    for (const char* text : {"", "HTTP/1.1 200 OK\r\nContent-Length: 50\r\n\r\nshort", "HTTP/1.1 200 OK\r\nContent-Length: x\r\n\r\n",
                             "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffffffffffff\r\nx", "\r\n\r\n"}) {
        CAPTURE(text);
        const WebRouter router([&](const std::string&) { return std::string(text); });
        CHECK_THROWS(httpRequest({{"127.0.0.1", router.port()}}, "", "", kContinue));
    }
}
