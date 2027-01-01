// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "activity_log.h"
#include "gatekeeper.h"
#include "settings.h"
#include "shared_desktop.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/** A connected user. */
struct GuestInfo {
    int number;  ///< The number of the connection.
    std::string user;
    std::string address;
    bool chat = false;  ///< The user can send and get chat messages.
};

/** Receives the events that a window shows. All threads of the server can call the functions. */
class ServerObserver {
public:
    virtual ~ServerObserver() = default;

    /** A user connected or disconnected. */
    virtual void onGuestsChanged() = 0;

    /**
     * There is a message for the person at the computer.
     * @param text  The message.
     */
    virtual void onNotice(const std::string& text) = 0;

    /**
     * A user wrote a chat message.
     * @param text    The UTF-8 text.
     * @param sender  The name of the user.
     * @return False if the person at the computer cannot see it.
     */
    virtual bool onChat(const std::string& text, const std::string& sender) = 0;
};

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
     * @param observer     Receives the events, or null. It must exist longer than this object.
     * @throws SettingError              An access rule is not correct.
     * @throws solidvnc::NetworkError    A different program uses the port.
     */
    VncServer(const ServerSettings& settings, Platform& platform, Doorway& doorway,
              const tls::Credentials& credentials, ActivityLog& log, const std::string& name,
              ServerObserver* observer = nullptr);
    ~VncServer() override;
    VncServer(const VncServer&) = delete;
    VncServer& operator=(const VncServer&) = delete;

    /** Get the TCP port. */
    int port() const { return listener_.port(); }

    /** Operate the server in this thread until stop(). On macOS, this must be the main thread. */
    void run();

    /** Make run() end. Any thread can call this function, but not a signal handler. */
    void stop();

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

    /**
     * Send the chat message of a user to the other users and to the person at the computer.
     * @param author  The user.
     * @param text    The UTF-8 text.
     */
    void passChat(Guest& author, const std::string& text);

    /**
     * Add a user to the list of the connected users.
     * @param guest  The user.
     */
    void addPresent(GuestInfo guest);

    /**
     * Remove a user from the list of the connected users.
     * @param number  The number of the connection.
     */
    void removePresent(int number);

    /**
     * Remember if a user can chat.
     * @param number  The number of the connection.
     * @param chat    True if the user can chat.
     */
    void setChat(int number, bool chat);

    const ServerSettings settings_;
    Platform& platform_;
    Doorway& doorway_;
    const tls::Credentials& credentials_;
    ActivityLog& log_;
    ServerObserver* const observer_;
    Gatekeeper gate_;
    TcpListener listener_;
    SharedDesktop desktop_;
    std::mutex mutex_;  ///< Protects the values up to lastNumber_.
    std::condition_variable changed_;
    std::list<std::unique_ptr<Guest>> guests_;
    bool stopped_ = false;
    int lastNumber_ = 0;  ///< The number of the newest connection.
    std::mutex presentMutex_;
    std::vector<GuestInfo> present_;  ///< The connected users.
};

}  // namespace solidvnc::server
