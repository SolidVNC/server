// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <functional>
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

/** Writes the activity log. All threads can use it. */
class ActivityLog {
public:
    using Sink = std::function<void(std::string_view line)>;

    /** @param sink  Receives each line. It is never called two times at once. */
    explicit ActivityLog(Sink sink) : sink_(std::move(sink)) {}

    /**
     * Add an event with the current time.
     * @param record  The event.
     */
    void add(const ActivityRecord& record);

private:
    std::mutex mutex_;
    Sink sink_;
};

}  // namespace solidvnc::server
