// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "activity_log.h"
#include "gatekeeper.h"
#include "settings.h"
#include "shared_desktop.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/**
 * Accepts connections, and gives each one a session.
 *
 * All sessions share one desktop. Each session has its own thread.
 */
class VncServer : private SharedDesktop::Listener {
public:
    static constexpr std::size_t kMaxConnections = 32;  ///< The limit protects the memory of the computer.

    /**
     * Start to listen. The server accepts connections after start().
     * @param settings     The settings.
     * @param platform     The computer. It must exist longer than this object.
     * @param doorway      Examines the users. It must exist longer than this object.
     * @param credentials  The certificate. It must exist longer than this object.
     * @param log          The activity log. It must exist longer than this object.
     * @param name         The name of the computer for the clients.
     * @throws SettingError              An access rule is not correct.
     * @throws solidvnc::NetworkError    A different program uses the port.
     */
    VncServer(const ServerSettings& settings, Platform& platform, Doorway& doorway,
              const tls::Credentials& credentials, ActivityLog& log, const std::string& name);
    ~VncServer() override;
    VncServer(const VncServer&) = delete;
    VncServer& operator=(const VncServer&) = delete;

    /** Get the TCP port. */
    int port() const { return listener_.port(); }

    /** Operate the server in this thread until stop(). On macOS, this must be the main thread. */
    void run();

    /** Make run() end. Any thread can call this function, but not a signal handler. */
    void stop();

private:
    class Guest;

    void onProblem(const std::string& problem) override;
    void onClipboard(const std::string& text, SharedDesktop::User author) override;

    /** Accept connections until stop(). */
    void acceptGuests();

    /** Remove the sessions that ended, and stop the idle ones, until stop(). */
    void watchGuests();

    /**
     * Start a session for a connection, if the rules permit it.
     * @param stream  The connection.
     */
    void welcome(std::unique_ptr<TcpStream> stream);

    /**
     * Show a message to the person at the computer, if the settings say so.
     * @param visitor  The user.
     * @param event    The event, for example "connected".
     */
    void tellPerson(const Visitor& visitor, const std::string& event);

    const ServerSettings settings_;
    Platform& platform_;
    Doorway& doorway_;
    const tls::Credentials& credentials_;
    ActivityLog& log_;
    Gatekeeper gate_;
    TcpListener listener_;
    SharedDesktop desktop_;
    std::mutex mutex_;  ///< Protects the two values below.
    std::condition_variable changed_;
    std::list<std::unique_ptr<Guest>> guests_;
    bool stopped_ = false;
};

}  // namespace solidvnc::server
