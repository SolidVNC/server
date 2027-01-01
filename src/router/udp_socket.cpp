// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "router/udp_socket.h"

#ifdef _WIN32
#include <winsock.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <stdexcept>

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

#ifdef _WIN32
using socklen_t = int;
using Handle = SOCKET;
#else
using Handle = int;
/** Closes a socket. */
void closesocket(int handle) { ::close(handle); }
#endif

/**
 * Change an address to the form of the system.
 * @param endpoint  The numeric address and the port.
 */
sockaddr_in toSystem(const Endpoint& endpoint) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(endpoint.port);
    address.sin_addr.s_addr = inet_addr(endpoint.host.c_str());
    return address;
}

/**
 * Get the address of this end of a socket.
 * @param handle  The socket.
 */
Endpoint ownAddress(std::intptr_t handle) {
    sockaddr_in address{};
    socklen_t size = sizeof address;
    if (getsockname(static_cast<Handle>(handle), reinterpret_cast<sockaddr*>(&address), &size) != 0) return {};
    return {inet_ntoa(address.sin_addr), ntohs(address.sin_port)};
}

}  // namespace

UdpSocket::UdpSocket() {
#ifdef _WIN32
    static const int started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(1, 1), &data);
    }();
    if (started != 0) throw std::runtime_error("The computer has no network.");
#endif
    handle_ = static_cast<std::intptr_t>(socket(AF_INET, SOCK_DGRAM, 0));
    if (handle_ == -1) throw std::runtime_error("The computer has no network.");
}

UdpSocket::~UdpSocket() { closesocket(static_cast<Handle>(handle_)); }

std::uint16_t UdpSocket::listen(const std::string& address) {
    const sockaddr_in local = toSystem({address, 0});
    if (bind(static_cast<Handle>(handle_), reinterpret_cast<const sockaddr*>(&local), sizeof local) != 0) {
        throw std::runtime_error("The system does not permit the address " + address + ".");
    }
    return ownAddress(handle_).port;
}

void UdpSocket::send(const Endpoint& target, std::span<const std::uint8_t> data) {
    const sockaddr_in address = toSystem(target);
    sendto(static_cast<Handle>(handle_), reinterpret_cast<const char*>(data.data()), static_cast<int>(data.size()), 0,
           reinterpret_cast<const sockaddr*>(&address), sizeof address);
}

std::optional<Packet> UdpSocket::receive(std::chrono::milliseconds timeout, const std::atomic<bool>& stop) {
    constexpr auto kPace = 100ms;
    const auto end = std::chrono::steady_clock::now() + timeout;
    const auto handle = static_cast<Handle>(handle_);
    while (!stop) {
        const auto left = std::chrono::duration_cast<std::chrono::microseconds>(end - std::chrono::steady_clock::now());
        if (left <= 0us) break;
        timeval wait{0, static_cast<decltype(timeval::tv_usec)>(std::min<std::chrono::microseconds>(left, kPace).count())};
        fd_set set;
        FD_ZERO(&set);
        FD_SET(handle, &set);
        if (select(static_cast<int>(handle) + 1, &set, nullptr, nullptr, &wait) <= 0) continue;
        Packet packet;
        packet.data.resize(2048);
        sockaddr_in sender{};
        socklen_t size = sizeof sender;
        const auto length = recvfrom(handle, reinterpret_cast<char*>(packet.data.data()), static_cast<int>(packet.data.size()),
                                     0, reinterpret_cast<sockaddr*>(&sender), &size);
        // There is an error if the other computer refused the last packet.
        if (length < 0) continue;
        packet.data.resize(static_cast<std::size_t>(length));
        packet.sender = {inet_ntoa(sender.sin_addr), ntohs(sender.sin_port)};
        return packet;
    }
    return std::nullopt;
}

std::string UdpSocket::localAddressFor(const std::string& destination) {
    const UdpSocket udp;
    // UDP selects a route, but it makes no connection. Each port is correct.
    const sockaddr_in address = toSystem({destination, 9});
    if (connect(static_cast<Handle>(udp.handle_), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) return {};
    return ownAddress(udp.handle_).host;
}

}  // namespace solidvnc::server
