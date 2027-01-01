// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// PCP and NAT-PMP. The two methods use the same port of the router, and their messages are similar.
#include <algorithm>
#include <array>

#include "router/router_protocol.h"
#include "router/udp_socket.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;
using Bytes = std::vector<std::uint8_t>;

/** The first wait for an answer. Each subsequent wait is two times longer. */
constexpr auto kFirstWait = 250ms;
constexpr int kAttempts = 4;

/**
 * Add a number, with the most important byte first.
 * @param bytes   The message.
 * @param value   The number.
 * @param length  The number of bytes.
 */
void put(Bytes& bytes, std::uint32_t value, int length) {
    while (length-- > 0) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * length)));
}

/**
 * Read a number, with the most important byte first.
 * @param bytes   The message.
 * @param at      The position.
 * @param length  The number of bytes.
 */
std::uint32_t get(const Bytes& bytes, std::size_t at, int length) {
    std::uint32_t value = 0;
    while (length-- > 0) value = value << 8 | bytes.at(at++);
    return value;
}

/**
 * Read an IPv4 address.
 * @param bytes  The message.
 * @param at     The position.
 */
std::string getAddress(const Bytes& bytes, std::size_t at) {
    std::string text;
    for (std::size_t i = 0; i < 4; ++i) text += (i == 0 ? "" : ".") + std::to_string(bytes.at(at + i));
    return text;
}

/** The part that is the same for the two methods. */
class PortControl : public RouterProtocol {
public:
    /** @param path  The router. */
    explicit PortControl(const RouterPath& path) : path_(path) {}

    void close(std::uint16_t port) noexcept override {
        try {
            const std::atomic<bool> stop{false};
            map(port, 0s, stop, 1);
        } catch (const std::exception&) {
            // The port closes after its lifetime.
        }
    }

    PortMapping open(std::uint16_t port, std::chrono::seconds lifetime, const std::atomic<bool>& stop) override {
        return map(port, lifetime, stop, kAttempts);
    }

protected:
    /**
     * Change the port of the router.
     * @param port      The TCP port of this computer.
     * @param lifetime  The time that the port stays open, or 0 to close it.
     * @param stop      True to end the wait.
     * @param attempts  The number of times to send a message.
     */
    virtual PortMapping map(std::uint16_t port, std::chrono::seconds lifetime, const std::atomic<bool>& stop, int attempts) = 0;

    /**
     * Send a message until the router answers.
     * @param message   The message.
     * @param size      The smallest size of a correct answer.
     * @param stop      True to end the wait.
     * @param attempts  The number of times to send the message.
     * @throws RouterError  There is no answer, or the router does not know this method.
     */
    Bytes ask(const Bytes& message, std::size_t size, const std::atomic<bool>& stop, int attempts) {
        auto wait = kFirstWait;
        for (int i = 0; i < attempts && !stop; ++i, wait *= 2) {
            socket_.send({path_.router, path_.controlPort}, message);
            const auto end = std::chrono::steady_clock::now() + wait;
            for (;;) {
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now());
                const auto packet = socket_.receive(left, stop);
                if (!packet) break;
                const Bytes& data = packet->data;
                // Ignore a packet from a different computer.
                if (packet->sender != Endpoint{path_.router, path_.controlPort} || data.size() < 4) continue;
                if (data[0] != message[0]) throw RouterError("The router does not know this method.");
                if (data[1] != (message[1] | 0x80)) continue;
                // The result is in two bytes for NAT-PMP. PCP sets the first of the two to 0.
                const std::uint32_t result = message[0] == 0 ? get(data, 2, 2) : data[3];
                if (result != 0) throw RouterError(refusal(result));
                if (data.size() >= size) return data;
            }
        }
        throw RouterError("The router does not answer.");
    }

    const RouterPath path_;

private:
    /**
     * Get the text for a result.
     * @param result  The number. The numbers 1 and 2 are the same for the two methods.
     */
    static std::string refusal(std::uint32_t result) {
        if (result == 1) return "The router does not know this method.";
        if (result == 2) return "The router does not permit this computer to open a port.";
        return "The router refuses, with the error " + std::to_string(result) + ".";
    }

    UdpSocket socket_;
};

/** NAT-PMP, version 0. */
class NatPmp : public PortControl {
public:
    using PortControl::PortControl;
    const char* name() const override { return "NAT-PMP"; }

protected:
    PortMapping map(std::uint16_t port, std::chrono::seconds lifetime, const std::atomic<bool>& stop, int attempts) override {
        constexpr std::uint8_t kAddress = 0;
        constexpr std::uint8_t kMapTcp = 2;
        PortMapping result{};
        if (lifetime != 0s) result.internet.host = getAddress(ask({0, kAddress}, 12, stop, attempts), 8);
        Bytes message{0, kMapTcp, 0, 0};
        put(message, port, 2);
        put(message, lifetime == 0s ? 0 : port, 2);
        put(message, static_cast<std::uint32_t>(lifetime.count()), 4);
        const Bytes answer = ask(message, 16, stop, attempts);
        if (get(answer, 8, 2) != port) throw RouterError("The router opened a different port.");
        result.internet.port = static_cast<std::uint16_t>(get(answer, 10, 2));
        result.lifetime = std::chrono::seconds(get(answer, 12, 4));
        return result;
    }
};

/** PCP, version 2. */
class Pcp : public PortControl {
public:
    explicit Pcp(const RouterPath& path) : PortControl(path) { tls::randomBytes(nonce_); }
    const char* name() const override { return "PCP"; }

protected:
    PortMapping map(std::uint16_t port, std::chrono::seconds lifetime, const std::atomic<bool>& stop, int attempts) override {
        constexpr std::uint8_t kMap = 1;
        constexpr std::uint8_t kTcp = 6;
        Bytes message{2, kMap, 0, 0};
        put(message, static_cast<std::uint32_t>(lifetime.count()), 4);
        putAddress(message, path_.local);
        message.insert(message.end(), nonce_.begin(), nonce_.end());
        message.insert(message.end(), {kTcp, 0, 0, 0});
        put(message, port, 2);
        put(message, port, 2);
        putAddress(message, "0.0.0.0");
        const Bytes answer = ask(message, 60, stop, attempts);
        if (!std::equal(nonce_.begin(), nonce_.end(), answer.begin() + 24) || get(answer, 40, 2) != port) {
            throw RouterError("The router opened a different port.");
        }
        return {{getAddress(answer, 56), static_cast<std::uint16_t>(get(answer, 42, 2))}, std::chrono::seconds(get(answer, 4, 4))};
    }

private:
    /**
     * Add an IPv4 address in the form of an IPv6 address.
     * @param bytes    The message.
     * @param address  The address.
     */
    static void putAddress(Bytes& bytes, const std::string& address) {
        bytes.insert(bytes.end(), 10, 0);
        put(bytes, 0xffff, 2);
        std::size_t at = 0;
        for (int i = 0; i < 4; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(std::stoi(address.substr(at))));
            at = address.find('.', at) + 1;
        }
    }

    std::array<std::uint8_t, 12> nonce_{};  ///< Only the program that opened a port can close it.
};

}  // namespace

std::unique_ptr<RouterProtocol> makePcp(const RouterPath& path) { return std::make_unique<Pcp>(path); }

std::unique_ptr<RouterProtocol> makeNatPmp(const RouterPath& path) { return std::make_unique<NatPmp>(path); }

}  // namespace solidvnc::server
