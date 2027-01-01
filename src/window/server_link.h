// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <afxwin.h>

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

#include "control/control_client.h"

namespace solidvnc::server {

/**
 * Follows the state of the server on this computer.
 *
 * A thread connects to the service, or to the server that the current user
 * started. It connects again after the server started again. The window gets a
 * message for each new event, and then calls next().
 */
class ServerLink {
public:
    /** What the thread found. */
    struct Event {
        std::optional<ServerMode> mode;  ///< Empty if no server operates.
        ControlMessage message;          ///< A "state", an "event" or a "chat" message. Empty if no server operates.
    };

    /**
     * Start the thread.
     * @param window   Gets the message.
     * @param message  The number of the message.
     */
    ServerLink(HWND window, UINT message);
    ~ServerLink();
    ServerLink(const ServerLink&) = delete;
    ServerLink& operator=(const ServerLink&) = delete;

    /** Get the oldest event, or nothing. */
    std::optional<Event> next();

private:
    /** Follow the server until the end of this object. */
    void follow();

    /**
     * Keep an event for the window.
     * @param event  The event.
     */
    void tell(Event event);

    const HWND window_;
    const UINT message_;
    std::mutex mutex_;  ///< Protects the values below.
    std::condition_variable changed_;
    std::deque<Event> events_;
    std::shared_ptr<ControlClient> client_;
    bool stopped_ = false;
    std::thread thread_;
};

/**
 * Send one request to the server, and wait for the answer.
 * @param mode     The server.
 * @param request  The request.
 * @throws std::runtime_error  There is no server, or it refused the request.
 */
ControlMessage askServer(ServerMode mode, const ControlMessage& request);

}  // namespace solidvnc::server
