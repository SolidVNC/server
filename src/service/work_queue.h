// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/**
 * The work for the thread that owns the desktop.
 *
 * Windows and macOS connect the input and many changes to one thread. Other
 * threads give their work to this queue. On macOS, run() must operate in the
 * main thread.
 */
class WorkQueue {
public:
    using Task = std::function<void()>;

    /** How frequently run() looks at the events of the system when there is no work. */
    enum class Pace {
        Sleep,  ///< Never. There is only work from other threads.
        Slow,   ///< For the clipboard.
        Fast,   ///< For changes such as an input hook.
    };

    /**
     * Prepare the queue.
     * @param platform  The computer. It must exist longer than this object.
     * @param problem   Receives the message of each exception.
     * @param idle      The function that run() calls after the events of the system.
     */
    WorkQueue(Platform& platform, std::function<void(const std::string&)> problem, Task idle);

    /**
     * Add work. Any thread can call this function.
     * @param task  The work.
     * @return False if the queue stopped, and does not do the work.
     */
    bool post(Task task);

    /**
     * Change the pace. Any thread can call this function.
     * @param pace  The new pace.
     */
    void setPace(Pace pace);

    /** Do the work until stop(). */
    void run();

    /** Make run() end. Any thread can call this function. */
    void stop();

    /**
     * Do a part of the work, and report an exception.
     * @param action  The work.
     */
    void attempt(const Task& action);

private:
    Platform& platform_;
    const std::function<void(const std::string&)> problem_;
    const Task idle_;
    std::mutex mutex_;  ///< Protects all of the values below.
    std::condition_variable changed_;
    std::deque<Task> tasks_;
    Pace pace_ = Pace::Sleep;
    bool stopped_ = false;
};

}  // namespace solidvnc::server
