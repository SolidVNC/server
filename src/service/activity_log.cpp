// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "activity_log.h"

#include <array>
#include <cstdio>
#include <utility>

namespace solidvnc::server {
namespace {

constexpr std::size_t kLongestText = 256;  ///< The maximum length of a text from a client, in bytes.

/** Get the name of an event. */
const char* nameOf(Activity activity) {
    switch (activity) {
        case Activity::Started: return "started";
        case Activity::Stopped: return "stopped";
        case Activity::Refused: return "refused";
        case Activity::SignInFailed: return "sign-in-failed";
        case Activity::Connected: return "connected";
        case Activity::Disconnected: return "disconnected";
        case Activity::SettingsChanged: return "settings-changed";
        case Activity::FileReceived: return "file-received";
        case Activity::FileSent: return "file-sent";
        case Activity::Printed: return "printed";
        case Activity::RecordingStarted: return "recording-started";
        case Activity::RecordingStopped: return "recording-stopped";
        case Activity::Problem: return "problem";
    }
    return "unknown";
}

/**
 * Add a name and a text to a line, if there is a text.
 * @param line  The line.
 * @param name  The name.
 * @param text  The text.
 */
void addField(std::string& line, const char* name, std::string_view text) {
    if (text.empty()) return;
    line += std::string(" ") + name + "=\"";
    for (const char letter : text.substr(0, kLongestText)) {
        const auto code = static_cast<unsigned char>(letter);
        if (code < 0x20 || code == 0x7F || letter == '"' || letter == '\\') {
            std::array<char, 5> escaped{};
            std::snprintf(escaped.data(), escaped.size(), "\\x%02x", static_cast<unsigned>(code));
            line += escaped.data();
        } else {
            line += letter;
        }
    }
    line += '"';
}

}  // namespace

std::string formatActivity(const ActivityRecord& record, std::chrono::system_clock::time_point time) {
    using namespace std::chrono;
    const auto day = floor<days>(time);
    const year_month_day date(day);
    const hh_mm_ss clock(floor<seconds>(time - day));
    std::array<char, 40> text{};
    std::snprintf(text.data(), text.size(), "%04d-%02u-%02uT%02d:%02d:%02dZ", static_cast<int>(date.year()),
                  static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                  static_cast<int>(clock.hours().count()), static_cast<int>(clock.minutes().count()),
                  static_cast<int>(clock.seconds().count()));
    std::string line = std::string(text.data()) + " " + nameOf(record.activity);
    addField(line, "address", record.address);
    addField(line, "user", record.user);
    addField(line, "detail", record.detail);
    return line;
}

void ActivityLog::add(const ActivityRecord& record, Time time) {
    const std::string line = formatActivity(record, time);
    const std::scoped_lock lock(mutex_);
    // A person can also set the clock back.
    if (time - minute_ >= std::chrono::minutes(1) || time < minute_ || record.activity == Activity::Stopped) endMinute(time);
    if (record.activity == Activity::Refused && ++refusals_[record.detail] > kMaxRepeats) return;
    if (record.activity == Activity::Problem && ++problems_ > kMaxRepeats) return;
    sink_(line);
}

void ActivityLog::endMinute(Time time) {
    const auto tell = [&](Activity activity, int count, const std::string& cause) {
        if (count <= kMaxRepeats) return;
        sink_(formatActivity({activity, {}, {}, std::to_string(count - kMaxRepeats) + " more times" + cause}, time));
    };
    for (const auto& [cause, count] : std::exchange(refusals_, {})) tell(Activity::Refused, count, ": " + cause);
    tell(Activity::Problem, std::exchange(problems_, 0), "");
    minute_ = time;
}

}  // namespace solidvnc::server
