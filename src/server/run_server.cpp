// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "run_server.h"

#include <chrono>
#include <cstdio>
#include <thread>

#ifndef _WIN32
#include <unistd.h>
#endif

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

}  // namespace solidvnc::server
