// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "linux.h"

#include <spawn.h>
#include <sys/utsname.h>
#include <sys/wait.h>

#include <cstdlib>
#include <fstream>
#include <optional>
#include <thread>

extern char** environ;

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

/**
 * Start a program without a shell, and wait for its end.
 * @param command  The name of the program, and its arguments.
 * @param timeout  The maximum time. Then the function stops the program.
 * @return The exit code, or nothing if the program does not exist or did not end.
 */
std::optional<int> runProgram(std::vector<std::string> command, std::chrono::milliseconds timeout) {
    std::vector<char*> arguments;
    for (std::string& argument : command) arguments.push_back(argument.data());
    arguments.push_back(nullptr);
    pid_t child = 0;
    if (posix_spawnp(&child, arguments[0], nullptr, nullptr, arguments.data(), environ) != 0) return std::nullopt;
    const auto end = std::chrono::steady_clock::now() + timeout;
    int status = 0;
    while (waitpid(child, &status, WNOHANG) == 0) {
        if (std::chrono::steady_clock::now() >= end) {
            kill(child, SIGTERM);
            waitpid(child, &status, 0);
            return std::nullopt;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    // A program that the system could not start gives the code 127.
    if (!WIFEXITED(status) || WEXITSTATUS(status) == 127) return std::nullopt;
    return WEXITSTATUS(status);
}

}  // namespace

bool LinuxPlatform::ask(const std::string& title, const std::string& text, std::chrono::seconds timeout) {
    // The programs of GNOME, KDE and plain X11. Yes gives 0, and all other answers give a different code.
    const std::vector<std::vector<std::string>> programs = {
        {"zenity", "--question", "--no-markup", "--default-cancel", "--title=" + title, "--text=" + text},
        {"kdialog", "--title", title, "--warningyesno", text},
        {"xmessage", "-center", "-title", title, "-buttons", "No:1,Yes:0", text}};
    const auto end = std::chrono::steady_clock::now() + timeout;
    for (const auto& program : programs) {
        const auto code = runProgram(program, timeout);
        if (code) return *code == 0;
        if (std::chrono::steady_clock::now() >= end) return false;
    }
    throw NotAvailable("The server needs zenity, kdialog or xmessage to ask the person at the computer.");
}

void LinuxPlatform::notify(const std::string& title, const std::string& text) {
    if (!runProgram({"notify-send", "--app-name=SolidVNC", "--", title, text}, std::chrono::seconds(5))) {
        throw NotAvailable("The server needs notify-send to show messages.");
    }
}

void LinuxPlatform::lock() {
    // The helper of the service is not in the session, thus use the number if there is one.
    useLoginService("loginctl lock-session $XDG_SESSION_ID", "lock");
}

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
