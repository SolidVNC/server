// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "sound_feed.h"

#include <utility>

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;

constexpr auto kRetryTime = 5s;  ///< A sound device can come later.

}  // namespace

SoundFeed::SoundFeed(Platform& platform, Receiver receiver, Problem problem)
    : platform_(platform), receiver_(std::move(receiver)), problem_(std::move(problem)), thread_([this] { run(); }) {}

SoundFeed::~SoundFeed() {
    {
        const std::scoped_lock lock(mutex_);
        stopped_ = true;
        wanted_ = false;
    }
    changed_.notify_all();
    thread_.join();
}

void SoundFeed::select(bool wanted) {
    {
        const std::scoped_lock lock(mutex_);
        wanted_ = wanted && !stopped_;
    }
    changed_.notify_all();
}

bool SoundFeed::wanted() {
    const std::scoped_lock lock(mutex_);
    return wanted_;
}

void SoundFeed::record() {
    const auto capture = platform_.soundCapture();
    while (wanted()) {
        const SoundSamples samples = capture->read();
        if (!samples.empty()) receiver_(samples);
    }
}

void SoundFeed::run() {
    std::string lastProblem;
    std::unique_lock lock(mutex_);
    for (;;) {
        changed_.wait(lock, [&] { return wanted_ || stopped_; });
        if (stopped_) return;
        lock.unlock();
        bool failed = false;
        try {
            record();
        } catch (const std::exception& error) {
            failed = true;
            if (std::exchange(lastProblem, error.what()) != error.what()) problem_(error.what());
        }
        lock.lock();
        if (failed) changed_.wait_for(lock, kRetryTime, [&] { return !wanted_ || stopped_; });
    }
}

}  // namespace solidvnc::server
