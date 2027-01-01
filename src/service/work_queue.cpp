// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "work_queue.h"

#include <utility>

namespace solidvnc::server {

WorkQueue::WorkQueue(Platform& platform, std::function<void(const std::string&)> problem, Task idle)
    : platform_(platform), problem_(std::move(problem)), idle_(std::move(idle)) {}

bool WorkQueue::post(Task task) {
    {
        const std::scoped_lock lock(mutex_);
        if (stopped_) return false;
        tasks_.push_back(std::move(task));
    }
    changed_.notify_all();
    return true;
}

void WorkQueue::setPace(Pace pace) {
    {
        const std::scoped_lock lock(mutex_);
        pace_ = pace;
    }
    changed_.notify_all();
}

void WorkQueue::stop() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
    }
    changed_.notify_all();
}

void WorkQueue::attempt(const Task& action) {
    try {
        action();
    } catch (const std::exception& error) {
        problem_(error.what());
    }
}

void WorkQueue::run() {
    std::unique_lock lock(mutex_);
    while (!stopped_) {
        const auto hasWork = [&] { return stopped_ || !tasks_.empty(); };
        if (pace_ == Pace::Sleep) {
            changed_.wait(lock, [&] { return hasWork() || pace_ != Pace::Sleep; });
        } else {
            changed_.wait_for(lock, std::chrono::milliseconds(pace_ == Pace::Fast ? 10 : 100), hasWork);
        }
        std::deque<Task> tasks = std::exchange(tasks_, {});
        lock.unlock();
        if (!tasks.empty()) {
            try {
                platform_.followInputDesktop();
            } catch (const std::exception&) {
                // The system has one desktop, or this thread has a window on its desktop.
            }
        }
        for (const Task& task : tasks) attempt(task);
        platform_.processEvents();
        attempt(idle_);
        lock.lock();
    }
    tasks_.clear();
}

}  // namespace solidvnc::server
