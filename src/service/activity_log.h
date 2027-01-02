// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace solidvnc::server {

/** The events in the activity log. */
enum class Activity { Started, Stopped, Refused, SignInFailed, Connected, Disconnected, SettingsChanged, FileReceived, FileSent, Printed, RecordingStarted, RecordingStopped, Problem };

/** One line of the activity log. The texts can come from a client that nobody trusts. */
struct ActivityRecord {
    Activity activity;
    std::string address;
    std::string user;
    std::string detail;
};

/**
 * Make one line of text, without the end of the line.
 *
 * Control characters and quotation marks become codes such as \x0a. Thus a
 * client cannot add a line of its own to the log.
 * @param record  The event.
 * @param time    The time of the event.
 */
std::string formatActivity(const ActivityRecord& record, std::chrono::system_clock::time_point time);

/**
 * Writes the activity log. All threads can use it.
 *
 * A stranger can cause many refusals, and a program on the desktop can cause many problems. Thus the log has only some
 * of these lines in one minute, and then the number of the others. If not, the important lines would leave the log.
 */
class ActivityLog {
public:
    using Sink = std::function<void(std::string_view line)>;

    /** @param sink  Receives each line. It is never called two times at once. */
    explicit ActivityLog(Sink sink) : sink_(std::move(sink)) {}

    using Time = std::chrono::system_clock::time_point;

    static constexpr int kMaxRepeats = 20;  ///< The refusals with one cause, or the problems, in one minute.

    /**
     * Add an event.
     * @param record  The event.
     * @param time    The time of the event.
     */
    void add(const ActivityRecord& record, Time time = std::chrono::system_clock::now());

private:
    /**
     * Write the number of the events without a line, and start a new minute. The caller has the lock.
     * @param time  The current time.
     */
    void endMinute(Time time);

    std::mutex mutex_;
    Sink sink_;
    Time minute_;                         ///< The start of the minute for the counts.
    std::map<std::string, int> refusals_;  ///< The number of the refusals for each cause.
    int problems_ = 0;
};

}  // namespace solidvnc::server
