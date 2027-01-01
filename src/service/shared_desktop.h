// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "input_control.h"
#include "session_effects.h"
#include "settings.h"
#include "solidvnc/rfb/server_screen.h"
#include "solidvnc/server/platform.h"
#include "work_queue.h"

namespace solidvnc::server {

/**
 * The desktop that all users see and control together.
 *
 * It reads the screen only while a user is connected. One thread reads the
 * screen. The thread in run() sends the input and makes the changes to the
 * computer, because Windows and macOS connect them to one thread. On macOS,
 * this must be the main thread.
 */
class SharedDesktop {
public:
    using User = InputControl::User;

    /** Receives the events of the desktop. Two threads can call the functions. */
    class Listener {
    public:
        virtual ~Listener() = default;

        /**
         * A part of the work failed, but the server continues.
         * @param problem  The text for the log.
         */
        virtual void onProblem(const std::string& problem) = 0;

        /**
         * There is new text on the clipboard.
         * @param text    The text.
         * @param author  The user who sent the text, or 0 for a program of the computer.
         */
        virtual void onClipboard(const std::string& text, User author) = 0;
    };

    /**
     * Prepare the desktop.
     * @param platform  The computer. It must exist longer than this object.
     * @param settings  The settings.
     * @param name      The name of the computer for the clients.
     * @param listener  Receives the events. It must exist longer than this object.
     */
    SharedDesktop(Platform& platform, const ServerSettings& settings, std::string name, Listener& listener);
    ~SharedDesktop();
    SharedDesktop(const SharedDesktop&) = delete;
    SharedDesktop& operator=(const SharedDesktop&) = delete;

    /** Send the input and make the changes, until stop(). */
    void run();

    /** Make run() end. Any thread can call this function. */
    void stop();

    /** Get the picture for the sessions. */
    rfb::ServerScreen& screen() { return screen_; }

    /**
     * Add a user. The function waits for the first picture, and the system can
     * ask the person at the computer for a permission at this time.
     * @param permission  The permissions of the user.
     * @return The number of the user.
     * @throws std::runtime_error  The server cannot read the screen.
     */
    User join(Permission permission);

    /**
     * Remove a user.
     * @param user  The user.
     */
    void leave(User user);

    /**
     * Press or release a key. The function does not wait.
     * @param user    The user.
     * @param keysym  The X11 key symbol.
     * @param down    True to press the key.
     */
    void key(User user, std::uint32_t keysym, bool down);

    /**
     * Move the pointer. The function does not wait.
     * @param user      The user.
     * @param position  The position in the picture.
     * @param buttons   All buttons that are down.
     */
    void pointer(User user, Point position, unsigned buttons);

    /**
     * Change the text of the clipboard. The function does not wait.
     * @param user  The user, who has the permission for the clipboard.
     * @param text  The UTF-8 text.
     */
    void setClipboard(User user, const std::string& text);

    /**
     * Show in the name of the computer if the server records the session. Each client shows the name.
     * @param on  True while there is a recording.
     */
    void showRecording(bool on);

private:
    /** Give the name to the sessions, with the warnings. */
    void showName();

    /**
     * Report a problem, but not the same one many times.
     * @param problem  The text.
     */
    void report(const std::string& problem);

    /** Get the input of the system, and open it the first time. */
    InputControl& input();

    /**
     * Start the changes for one more user.
     * @param user        Gets the number of the user.
     * @param permission  The permissions of the user.
     */
    void addUser(User& user, Permission permission);

    /** Give new text on the clipboard to the listener, and a new shape of the pointer to the sessions. */
    void lookAtDesktop();

    /** Select how frequently the queue looks at the events of the system. */
    void selectPace();

    /** Read the screen while there are users. The function has its own thread. */
    void readScreen();

    /**
     * Give a picture to the sessions.
     * @param image  The picture.
     */
    void show(const Image& image);

    Platform& platform_;
    const ServerSettings settings_;
    const std::string name_;
    Listener& listener_;
    rfb::ServerScreen screen_;

    WorkQueue queue_;

    // Only the thread in run() uses these objects.
    SessionEffects effects_;
    std::unique_ptr<InputSender> sender_;
    std::unique_ptr<InputControl> input_;
    std::unique_ptr<Clipboard> clipboard_;
    std::unique_ptr<PointerWatch> pointer_;  ///< It exists only while there are users.

    std::vector<Rect> monitors_;  ///< The monitors in screen_. Only the screen thread uses this list.

    std::mutex mutex_;  ///< Protects all of the values below.
    std::condition_variable changed_;
    int viewers_ = 0;           ///< The users that need the picture.
    bool hasPicture_ = false;   ///< There is a picture since the first of these users.
    std::string cause_;         ///< The reason why there is no picture.
    std::string lastProblem_;
    std::string warning_;       ///< The part of the name after name_.
    bool recorded_ = false;     ///< The server records the session.
    bool stopped_ = false;

    std::thread reader_;
};

}  // namespace solidvnc::server
