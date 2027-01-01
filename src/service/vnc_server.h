// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <future>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "activity_log.h"
#include "desktop_source.h"
#include "gatekeeper.h"
#include "settings.h"
#include "single_sign_on.h"
#include "workplace.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/files/file_exchange.h"
#include "solidvnc/rfb/server_session.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/**
 * Accepts connections, and gives each one a session.
 *
 * All sessions share one desktop, or each user has an own desktop. Each
 * session has its own thread.
 */
class VncServer {
public:
    // The limits protect the memory of the computer.
    static constexpr std::size_t kMaxConnections = 32;  ///< The connected users.
    static constexpr std::size_t kMaxWaiting = 32;      ///< The connections before the end of the sign-in.

    /**
     * Start to listen, and share one desktop. The server accepts connections in run().
     * @param settings     The settings.
     * @param platform     The computer. It must exist longer than this object.
     * @param doorway      Examines the users. It must exist longer than this object.
     * @param credentials  The certificate. It must exist longer than this object.
     * @param log          The activity log. It must exist longer than this object.
     * @param name         The name of the computer for the clients.
     * @param observer     Receives the events, or null. It must exist longer than this object.
     * @throws SettingError              An access rule is not correct.
     * @throws solidvnc::NetworkError    A different program uses the port.
     */
    VncServer(const ServerSettings& settings, Platform& platform, Doorway& doorway,
              const tls::Credentials& credentials, ActivityLog& log, const std::string& name,
              ServerObserver* observer = nullptr);

    /**
     * Start to listen, and give each user an own desktop. The other parameters are the same.
     * @param desktops  Makes the desktops. It must exist longer than this object.
     */
    VncServer(const ServerSettings& settings, DesktopSource& desktops, Doorway& doorway,
              const tls::Credentials& credentials, ActivityLog& log, const std::string& name,
              ServerObserver* observer = nullptr);
    ~VncServer();
    VncServer(const VncServer&) = delete;
    VncServer& operator=(const VncServer&) = delete;

    /** Get the TCP port. */
    int port() const { return listener_.port(); }

    /** Operate the server in this thread until stop(). On macOS, this must be the main thread. */
    void run();

    /** Make run() end. Any thread can call this function, but not a signal handler. */
    void stop();

    /**
     * Start a session for a client that did not come to the TCP port. The address rules do not apply to it.
     * @param stream   The connection. It needs no encryption, because the session adds it.
     * @param address  The text that replaces the address, for example in the log. It must have no spaces.
     */
    void welcome(std::unique_ptr<Stream> stream, const std::string& address);

    /** Get the connected users. */
    std::vector<GuestInfo> guests();

    /**
     * Disconnect a user. The function does not wait.
     * @param number  The number of the connection, or 0 for all of them.
     */
    void disconnect(int number);

    /**
     * Send a chat message of the person at the computer to all users who can chat.
     * @param text  The UTF-8 text.
     * @throws NotAvailable  There is no such user, or the text is too long.
     */
    void chat(const std::string& text);

    /**
     * Send files of the person at the computer. The function does not wait for the disk.
     * @param guest  The number of the connection, or 0 for all users who can get files.
     * @param files  The files.
     * @throws NotAvailable  There is no such user.
     */
    void sendFiles(int guest, const std::vector<FileToSend>& files);

    /**
     * Start or stop to record the session. The recording also ends when the last user disconnects.
     * @param on  True to record.
     * @throws NotAvailable  There is no connected user.
     */
    void record(bool on);

    /** Tell if the server records a session. */
    bool records();

private:
    class Guest;
    struct Place;

    /**
     * Prepare the parts that the two modes have in common. The parameters are the same as above.
     * @param desktops  Makes the desktops, or null for one shared desktop.
     */
    VncServer(const ServerSettings& settings, DesktopSource* desktops, Doorway& doorway,
              const tls::Credentials& credentials, ActivityLog& log, const std::string& name, ServerObserver* observer);

    /** Accept connections until stop(). */
    void acceptGuests();

    /**
     * Stop a connection before its sign-in, to make space for a new one. It is the oldest one of the computer with the
     * most connections. Thus a stranger who opens many connections stops only the own ones. The caller has the lock.
     */
    void dismissWaiting();

    /** Remove the sessions and the workplaces that ended, and stop the idle sessions, until stop(). */
    void watchGuests();

    /**
     * Get the workplace for a user, and make it if necessary. Call leave() at the end.
     * @param account  The user.
     * @throws NotAvailable  The user cannot have a desktop, or the server stops.
     */
    Place& enter(const Account& account);

    /** Get the options for a new session. */
    rfb::ServerOptions sessionOptions() const;

    /**
     * Tell that a session does not use a workplace now. After the last session, an own workplace ends.
     * @param place  The workplace.
     */
    void leave(Place& place);

    /**
     * End the own workplaces that have no sessions. The desktops of the users continue.
     * @param lock  The lock for mutex_. The function does not keep it while it waits.
     */
    void removePlaces(std::unique_lock<std::mutex>& lock);

    /** Get the workplaces that operate. The caller has the lock for mutex_. */
    std::vector<Workplace*> workplaces();

    const ServerSettings settings_;
    DesktopSource* const desktops_;
    Doorway& doorway_;
    const tls::Credentials& credentials_;
    ActivityLog& log_;
    const std::string name_;
    ServerObserver* const observer_;
    Gatekeeper gate_;
    SingleSignOn singleSignOn_;
    TcpListener listener_;
    /** The video functions of this computer. They come after the listener, which must not wait for them. */
    const std::shared_future<const video::VideoCodec*> video_;
    rfb::ServerScreen noScreen_{{1, 1}, {}};  ///< The picture of a session before its sign-in.
    std::mutex mutex_;  ///< Protects all of the values below.
    std::condition_variable changed_;
    std::list<Place> places_;  ///< Only watchGuests() and then run() remove items.
    Place* shared_ = nullptr;  ///< The workplace for all users, or null if each user has an own one.
    std::list<std::unique_ptr<Guest>> guests_;
    bool stopped_ = false;
    int lastNumber_ = 0;  ///< The number of the newest connection.
};

}  // namespace solidvnc::server
