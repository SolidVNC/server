// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <filesystem>
#include <optional>
#include <stdexcept>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include "window/server_program.h"

extern char** environ;

namespace solidvnc::server {
namespace {

#ifdef __APPLE__
/** The installer for macOS puts the server here, because only root can change this directory. */
constexpr char kInstalledServer[] = "/Library/SolidVNC/solidvnc-server";
#endif

/** Get the path of the server program. It is in the directory of the window, or where the installer puts it. */
std::string serverPath() {
#ifdef __APPLE__
    char path[4096];
    std::uint32_t size = sizeof path;
    if (_NSGetExecutablePath(path, &size) != 0) throw std::runtime_error("The path of the program is too long.");
    const std::filesystem::path program = std::filesystem::canonical(path);
#else
    const std::filesystem::path program = std::filesystem::read_symlink("/proc/self/exe");
#endif
    const std::filesystem::path server = program.parent_path() / "solidvnc-server";
#ifdef __APPLE__
    if (!std::filesystem::exists(server)) return kInstalledServer;
#endif
    return server;
}

/**
 * Start a program without a terminal.
 * @param command  The program and its arguments.
 * @param group    True for a group of its own. Then the program continues after the end of the window.
 * @return The number of the process, or nothing.
 */
std::optional<pid_t> start(std::vector<std::string> command, bool group) {
    std::vector<char*> arguments;
    for (std::string& argument : command) arguments.push_back(argument.data());
    arguments.push_back(nullptr);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    if (group) {
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        posix_spawnattr_setpgroup(&attributes, 0);
    }
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDWR, 0);
    if (group) {
        posix_spawn_file_actions_adddup2(&files, STDIN_FILENO, STDOUT_FILENO);
        posix_spawn_file_actions_adddup2(&files, STDIN_FILENO, STDERR_FILENO);
    }
    pid_t child = 0;
    const int error = posix_spawnp(&child, arguments[0], &files, &attributes, arguments.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attributes);
    if (error != 0) return std::nullopt;
    return child;
}

#ifdef __APPLE__
/**
 * Replace a character with a text.
 * @param text       The text.
 * @param character  The character.
 * @param with       The new text.
 */
std::string replaced(const std::string& text, char character, const std::string& with) {
    std::string result;
    for (const char item : text) {
        if (item == character) result += with;
        else result += item;
    }
    return result;
}

/**
 * Put a text between quotation marks for the shell.
 * @param text  The text.
 */
std::string shellText(const std::string& text) { return "'" + replaced(text, '\'', R"('\'')") + "'"; }

/**
 * Put a text between quotation marks for AppleScript.
 * @param text  The text.
 */
std::string scriptText(const std::string& text) {
    return '"' + replaced(replaced(text, '\\', R"(\\)"), '"', R"(\")") + '"';
}
#endif

/**
 * Make the command that asks for the password of an administrator.
 * @param arguments  The arguments for the server program.
 */
std::vector<std::string> administratorCommand(const std::vector<std::string>& arguments) {
#ifdef __APPLE__
    std::string command = shellText(serverPath());
    for (const std::string& argument : arguments) command += " " + shellText(argument);
    return {"osascript", "-e", "do shell script " + scriptText(command) +
            " with prompt \"SolidVNC Server wants to change the service on this computer.\" with administrator privileges"};
#else
    std::vector<std::string> command{"pkexec", serverPath()};
    command.insert(command.end(), arguments.begin(), arguments.end());
    return command;
#endif
}

}  // namespace

CommandResult runAsAdministrator(const std::vector<std::string>& arguments) {
    const auto child = start(administratorCommand(arguments), false);
    if (!child) return CommandResult::NotAvailable;
    int status = 0;
    if (waitpid(*child, &status, 0) != *child || !WIFEXITED(status)) return CommandResult::Failed;
    switch (WEXITSTATUS(status)) {
        case 0: return CommandResult::Done;
#ifndef __APPLE__
        case 126: return CommandResult::Declined;       // The person closed the window of pkexec.
        case 127: return CommandResult::NotAvailable;  // There is no pkexec, or no program that asks.
#endif
        default: break;
    }
#ifdef __APPLE__
    // osascript gives the same code for a refusal and for a failed command.
    return CommandResult::Declined;
#else
    return CommandResult::Failed;
#endif
}

void startUserServer() {
    if (!start({serverPath()}, true)) throw std::runtime_error("The program solidvnc-server is missing.");
}

}  // namespace solidvnc::server
