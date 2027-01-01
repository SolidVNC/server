// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Ask a router to send the connections from the internet to this computer.
// Refer to docs/router.md.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "solidvnc/base/endpoint.h"

namespace solidvnc::server {

/** Where the router is. */
struct RouterPath {
    std::string router;                             ///< The address of the router.
    std::string local;                              ///< The address of this computer in the network of the router.
    std::uint16_t controlPort = 5351;               ///< The port for NAT-PMP and PCP.
    Endpoint discovery{"239.255.255.250", 1900};  ///< The address that all UPnP devices listen to.
};

/** Find the router that this computer uses for the internet. */
std::optional<RouterPath> findRouter();

/** An open port of the router. */
struct PortMapping {
    Endpoint internet;              ///< The address and the port for a client on the internet.
    std::chrono::seconds lifetime;  ///< After this time, the router closes the port.
};

/** The router did not do the work. The text is for a person. */
class RouterError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

/** One method to control a router. */
class RouterProtocol {
public:
    virtual ~RouterProtocol() = default;

    /** Get the name of the method. */
    virtual const char* name() const = 0;

    /**
     * Open a port, or keep it open for a longer time.
     * @param port      The TCP port of this computer. The router can select a different port for the internet.
     * @param lifetime  The time that the port stays open.
     * @param stop      A different thread sets this value to true to end the wait.
     * @throws RouterError  The router does not answer, or it refuses.
     */
    virtual PortMapping open(std::uint16_t port, std::chrono::seconds lifetime, const std::atomic<bool>& stop) = 0;

    /**
     * Close the port again. If the router does not answer, the port closes after its lifetime.
     * @param port  The TCP port of this computer.
     */
    virtual void close(std::uint16_t port) noexcept = 0;
};

using RouterProtocols = std::vector<std::unique_ptr<RouterProtocol>>;

/**
 * Get all of the methods. The best one is the first.
 * @param path  The router.
 */
RouterProtocols routerProtocols(const RouterPath& path);

/** Make the method PCP (RFC 6887). */
std::unique_ptr<RouterProtocol> makePcp(const RouterPath& path);

/** Make the method NAT-PMP (RFC 6886). */
std::unique_ptr<RouterProtocol> makeNatPmp(const RouterPath& path);

/** Make the method UPnP, for an Internet Gateway Device. */
std::unique_ptr<RouterProtocol> makeUpnp(const RouterPath& path);

}  // namespace solidvnc::server
