// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>

#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/**
 * Get the certificate of the server. The first call makes it, and the later
 * calls read the same one. Thus the clients know the server again.
 * @param directory  The directory for the certificate and its key. It must exist.
 * @param name       The name of the computer.
 * @throws std::runtime_error  One of the two files is missing or damaged, or the
 *                             program cannot write them.
 */
tls::Credentials loadCredentials(const std::string& directory, const std::string& name);

/**
 * Get the secret that gives this computer its permanent code at a gateway. The first call makes it.
 * @param directory  The directory with the file "gateway.key".
 */
std::string loadGatewaySecret(const std::string& directory);

}  // namespace solidvnc::server
