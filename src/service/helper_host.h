// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "file_messages.h"
#include "helper_channel.h"
#include "input_control.h"
#include "solidvnc/server/platform.h"
#include "sound_feed.h"
#include "work_queue.h"

namespace solidvnc::server {

/**
 * The work of the helper program: it does on its desktop what the service asks.
 *
 * At the end of the connection, it releases all keys and ends all changes.
 */
class HelperHost {
public:
    /**
     * Prepare the helper.
     * @param platform  The computer. It must exist longer than this object.
     * @param stream    The connection to the service.
     */
    HelperHost(Platform& platform, std::unique_ptr<Stream> stream);
    ~HelperHost();
    HelperHost(const HelperHost&) = delete;
    HelperHost& operator=(const HelperHost&) = delete;

    /** Work until the service ends the connection. On macOS, this must be the main thread. */
    void run();

    /** Make run() end. Any thread can call this function. */
    void stop() { channel_.close(); }

private:
    /** Receive the messages until the end. The function has its own thread. */
    void receive();

    /**
     * Use one message.
     * @param frame  The message.
     */
    void use(Frame frame);

    /**
     * Do the work of a request, and send the answer.
     * @param frame  The message.
     */
    void answer(Frame& frame);

    /**
     * Do the work of a request.
     * @param action  The work.
     * @param frame   The parameters.
     * @return False for the answer No.
     */
    bool perform(Action action, Frame& frame);

    /**
     * Type a password and Enter, if the computer is locked.
     * @param password  The UTF-8 text.
     * @return False if the computer is not locked.
     */
    bool unlock(std::string password);

    /** Get the input of the system, and open it the first time. */
    InputControl& input();

    /** Read the screen when the service asks. The function has its own thread. */
    void readScreen();

    /**
     * Send the rows that are different from the last picture.
     * @param image  The new picture.
     */
    void sendRows(const Image& image);

    /** Send new text of the clipboard and a new shape of the pointer to the service. */
    void lookAtDesktop();

    /** Select how frequently the queue looks at the events of the system. */
    void selectPace();

    Platform& platform_;
    Channel channel_;
    WorkQueue queue_;

    // Only the thread in run() uses these objects.
    std::unique_ptr<InputSender> sender_;
    std::unique_ptr<InputControl> input_;
    InputControl::User user_ = 0;
    Point position_;
    unsigned buttons_ = 0;
    std::unique_ptr<Clipboard> clipboard_;
    std::unique_ptr<PointerWatch> pointer_;
    std::map<EffectEntry::Kind, std::unique_ptr<SessionEffect>> effects_;

    // Only the screen thread uses this picture.
    Image last_;

    std::mutex mutex_;  ///< Protects all of the values below.
    std::condition_variable changed_;
    bool active_ = false;    ///< The service wants the screen.
    bool restart_ = false;   ///< Send the full picture.
    bool directX_ = true;
    std::optional<std::chrono::milliseconds> grab_;
    bool ended_ = false;

    // Only the thread in receive() uses the desk.
    FileResultSender fileResults_;
    std::unique_ptr<FileDesk> files_;

    std::vector<std::thread> questions_;
    SoundFeed sound_;
    std::thread screenThread_;
    std::thread receiveThread_;
};

}  // namespace solidvnc::server
