// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "helper_keeper.h"

#include <utility>

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

constexpr auto kExamineTime = 100ms;  ///< The time between two examinations.
constexpr auto kRestartTime = 1s;     ///< The minimum time between two helpers on the same desktop.

constexpr int kReportAfter = 5;       ///< The number of failures before a report.

}  // namespace

HelperKeeper::HelperKeeper(Seat& seat, HelperPlatform& platform, std::function<void(const std::string&)> problem)
    : seat_(seat), platform_(platform), problem_(std::move(problem)), thread_([this] { run(); }) {}

HelperKeeper::~HelperKeeper() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    changed_.notify_all();
    thread_.join();
}

void HelperKeeper::run() {
    std::unique_ptr<HelperProcess> process;
    std::string desktop;
    std::string lastProblem;
    int failures = 0;
    std::chrono::steady_clock::time_point started;

    std::unique_lock lock(mutex_);
    do {
        lock.unlock();
        try {
            // Examine the process first, because its end can change the answer of desktop().
            const bool operates = process && process->running();
            const std::string next = seat_.desktop();
            const auto now = std::chrono::steady_clock::now();
            if (next.empty()) {
                platform_.attach(nullptr);
                process.reset();
                desktop.clear();
            } else if (next != desktop || (!operates && now - started >= kRestartTime)) {
                desktop = next;
                started = now;
                StartedHelper helper = seat_.startHelper();
                platform_.attach(std::move(helper.stream), helper.owner);
                process = std::move(helper.process);
                lastProblem.clear();
                failures = 0;
            }
        } catch (const std::exception& error) {
            // The old helper is on a desktop that the monitor does not show.
            platform_.attach(nullptr);
            process.reset();
            // A new desktop needs some seconds. Then report the cause, but do not write the same text each second.
            if (++failures >= kReportAfter && std::exchange(lastProblem, error.what()) != error.what()) {
                problem_(error.what());
            }
        }
        lock.lock();
    } while (!changed_.wait_for(lock, kExamineTime, [&] { return stopped_; }));
    platform_.attach(nullptr);
}

}  // namespace solidvnc::server
