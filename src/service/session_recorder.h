// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <mutex>
#include <string>

#include "solidvnc/record/recorder.h"
#include "solidvnc/server/sound_capture.h"

namespace solidvnc::server {

/**
 * Writes the shared desktop to files, with one file for each recording.
 *
 * Only one thread can start and stop the recording. All threads can add sound
 * and chat messages. Without a recording, these have no effect.
 */
class SessionRecorder {
public:
    /**
     * Prepare the recorder.
     * @param screen     The picture. It must exist longer than this object.
     * @param directory  The UTF-8 path of the directory for the files.
     * @param label      The last part of the file names, for example the name of a user, or an empty text.
     */
    SessionRecorder(rfb::ServerScreen& screen, std::string directory, std::string label = {})
        : screen_(screen), directory_(std::move(directory)), label_(std::move(label)) {}

    /**
     * Start a recording.
     * @return The path of the file.
     * @throws std::runtime_error  The program cannot write the file.
     */
    std::string start();

    /** Write the end of the file. The function waits for the disk. */
    void stop();

    /** Tell if there is a recording. */
    bool active();

    /** Get the cause if the recording ended too early, or an empty text. */
    std::string problem();

    /**
     * Add sound.
     * @param samples  The samples.
     */
    void addSound(const SoundSamples& samples);

    /**
     * Add a chat message.
     * @param text    The UTF-8 text.
     * @param sender  The name of the user who wrote it, or an empty text for the person at the computer.
     */
    void addChat(const std::string& text, const std::string& sender);

private:
    rfb::ServerScreen& screen_;
    const std::string directory_;
    const std::string label_;
    std::mutex problemMutex_;  ///< Protects problem_.
    std::string problem_;
    std::mutex mutex_;  ///< Protects recorder_. The thread of the recorder does not use it.
    std::unique_ptr<record::Recorder> recorder_;
};

}  // namespace solidvnc::server
