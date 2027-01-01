// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts that user mode and service mode have in common.
#pragma once

#include <string>

#include "service/settings.h"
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
 * Read the file "server.conf", and then the policies of the organization.
 * @param directory  The directory of the file.
 * @throws std::exception  The file or a policy is not correct. Then the server must not operate.
 */
ServerSettings loadManagedSettings(const std::string& directory);

/**
 * Write what the user of a client compares: the name, the port, the signature and the catchphrase.
 * @param credentials  The certificate.
 * @param port         The port.
 */
void showIdentity(const tls::Credentials& credentials, int port);

}  // namespace solidvnc::server
