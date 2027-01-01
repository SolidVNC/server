// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** Records the sound of a computer in its own thread, but only while a person wants to hear it. */
class SoundFeed {
public:
    using Receiver = std::function<void(const SoundSamples& samples)>;
    using Problem = std::function<void(const std::string& text)>;

    /**
     * Prepare the feed.
     * @param platform  The computer. It must exist longer than this object.
     * @param receiver  Gets the sound, in the thread of the feed.
     * @param problem   Gets the cause if the recording does not operate.
     */
    SoundFeed(Platform& platform, Receiver receiver, Problem problem);
    ~SoundFeed();
    SoundFeed(const SoundFeed&) = delete;
    SoundFeed& operator=(const SoundFeed&) = delete;

    /**
     * Start or stop to record. The function does not wait.
     * @param wanted  True to record.
     */
    void select(bool wanted);

private:
    /** Record until the end of this object. */
    void run();

    /** Record until nobody wants the sound. */
    void record();

    /** Tell if the thread must record now. */
    bool wanted();

    Platform& platform_;
    const Receiver receiver_;
    const Problem problem_;
    std::mutex mutex_;  ///< Protects the values below.
    std::condition_variable changed_;
    bool wanted_ = false;
    bool stopped_ = false;
    std::thread thread_;
};

}  // namespace solidvnc::server
