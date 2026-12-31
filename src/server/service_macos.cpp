// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "service.h"

#include <mach-o/dyld.h>
#include <sys/stat.h>

#include <csignal>
#include <filesystem>

#include "run_server.h"
#include "service/credentials.h"
#include "service/log_file.h"
#include "service/seat_macos.h"
#include "service_files.h"
#include "service_unix.h"
#include "solidvnc/base/files.h"

namespace solidvnc::server {
namespace {

constexpr char kDirectory[] = "/Library/Application Support/SolidVNC";
constexpr char kServiceFile[] = "/Library/LaunchDaemons/com.solidvnc.server.plist";
constexpr char kHelperFile[] = "/Library/LaunchAgents/com.solidvnc.server.helper.plist";
constexpr char kSignInFile[] = "/etc/pam.d/solidvnc";
constexpr char kSocketDirectory[] = "/var/run/solidvnc";
constexpr char kSocket[] = "/var/run/solidvnc/helper";

/** Get the path of this program. */
std::string programPath() {
    char path[4096];
    std::uint32_t size = sizeof path;
    if (_NSGetExecutablePath(path, &size) != 0) throw std::runtime_error("The path of the program is too long.");
    return std::filesystem::canonical(path);
}

/** Get the numbers of the users that have a desktop now, as the names of their launchd domains. */
std::vector<std::string> desktopDomains() {
    std::vector<std::string> result;
    struct stat status{};
    // The owner of this file is the user that has the monitor. The others get their helper at the next logon.
    if (stat("/dev/console", &status) == 0 && status.st_uid != 0) result.push_back("gui/" + std::to_string(status.st_uid));
    return result;
}

/** Stop the service and its helpers. */
void stopAll() {
    runCommand({"launchctl", "bootout", "system/com.solidvnc.server"});
    for (const std::string& domain : desktopDomains()) {
        runCommand({"launchctl", "bootout", domain + "/com.solidvnc.server.helper"});
    }
}

}  // namespace

int runService() {
    needRoot();
    std::signal(SIGPIPE, SIG_IGN);
    makeRootDirectory(kDirectory);
    LogFile file(joinPath(kDirectory, "activity.log"));
    ActivityLog log([&](std::string_view line) { file.add(line); });
    mkdir(kSocketDirectory, 0755);
    MacSeat seat(kSocket);
    runSeatServer(kDirectory, seat, log, [](int) {}, stopOnSignal());
    return 0;
}

int runHelper(const std::string&, bool) { runMacHelper(kSocket); }

void installService() {
    needRoot();
    makeRootDirectory(kDirectory);
    const ServerSettings settings = loadSettings(kDirectory);
    const tls::Credentials credentials = loadCredentials(kDirectory, computerName());
    if (!std::filesystem::exists(kSignInFile)) writeFile(kSignInFile, files::kMacSignIn);
    stopAll();
    writeFile(kServiceFile, withProgram(files::kDaemon, programPath()));
    writeFile(kHelperFile, withProgram(files::kAgent, programPath()));
    if (!runCommand({"launchctl", "bootstrap", "system", kServiceFile})) {
        throw std::runtime_error("launchd did not start the service.");
    }
    for (const std::string& domain : desktopDomains()) runCommand({"launchctl", "bootstrap", domain, kHelperFile});
    showIdentity(credentials, settings.port);
}

void removeService() {
    needRoot();
    if (!std::filesystem::exists(kServiceFile)) throw std::runtime_error("The service is not installed.");
    stopAll();
    std::filesystem::remove(kServiceFile);
    std::filesystem::remove(kHelperFile);
}

}  // namespace solidvnc::server
