// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <filesystem>

#include "solidvnc/tls/tls_stream.h"

namespace solidvnc::server {

/**
 * Get the certificate of the server. The first call makes it, and the later
 * calls read the same one. Thus the clients know the server again.
 * @param directory  The directory for the certificate and its key.
 * @param name       The name of the computer.
 * @throws std::runtime_error  The files are damaged, or the program cannot write them.
 */
tls::Credentials loadCredentials(const std::filesystem::path& directory, const std::string& name);

}  // namespace solidvnc::server
