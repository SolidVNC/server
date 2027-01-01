// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "service.h"

#include <cstdio>
#include <filesystem>

#include "run_server.h"
#include "server_host.h"
#include "service/credentials.h"
#include "service/helper_host.h"
#include "service/seat_linux.h"
#include "control/socket_stream.h"
#include "service_files.h"
#include "service_unix.h"
#include "solidvnc/base/files.h"

namespace solidvnc::server {
namespace {

constexpr char kUnit[] = "solidvnc-server.service";
constexpr char kUnitFile[] = "/etc/systemd/system/solidvnc-server.service";
constexpr char kSignInFile[] = "/etc/pam.d/solidvnc";
constexpr char kDesktopFile[] = "/etc/pam.d/solidvnc-desktop";

constexpr char kDirectory[] = "/etc/solidvnc";
constexpr char kRecordings[] = "/var/lib/solidvnc";
constexpr char kSocketDirectory[] = "/var/run/solidvnc";

/** Get the path of this program. */
std::string programPath() { return std::filesystem::read_symlink("/proc/self/exe"); }

/** Install the files for PAM, if the distribution did not supply them. */
void installSignIn() {
    const bool debian = std::filesystem::exists("/etc/pam.d/common-auth");
    if (!std::filesystem::exists(kSignInFile)) writeFile(kSignInFile, debian ? files::kDebianSignIn : files::kFedoraSignIn);
    if (!std::filesystem::exists(kDesktopFile)) writeFile(kDesktopFile, debian ? files::kDebianDesktop : files::kFedoraDesktop);
}

}  // namespace

int runService() {
    needRoot();
    makePassableDirectory(kDirectory);
    // The journal of systemd keeps the output, and adds the time of day.
    ActivityLog log([](std::string_view line) {
        std::printf("%.*s\n", static_cast<int>(line.size()), line.data());
        std::fflush(stdout);
    });
    LinuxSeat seat;
    makePublicDirectory(kSocketDirectory);
    SeatHost(kDirectory, seat, log, [] {}, kRecordings).run(stopOnSignal());
    return 0;
}

int runHelper(const std::string& connection, bool) {
    const auto platform = makePlatform();
    HelperHost(*platform, std::make_unique<SocketStream>(std::stoi(connection))).run();
    return 0;
}

void installService() {
    needRoot();
    makePassableDirectory(kDirectory);
    const ServerSettings settings = loadManagedSettings(kDirectory);
    const tls::Credentials credentials = loadCredentials(kDirectory, computerName());
    installSignIn();
    writeFile(kUnitFile, withProgram(files::kUnit, programPath()));
    if (!runCommand({"systemctl", "daemon-reload"}) || !runCommand({"systemctl", "enable", kUnit}) ||
        !runCommand({"systemctl", "restart", kUnit})) {
        throw std::runtime_error("systemd did not start the service.");
    }
    showIdentity(credentials, settings.port);
}

void removeService() {
    needRoot();
    if (!std::filesystem::exists(kUnitFile)) throw std::runtime_error("The service is not installed.");
    runCommand({"systemctl", "disable", "--now", kUnit});
    std::filesystem::remove(kUnitFile);
    runCommand({"systemctl", "daemon-reload"});
}

}  // namespace solidvnc::server
