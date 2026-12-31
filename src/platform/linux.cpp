// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "linux.h"

#include <cstdlib>
#include <fstream>
#include <sys/utsname.h>

namespace solidvnc::server {

std::vector<std::string> describeLinux() {
    std::vector<std::string> lines;
    std::ifstream release("/etc/os-release");
    for (std::string line; std::getline(release, line);) {
        if (line.rfind("PRETTY_NAME=", 0) == 0) lines.push_back("System: " + line.substr(12));
    }
    utsname system;
    if (uname(&system) == 0) lines.push_back(std::string("Kernel: ") + system.release);
    for (const char* name : {"XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE", "DISPLAY", "WAYLAND_DISPLAY"}) {
        if (const char* value = std::getenv(name)) lines.push_back(std::string(name) + ": " + value);
    }
    return lines;
}

std::unique_ptr<Platform> makePlatform() {
    // An X11 program also starts on Wayland, but it cannot see the full desktop there.
    const char* force = std::getenv("SHARETRIAL_X11");
    if (std::getenv("WAYLAND_DISPLAY") && !force) return makeWaylandPlatform();
    return makeX11Platform();
}

}  // namespace solidvnc::server
