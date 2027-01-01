// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "credentials.h"

#include <stdexcept>

#include "solidvnc/base/files.h"

namespace solidvnc::server {

tls::Credentials loadCredentials(const std::string& directory, const std::string& name) {
    const std::string certificateFile = joinPath(directory, "server.crt");
    const std::string keyFile = joinPath(directory, "server.key");
    const auto certificate = readFile(certificateFile);
    const auto key = readFile(keyFile);
    if (certificate && key) return tls::Credentials::fromPem(*certificate, *key);
    if (certificate || key) {
        // Do not make a new certificate here, because then each client warns its user.
        throw std::runtime_error("The server needs the two files " + certificateFile + " and " + keyFile + ".");
    }
    tls::Credentials credentials = tls::Credentials::generate(name);
    writeFile(keyFile, credentials.keyPem(), FileAccess::Owner);
    writeFile(certificateFile, credentials.certificatePem());
    return credentials;
}

}  // namespace solidvnc::server
