// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/endpoint.h"

namespace solidvnc::server {

/** A UDP packet from a different computer. */
struct Packet {
    Endpoint sender;
    std::vector<std::uint8_t> data;
};

/** Sends and receives UDP packets with IPv4. */
class UdpSocket {
public:
    /** @throws std::runtime_error  The system has no network. */
    UdpSocket();
    ~UdpSocket();
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    /**
     * Accept packets at a port of this computer. A socket that sends first does not need this.
     * @param address  The numeric address.
     * @return The port that the system selected.
     */
    std::uint16_t listen(const std::string& address);

    /**
     * Send a packet. If the network loses it, there is no error.
     * @param target  The numeric address and the port.
     * @param data    The contents.
     */
    void send(const Endpoint& target, std::span<const std::uint8_t> data);

    /**
     * Wait for a packet.
     * @param timeout  The maximum time.
     * @param stop     A different thread sets this value to true to end the wait.
     * @return The packet, or nothing.
     */
    std::optional<Packet> receive(std::chrono::milliseconds timeout, const std::atomic<bool>& stop);

    /**
     * Get the address of this computer that the system uses for a destination. The function sends no data.
     * @param destination  The numeric address of the other computer.
     * @return The address, or an empty text if there is no route.
     */
    static std::string localAddressFor(const std::string& destination);

private:
    std::intptr_t handle_;
};

}  // namespace solidvnc::server
