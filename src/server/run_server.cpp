// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "run_server.h"

#include <chrono>
#include <cstdio>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "service/credentials.h"
#include "service/helper_keeper.h"
#include "service/service_doorway.h"
#include "service/vnc_server.h"
#include "solidvnc/base/files.h"

namespace solidvnc::server {

std::string computerName() {
    for (const char* variable : {"COMPUTERNAME", "HOSTNAME"}) {
        if (std::string value = environment(variable); !value.empty()) return value;
    }
    std::string name;
#ifndef _WIN32
    char text[256] = {};
    if (gethostname(text, sizeof text - 1) == 0) name = text;
#endif
    return name.empty() ? "SolidVNC server" : name;
}

ServerSettings loadSettings(const std::string& directory) {
    const auto text = readFile(joinPath(directory, "server.conf"));
    return text ? parseSettings(*text) : ServerSettings{};
}

void showIdentity(const tls::Credentials& credentials, int port) {
    const ServerIdentity identity = credentials.identity();
    std::printf("Computer:    %s\nPort:        %d\nSignature:   %s\nCatchphrase: %s\n", computerName().c_str(), port,
                identity.fingerprint.c_str(), identity.catchphrase.c_str());
    std::fflush(stdout);
}

void runServer(const ServerParts& parts, const std::atomic<bool>& stop) {
    VncServer server(parts.settings, parts.platform, parts.doorway, parts.credentials, parts.log, computerName());
    parts.ready(server.port());
    // A signal handler can only change a value, thus a thread looks at it.
    std::atomic<bool> ended{false};
    std::thread watcher([&] {
        while (!stop && !ended) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        server.stop();
    });
    server.run();
    ended = true;
    watcher.join();
}

void runSeatServer(const std::string& directory, Seat& seat, ActivityLog& log, std::function<void(int port)> ready,
                   const std::atomic<bool>& stop) {
    const auto problem = [&](const std::string& text) { log.add({Activity::Problem, "", "", text}); };
    try {
        const ServerSettings settings = loadSettings(directory);
        const tls::Credentials credentials = loadCredentials(directory, computerName());
        HelperPlatform platform(settings.directX, problem, [&] { seat.pressSecureAttention(); });
        const HelperKeeper keeper(seat, platform, problem);
        ServiceDoorway doorway(platform, seat);
        runServer({settings, platform, doorway, credentials, log, std::move(ready)}, stop);
    } catch (const std::exception& error) {
        problem(error.what());
        throw;
    }
}

}  // namespace solidvnc::server
