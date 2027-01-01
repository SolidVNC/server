// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "control/local_socket.h"
#include "control/message.h"

namespace solidvnc::server {

/** What the window can see and change. Many threads can call the functions at the same time. */
class ControlTarget {
public:
    virtual ~ControlTarget() = default;

    /** Get the state, as a message with the type "state". */
    virtual ControlMessage state() = 0;

    /**
     * Get the settings, as a message with the type "settings".
     * @param administrator  False to hide the secret values.
     */
    virtual ControlMessage settings(bool administrator) = 0;

    /**
     * Change some settings.
     * @param change  The new values. The settings that it does not contain stay the same.
     * @throws std::exception  A value is not correct. Then no setting changes.
     */
    virtual void change(const ControlMessage& change) = 0;

    /**
     * Disconnect a user.
     * @param guest  The number of the connection, or 0 for all of them.
     */
    virtual void disconnect(int guest) = 0;

    /**
     * Send a chat message of the person at the computer to the connected users.
     * @param text  The UTF-8 text.
     * @throws std::exception  Nobody can get it.
     */
    virtual void chat(const std::string& text) = 0;

    /**
     * Send files of the person at the computer. The function does not wait for the disk.
     * @param guest  The number of a user, or 0 for all users who can get files.
     * @param files  The path of each file, and its name for the other computer.
     * @throws std::exception  Nobody can get them.
     */
    virtual void sendFiles(int guest, const std::vector<std::pair<std::string, std::string>>& files) = 0;

    /**
     * Start or stop to record the session.
     * @param on  True to record.
     * @throws std::exception  Nobody is connected.
     */
    virtual void record(bool on) = 0;

    /**
     * Ask the gateway for a new one-time code, or remove the current one.
     * @param on  True for a new code. The state gives it later.
     * @throws std::exception  There is no connection to a gateway.
     */
    virtual void useOneTimeCode(bool on) = 0;

    /**
     * Tell if a user is the person at the computer. Only this person can chat and send files.
     * @param login  The user, from LocalConnection.
     */
    virtual bool atComputer(std::uint32_t login) = 0;

    /**
     * Stop the server.
     * @throws std::exception  Only the system can stop a service.
     */
    virtual void stop() = 0;
};

/** Answers the windows and the commands that connect to the server on this computer. */
class ControlServer {
public:
    static constexpr std::size_t kMaxConnections = 16;  ///< The limit protects the memory of the computer.

    /**
     * Start to accept connections.
     * @param address  The address from controlAddress().
     * @param mode     The mode of the server.
     * @param target   The server. It must exist longer than this object.
     * @throws AlreadyOperates     A different server uses the address.
     * @throws std::runtime_error  The system does not permit the address.
     */
    ControlServer(const std::string& address, ServerMode mode, ControlTarget& target);
    ~ControlServer();
    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    /** Send the state to the windows, if it changed. The function does not wait. */
    void stateChanged();

    /**
     * Send a text that the windows show to the person at the computer. The function does not wait.
     * @param text  The text.
     */
    void tell(const std::string& text);

    /**
     * Send a chat message to the windows of the person at the computer. The function does not wait.
     * @param text    The UTF-8 text.
     * @param sender  The user who wrote it.
     * @return False if there is no such window.
     */
    bool chat(const std::string& text, const std::string& sender);

    /**
     * Show the file transfers in the windows of the person at the computer. The function does not wait.
     * @param transfers  The message "transfers".
     */
    void showTransfers(const ControlMessage& transfers);

private:
    class Connection;

    /** Accept connections until the end of this object. */
    void accept();

    /**
     * Do some work for each connection.
     * @param action  The work. It must not wait.
     */
    void forEach(const std::function<void(Connection&)>& action);

    ControlTarget& target_;
    LocalListener listener_;
    std::mutex mutex_;  ///< Protects the list.
    std::list<std::unique_ptr<Connection>> connections_;
    std::thread thread_;
};

}  // namespace solidvnc::server
