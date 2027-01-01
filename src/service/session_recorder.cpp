// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "session_recorder.h"

#include <chrono>
#include <ctime>
#include <stdexcept>

#include "solidvnc/base/files.h"
#include "solidvnc/record/recording_file.h"

namespace solidvnc::server {
namespace {

/** Get a name for a new file, from the current time (UTC). */
std::string fileName() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm parts{};
#ifdef _WIN32
    parts = *std::gmtime(&now);
#else
    gmtime_r(&now, &parts);
#endif
    char text[32] = {};
    std::strftime(text, sizeof text, "%Y-%m-%d %H-%M-%S", &parts);
    return std::string(text) + std::string(record::kFileExtension);
}

}  // namespace

std::string SessionRecorder::start() {
    if (directory_.empty()) throw std::runtime_error("There is no directory for the recordings.");
    makeDirectory(directory_);
    const std::string path = joinPath(directory_, fileName());
    auto file = record::createRecording(path);
    {
        const std::scoped_lock lock(problemMutex_);
        problem_.clear();
    }
    auto recorder = std::make_unique<record::Recorder>(screen_, std::move(file), [this](const std::string& message) {
        const std::scoped_lock lock(problemMutex_);
        problem_ = message;
    });
    const std::scoped_lock lock(mutex_);
    recorder_ = std::move(recorder);
    return path;
}

void SessionRecorder::stop() {
    std::unique_ptr<record::Recorder> recorder;
    {
        const std::scoped_lock lock(mutex_);
        recorder = std::move(recorder_);
    }
    if (recorder) recorder->stop();
}

bool SessionRecorder::active() {
    const std::scoped_lock lock(mutex_);
    return recorder_ != nullptr;
}

std::string SessionRecorder::problem() {
    const std::scoped_lock lock(problemMutex_);
    return problem_;
}

void SessionRecorder::addSound(const SoundSamples& samples) {
    const std::scoped_lock lock(mutex_);
    if (recorder_) recorder_->addSound({SoundCapture::kRate, SoundCapture::kChannels}, samples);
}

void SessionRecorder::addChat(const std::string& text, const std::string& sender) {
    const std::scoped_lock lock(mutex_);
    if (recorder_) recorder_->addChat(text, sender);
}

}  // namespace solidvnc::server
