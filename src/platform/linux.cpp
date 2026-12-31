// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "linux.h"

#include <cstdlib>
#include <fstream>
#include <sys/utsname.h>

namespace solidvnc::server {
namespace {

/**
 * Give a command to the login service of systemd.
 * @param command  The command, for the shell.
 * @param action   The action, for the error message.
 */
void useLoginService(const char* command, const std::string& action) {
    if (std::system(command) != 0) throw NotAvailable("The command loginctl cannot " + action + " the session.");
}

}  // namespace

void LinuxPlatform::lock() { useLoginService("loginctl lock-session", "lock"); }

void LinuxPlatform::logOff() {
    // Without the number of the session, the command could stop a different one.
    if (!std::getenv("XDG_SESSION_ID")) throw NotAvailable("The session has no number.");
    useLoginService("loginctl terminate-session \"$XDG_SESSION_ID\"", "end");
}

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
