// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "service.h"

#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <csignal>
#include <cstdio>
#include <filesystem>
#include <vector>

#include "run_server.h"
#include "service/credentials.h"
#include "service/helper_host.h"
#include "service/seat_linux.h"
#include "service/socket_stream.h"
#include "service_files.h"
#include "solidvnc/base/files.h"

extern char** environ;

namespace solidvnc::server {
namespace {

constexpr char kUnit[] = "solidvnc-server.service";
constexpr char kUnitFile[] = "/etc/systemd/system/solidvnc-server.service";
constexpr char kSignInFile[] = "/etc/pam.d/solidvnc";

std::atomic<bool> g_stop{false};

/** Stop if the user is not root. */
void needRoot() {
    if (geteuid() != 0) throw NotPermitted("Start this command as root, for example with sudo.");
}

/**
 * Get the directory for the settings, and make it if necessary. Only root can open it.
 * @throws std::runtime_error  A different user owns the directory, thus its files are not safe.
 */
std::string serviceDirectory() {
    const std::string path = "/etc/solidvnc";
    mkdir(path.c_str(), 0700);
    struct stat status{};
    if (lstat(path.c_str(), &status) != 0 || !S_ISDIR(status.st_mode) || status.st_uid != 0) {
        throw std::runtime_error("The directory " + path + " does not belong to root.");
    }
    if (chmod(path.c_str(), 0700) != 0) throw std::runtime_error("The program cannot protect " + path + ".");
    return path;
}

/**
 * Give a command to systemd.
 * @param arguments  The arguments of systemctl.
 * @return False if the command did not work.
 */
bool useSystemd(std::vector<std::string> arguments) {
    arguments.insert(arguments.begin(), "systemctl");
    std::vector<char*> list;
    for (std::string& argument : arguments) list.push_back(argument.data());
    list.push_back(nullptr);
    pid_t child = 0;
    int status = 0;
    return posix_spawnp(&child, list[0], nullptr, nullptr, list.data(), environ) == 0 &&
           waitpid(child, &status, 0) == child && status == 0;
}

/** Install the file for PAM, if the distribution did not supply it. */
void installSignIn() {
    if (std::filesystem::exists(kSignInFile)) return;
    const bool debian = std::filesystem::exists("/etc/pam.d/common-auth");
    writeFile(kSignInFile, debian ? files::kDebianSignIn : files::kFedoraSignIn);
}

}  // namespace

int runService() {
    needRoot();
    std::signal(SIGTERM, [](int) { g_stop = true; });
    std::signal(SIGINT, [](int) { g_stop = true; });
    // The journal of systemd keeps the output, and adds the time of day.
    ActivityLog log([](std::string_view line) {
        std::printf("%.*s\n", static_cast<int>(line.size()), line.data());
        std::fflush(stdout);
    });
    LinuxSeat seat;
    runSeatServer(serviceDirectory(), seat, log, [](int) {}, g_stop);
    return 0;
}

int runHelper(const std::string& connection, bool) {
    const auto platform = makePlatform();
    HelperHost(*platform, std::make_unique<SocketStream>(std::stoi(connection))).run();
    return 0;
}

void installService() {
    needRoot();
    const std::string directory = serviceDirectory();
    const ServerSettings settings = loadSettings(directory);
    const tls::Credentials credentials = loadCredentials(directory, computerName());
    installSignIn();
    std::string unit = files::kUnit;
    const std::string mark = "@PROGRAM@";
    unit.replace(unit.find(mark), mark.size(), std::filesystem::read_symlink("/proc/self/exe").string());
    writeFile(kUnitFile, unit);
    if (!useSystemd({"daemon-reload"}) || !useSystemd({"enable", kUnit}) || !useSystemd({"restart", kUnit})) {
        throw std::runtime_error("systemd did not start the service.");
    }
    showIdentity(credentials, settings.port);
}

void removeService() {
    needRoot();
    if (!std::filesystem::exists(kUnitFile)) throw std::runtime_error("The service is not installed.");
    useSystemd({"disable", "--now", kUnit});
    std::filesystem::remove(kUnitFile);
    useSystemd({"daemon-reload"});
}

}  // namespace solidvnc::server
