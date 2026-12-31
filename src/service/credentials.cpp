// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "credentials.h"

#include <fstream>
#include <iterator>

namespace solidvnc::server {
namespace {

namespace fs = std::filesystem;

/**
 * Read a full file.
 * @param path  The file.
 */
std::string readText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("The server cannot read the file " + path.string() + ".");
    return {std::istreambuf_iterator<char>(file), {}};
}

/**
 * Write a file that only the owner can read. On Windows, the directory of the
 * user already has this protection.
 * @param path  The file.
 * @param text  The contents.
 */
void writePrivate(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    // Set the protection while the file is empty.
    fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write);
    if (!(file << text).flush()) throw std::runtime_error("The server cannot write the file " + path.string() + ".");
}

}  // namespace

tls::Credentials loadCredentials(const fs::path& directory, const std::string& name) {
    const fs::path certificate = directory / "server.crt";
    const fs::path key = directory / "server.key";
    if (fs::exists(certificate) && fs::exists(key)) {
        return tls::Credentials::fromPem(readText(certificate), readText(key));
    }
    // Do not change the protection of a directory that already exists.
    if (fs::create_directories(directory)) fs::permissions(directory, fs::perms::owner_all);
    tls::Credentials credentials = tls::Credentials::generate(name);
    writePrivate(key, credentials.keyPem());
    writePrivate(certificate, credentials.certificatePem());
    return credentials;
}

}  // namespace solidvnc::server
