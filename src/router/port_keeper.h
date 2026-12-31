// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

#include "router/router_protocol.h"

namespace solidvnc::server {

/** Keeps a port of the router open while the object exists. A thread does the work. */
class PortKeeper {
public:
    using Find = std::function<RouterProtocols()>;

    /** The result until now. All values are empty before the first result. */
    struct Status {
        Endpoint internet;    ///< The address for a client on the internet.
        std::string problem;  ///< A text for a person.

        bool operator==(const Status&) const = default;
    };

    /**
     * Start to open the port.
     * @param port     The TCP port of this computer.
     * @param changed  Called from the thread after a change of the status.
     * @param find     Makes the methods for the router of this computer. It is empty if there is no router.
     */
    explicit PortKeeper(std::uint16_t port, std::function<void()> changed = [] {}, Find find = findProtocols);

    /** Close the port. */
    ~PortKeeper();
    PortKeeper(const PortKeeper&) = delete;
    PortKeeper& operator=(const PortKeeper&) = delete;

    /** Get the result until now. Any thread can call this function. */
    Status status() const;

    /** Make the methods for the router that this computer uses. */
    static RouterProtocols findProtocols();

private:
    /** Open the port, and do it again before the router closes it. */
    void run();

    /**
     * Open the port with the first method that works.
     * @return The time until the next attempt.
     */
    std::chrono::seconds open();

    /**
     * Keep a result, and tell the owner.
     * @param status  The result.
     */
    void set(Status status);

    const std::uint16_t port_;
    const std::function<void()> changed_;
    const Find find_;
    RouterProtocols protocols_;  ///< Only the thread uses it. After a success, it has only one method.
    mutable std::mutex mutex_;   ///< Protects the status.
    std::condition_variable wake_;
    Status status_;
    std::atomic<bool> stop_{false};
    std::thread thread_;  ///< The last member, because it uses all of the others.
};

}  // namespace solidvnc::server
