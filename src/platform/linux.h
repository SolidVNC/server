// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** The functions that are the same for all Linux desktops. */
class LinuxPlatform : public Platform {
public:
    std::unique_ptr<SoundCapture> soundCapture() override;
    void lock() override;
    void logOff() override;
    bool ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) override;
    void notify(const std::string& title, const std::string& text) override;
};

/**
 * Get a file with data of the user, for example for an icon.
 * @param name  The path in the data directory.
 * @return The full path, or an empty text if the user has no such directory.
 */
std::string userDataFile(const std::string& name);

/** Make the platform for an X11 desktop. The variable DISPLAY selects it. */
std::unique_ptr<Platform> makeX11Platform();

/** Make the platform for a Wayland desktop. The variable WAYLAND_DISPLAY selects it. */
std::unique_ptr<Platform> makeWaylandPlatform();

/** Describe the Linux distribution and the desktop, one line for each fact. */
std::vector<std::string> describeLinux();

}  // namespace solidvnc::server
