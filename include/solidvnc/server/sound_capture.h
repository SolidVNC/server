// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

namespace solidvnc::server {

/** Signed 16-bit samples: left, right, left, right. */
using SoundSamples = std::vector<std::int16_t>;

/** Records the sound that the programs of this computer play. Use an object in only one thread. */
class SoundCapture {
public:
    static constexpr int kRate = 48000;  ///< The samples of one channel in each second.
    static constexpr int kChannels = 2;
    static constexpr std::size_t kBlock = kRate / 50 * kChannels;  ///< The samples of 20 ms, the best size for one call.

    virtual ~SoundCapture() = default;

    /**
     * Get the next sound. The function waits for a maximum of approximately 100 ms.
     * @return The samples. The list is empty if no program plays sound now.
     * @throws std::exception  The recording ended, for example because the sound device is gone.
     */
    virtual SoundSamples read() = 0;
};

/**
 * Keeps sound that one thread records, until a different thread reads it. If
 * the reader is too slow, the oldest sound goes away.
 */
class SoundBuffer {
public:
    /**
     * Add sound.
     * @param samples  The samples.
     */
    void add(std::span<const std::int16_t> samples);

    /**
     * Get all of the sound.
     * @param timeout  The maximum time to wait.
     */
    SoundSamples take(std::chrono::milliseconds timeout);

private:
    std::mutex mutex_;  ///< Protects samples_.
    std::condition_variable changed_;
    SoundSamples samples_;
};

}  // namespace solidvnc::server
