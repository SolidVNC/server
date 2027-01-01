// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "service_unix.h"

#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <filesystem>
#include <stdexcept>

#include "solidvnc/server/platform.h"

extern char** environ;

namespace solidvnc::server {
namespace {

std::atomic<bool> g_stop{false};

/**
 * Make a directory of root, or make sure that an old one belongs to root.
 * @param path    The directory.
 * @param access  The rights.
 */
void makeDirectory(const std::string& path, mode_t access) {
    mkdir(path.c_str(), access);
    struct stat status{};
    if (lstat(path.c_str(), &status) != 0 || !S_ISDIR(status.st_mode) || status.st_uid != 0) {
        throw std::runtime_error("The directory " + path + " does not belong to root.");
    }
    if (chmod(path.c_str(), access) != 0) throw std::runtime_error("The program cannot protect " + path + ".");
}

}  // namespace

void needRoot() {
    if (geteuid() != 0) throw NotPermitted("Start this command as root, for example with sudo.");
}

void makeRootDirectory(const std::string& path) { makeDirectory(path, 0700); }

void makePublicDirectory(const std::string& path) { makeDirectory(path, 0755); }

void makePassableDirectory(const std::string& path) {
    makeRootDirectory(path);
    // A file that the administrator wrote can have rights for other users.
    for (const auto& entry : std::filesystem::directory_iterator(path)) {
        if (entry.symlink_status().type() == std::filesystem::file_type::regular) {
            std::filesystem::permissions(entry.path(), std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
        }
    }
    makeDirectory(path, 0711);
}

bool runCommand(std::vector<std::string> command) {
    std::vector<char*> arguments;
    for (std::string& argument : command) arguments.push_back(argument.data());
    arguments.push_back(nullptr);
    pid_t child = 0;
    int status = 0;
    return posix_spawnp(&child, arguments[0], nullptr, nullptr, arguments.data(), environ) == 0 &&
           waitpid(child, &status, 0) == child && status == 0;
}

std::string withProgram(std::string text, const std::string& program) {
    const std::string mark = "@PROGRAM@";
    return text.replace(text.find(mark), mark.size(), program);
}

const std::atomic<bool>& stopOnSignal() {
    std::signal(SIGTERM, [](int) { g_stop = true; });
    std::signal(SIGINT, [](int) { g_stop = true; });
    return g_stop;
}

}  // namespace solidvnc::server
