// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts that user mode and service mode have in common.
#pragma once

#include <atomic>
#include <functional>
#include <string>

#include "service/activity_log.h"
#include "service/gatekeeper.h"
#include "service/seat.h"
#include "service/settings.h"
#include "solidvnc/server/platform.h"
#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/** Get the name of this computer. */
std::string computerName();

/**
 * Read the file "server.conf".
 * @param directory  The directory of the file.
 * @return The settings, or the defaults if there is no file.
 * @throws SettingError  A setting is not correct.
 */
ServerSettings loadSettings(const std::string& directory);

/**
 * Write what the user of a client compares: the name, the port, the signature and the catchphrase.
 * @param credentials  The certificate.
 * @param port         The port.
 */
void showIdentity(const tls::Credentials& credentials, int port);

/** What the server needs to start. */
struct ServerParts {
    const ServerSettings& settings;
    Platform& platform;
    Doorway& doorway;
    const tls::Credentials& credentials;
    ActivityLog& log;
    std::function<void(int port)> ready = [](int) {};  ///< Called when clients can connect.
};

/**
 * Operate the server until a different thread stops it.
 * @param parts  What the server needs.
 * @param stop   True to stop. A signal handler can change it.
 */
void runServer(const ServerParts& parts, const std::atomic<bool>& stop);

/**
 * Operate the server in service mode until a different thread stops it. The log gets each problem.
 * @param directory  The directory with the settings and the certificate.
 * @param seat       The monitor.
 * @param log        The activity log.
 * @param ready      Called when clients can connect.
 * @param stop       True to stop. A signal handler can change it.
 */
void runSeatServer(const std::string& directory, Seat& seat, ActivityLog& log, std::function<void(int port)> ready,
                   const std::atomic<bool>& stop);

}  // namespace solidvnc::server
