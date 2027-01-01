// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "solidvnc/server/sound_capture.h"

#include <utility>

namespace solidvnc::server {
namespace {

constexpr std::size_t kMaxSamples = SoundCapture::kBlock * 10;  ///< 200 ms. Later sound does not help.

}  // namespace

void SoundBuffer::add(std::span<const std::int16_t> samples) {
    {
        const std::scoped_lock lock(mutex_);
        if (samples_.size() + samples.size() > kMaxSamples) samples_.clear();
        if (samples.size() > kMaxSamples) samples = samples.last(kMaxSamples);
        samples_.insert(samples_.end(), samples.begin(), samples.end());
    }
    changed_.notify_one();
}

SoundSamples SoundBuffer::take(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mutex_);
    changed_.wait_for(lock, timeout, [&] { return !samples_.empty(); });
    return std::exchange(samples_, {});
}

}  // namespace solidvnc::server
