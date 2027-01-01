// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "activity_log.h"
#include "gatekeeper.h"
#include "printing/print_desk.h"
#include "printing/print_feed.h"
#include "session_recorder.h"
#include "settings.h"
#include "shared_desktop.h"
#include "single_sign_on.h"
#include "sound_feed.h"
#include "solidvnc/base/tcp_listener.h"
#include "solidvnc/files/file_exchange.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/** A connected user. */
struct GuestInfo {
    int number;  ///< The number of the connection.
    std::string user;
    std::string address;
    Feature features = Feature::None;  ///< The functions between two SolidVNC computers that the user has.
    PeerNumber filePeer = 0;           ///< The number of the connection at the file exchange.
    bool records = false;              ///< The user records the session.
    Printer printer{};                 ///< The printer of the user. Its name is empty if there is none.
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

    /**
     * The file transfers changed.
     * @param transfers  The transfers that did not end.
     */
    virtual void onTransfers(const std::vector<FileTransfer>& transfers) = 0;
};

/**
 * Accepts connections, and gives each one a session.
 *
 * All sessions share one desktop. Each session has its own thread.
 */
class VncServer : private SharedDesktop::Listener, private FileExchangeListener {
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

    /** Tell if the server records the session. */
    bool records() { return recorder_.active(); }

private:
    class Guest;

    void onProblem(const std::string& problem) override;
    void onClipboard(const std::string& text, SharedDesktop::User author) override;
    void onTransfersChanged() override;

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
     * Show a message to the person at the computer, if the settings say so.
     * @param text  The message.
     */
    void tellPerson(const std::string& text);

    /**
     * Write the end of a file transfer to the log.
     * @param transfer  The transfer.
     */
    void onTransferEnded(const FileTransfer& transfer);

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

    /** Tell about a change of present_, and record the sound if a user hears it. */
    void presentChanged();

    /**
     * Send sound to all users who hear it.
     * @param samples  The samples.
     */
    void sendSound(const SoundSamples& samples);

    /**
     * Remember which functions a user has.
     * @param number    The number of the connection.
     * @param features  The functions.
     */
    void setFeatures(int number, Feature features);

    /**
     * Remember if a user records the session, and tell the person at the computer.
     * @param number  The number of the connection.
     * @param on      True while the user records.
     */
    void setRecords(int number, bool on);

    /**
     * Keep the printer of a user.
     * @param number   The number of the connection.
     * @param printer  The printer.
     */
    void setPrinter(int number, const Printer& printer);

    /**
     * Send a document to the user with the printer.
     * @param document  The document.
     * @return False if the user is not connected now.
     */
    bool sendPrintJob(const ReceivedDocument& document);

    /**
     * Start or stop the recording if necessary, and tell the users about it.
     * Only the thread of watchGuests() calls this function.
     * @param lock  The lock for mutex_. The function does not keep it while it uses the disk.
     */
    void updateRecording(std::unique_lock<std::mutex>& lock);

    /**
     * Stop the recording.
     * @param lock  The lock for mutex_. The function does not keep it while it uses the disk.
     */
    void stopRecording(std::unique_lock<std::mutex>& lock);

    const ServerSettings settings_;
    Platform& platform_;
    Doorway& doorway_;
    const tls::Credentials& credentials_;
    ActivityLog& log_;
    ServerObserver* const observer_;
    Gatekeeper gate_;
    SingleSignOn singleSignOn_;
    TcpListener listener_;
    SharedDesktop desktop_;
    std::mutex mutex_;  ///< Protects the values up to lastNumber_.
    std::condition_variable changed_;
    std::list<std::unique_ptr<Guest>> guests_;
    bool stopped_ = false;
    bool recordWanted_;  ///< Record while a user is connected.
    int lastNumber_ = 0;  ///< The number of the newest connection.
    std::mutex presentMutex_;
    std::vector<GuestInfo> present_;  ///< The connected users.
    std::set<TransferNumber> endedTransfers_;  ///< The transfers in the log. Only the thread of files_ uses it.
    int receivedFiles_ = 0;                    ///< The files after the last message. Only the thread of files_ uses it.

    SessionRecorder recorder_;
    std::string recording_;  ///< The file of the recording. Only watchGuests() uses it.

    // The threads of these members use the others.
    SoundFeed sound_;
    PrintFeed prints_;
    PrintDesk* const printDesk_;  ///< files_ owns it.
    FileExchange files_;
};

}  // namespace solidvnc::server
