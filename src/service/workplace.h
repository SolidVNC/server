// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "activity_log.h"
#include "gatekeeper.h"
#include "printing/print_desk.h"
#include "printing/print_feed.h"
#include "session_recorder.h"
#include "settings.h"
#include "shared_desktop.h"
#include "sound_feed.h"
#include "solidvnc/files/file_exchange.h"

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
 * A desktop, and the users that work on it together.
 *
 * It has all that the users share: the picture, the sound, the files, the
 * printer, the chat and the recording.
 */
class Workplace : private SharedDesktop::Listener, private FileExchangeListener {
public:
    /** A connection that uses the workplace. The functions do not wait. */
    class Member {
    public:
        virtual ~Member() = default;

        /** Get the number of the connection. */
        virtual int number() const = 0;

        /** Tell if the user is connected now. */
        virtual bool connected() const = 0;

        /** Get the name of the user for persons. */
        virtual const std::string& user() const = 0;

        /**
         * Send the text of the clipboard, if the user has the permission.
         * @param text    The text.
         * @param author  The user who sent the text. This user already has it.
         */
        virtual void sendClipboard(const std::string& text, SharedDesktop::User author) = 0;

        /**
         * Send a chat message.
         * @param text    The text.
         * @param sender  The user who wrote it, or an empty text for the person at the computer.
         * @return False if the user cannot chat.
         */
        virtual bool sendChat(const std::string& text, const std::string& sender = {}) = 0;

        /**
         * Send sound.
         * @param samples  The samples.
         */
        virtual void sendSound(const SoundSamples& samples) = 0;

        /**
         * Send files.
         * @param files  The files.
         * @return False if the user cannot get files.
         */
        virtual bool sendFiles(const std::vector<FileToSend>& files) = 0;

        /**
         * Send a print job.
         * @param file  The document with its settings.
         * @return False if the user is not connected now.
         */
        virtual bool sendPrintJob(const FileToSend& file) = 0;

        /**
         * Tell the user that the server records the session, or does not record it now.
         * Call the function again each second, because the server does not know a new client immediately.
         * @param on  True before the start of the recording, false after its end.
         * @return True one time if the program of the user possibly does not show it.
         */
        virtual bool tellRecording(bool on) = 0;

        /** End the connection. */
        virtual void stop() = 0;
    };

    /**
     * Prepare the workplace.
     * @param settings  The settings.
     * @param platform  The computer. It must exist longer than this object.
     * @param log       The activity log. It must exist longer than this object.
     * @param name      The name of the computer for the clients.
     * @param label     A part of the names of the recordings, or an empty text.
     * @param observer  Receives the events, or null. It must exist longer than this object.
     */
    Workplace(const ServerSettings& settings, Platform& platform, ActivityLog& log, const std::string& name,
              const std::string& label, ServerObserver* observer);
    ~Workplace() override;
    Workplace(const Workplace&) = delete;
    Workplace& operator=(const Workplace&) = delete;

    /** Operate the desktop in this thread until stop(). On macOS, this must be the main thread. */
    void run() { desktop_.run(); }

    /** Make run() end. Any thread can call this function. */
    void stop() { desktop_.stop(); }

    /** Get the cause if the computer has no more desktop for the users, or an empty text. */
    std::string endCause() { return platform_.endCause(); }

    /**
     * Do the work that is necessary each second and after each change of the users. Only one thread can call this
     * function. If the desktop ended, the function disconnects the users.
     */
    void maintain();

    /** Write the end of the recording, if there is one. Only the thread of maintain() can call this function. */
    void endRecording();

    /**
     * Add a connection.
     * @param member  The connection. It must call remove() before its end.
     */
    void add(Member& member);

    /**
     * Remove a connection. No other thread uses it after this function.
     * @param member  The connection.
     */
    void remove(Member& member);

    SharedDesktop& desktop() { return desktop_; }
    FileExchange& files() { return files_; }

    /** Tell if the computer can print at a client. */
    bool prints() const { return prints_.available(); }

    /** Get the connected users. */
    std::vector<GuestInfo> guests();

    /**
     * Send a chat message of the person at the computer to all users who can chat.
     * @param text  The UTF-8 text.
     * @return False if there is no such user.
     */
    bool chat(const std::string& text);

    /**
     * Send files of the person at the computer. The function does not wait for the disk.
     * @param guest  The number of the connection, or 0 for all users who can get files.
     * @param files  The files.
     * @return False if there is no such user.
     */
    bool sendFiles(int guest, const std::vector<FileToSend>& files);

    /**
     * Select if maintain() starts or stops a recording.
     * @param on  True to record.
     * @return False if there is no connected user for a recording.
     */
    bool record(bool on);

    /** Tell if the server records the session. */
    bool records() { return recorder_.active(); }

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
     * Send the chat message of a user to the other users and to the person at the computer.
     * @param author  The user.
     * @param text    The UTF-8 text.
     */
    void passChat(Member& author, const std::string& text);

    /**
     * Show a message to the person at the computer, if the settings say so.
     * @param visitor  The user.
     * @param event    The event, for example "connected".
     */
    void tellPerson(const Visitor& visitor, const std::string& event);

    /**
     * Write a problem to the log.
     * @param problem  The text.
     */
    void onProblem(const std::string& problem) override;

private:
    void onClipboard(const std::string& text, SharedDesktop::User author) override;
    void onTransfersChanged() override;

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

    /** Tell about a change of present_, and record the sound if a user hears it. */
    void presentChanged();

    /**
     * Send sound to all users who hear it.
     * @param samples  The samples.
     */
    void sendSound(const SoundSamples& samples);

    /**
     * Send a document to the user with the printer.
     * @param document  The document.
     * @return False if the user is not connected now.
     */
    bool sendPrintJob(const ReceivedDocument& document);

    /**
     * Start or stop the recording if necessary, and tell the users about it.
     * @param lock  The lock for mutex_. The function does not keep it while it uses the disk.
     */
    void updateRecording(std::unique_lock<std::mutex>& lock);

    /**
     * Stop the recording.
     * @param lock  The lock for mutex_. The function does not keep it while it uses the disk.
     */
    void stopRecording(std::unique_lock<std::mutex>& lock);

    /** Tell if a user is connected. The caller has the lock for mutex_. */
    bool inUse() const;

    const ServerSettings settings_;
    Platform& platform_;
    ActivityLog& log_;
    ServerObserver* const observer_;
    SharedDesktop desktop_;
    std::mutex mutex_;  ///< Protects members_ and recordWanted_.
    std::vector<Member*> members_;
    bool recordWanted_;  ///< Record while a user is connected.
    std::mutex presentMutex_;
    std::vector<GuestInfo> present_;  ///< The connected users.
    std::set<TransferNumber> endedTransfers_;  ///< The transfers in the log. Only the thread of files_ uses it.
    int receivedFiles_ = 0;                    ///< The files after the last message. Only the thread of files_ uses it.

    SessionRecorder recorder_;
    std::string recording_;  ///< The file of the recording. Only the thread of maintain() uses it.

    // The threads of these members use the others.
    SoundFeed sound_;
    PrintFeed prints_;
    PrintDesk* const printDesk_;  ///< files_ owns it.
    FileExchange files_;
};

}  // namespace solidvnc::server
