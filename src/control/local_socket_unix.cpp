// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>
#include <optional>
#include <stdexcept>

#include "control/local_socket.h"
#include "control/socket_stream.h"
#include "solidvnc/base/files.h"

namespace solidvnc::server {
namespace {

/** A local socket and its address. */
struct LocalSocket {
    int handle;
    sockaddr_un address;

    const sockaddr* name() const { return reinterpret_cast<const sockaddr*>(&address); }
};

/**
 * Make a local socket.
 * @param path  The path of the socket file.
 */
LocalSocket makeSocket(const std::string& path) {
    LocalSocket result{};
    result.address.sun_family = AF_UNIX;
    if (path.size() >= sizeof result.address.sun_path) throw std::runtime_error("The path of the socket is too long.");
    std::memcpy(result.address.sun_path, path.c_str(), path.size());
    result.handle = socket(AF_UNIX, SOCK_STREAM, 0);
    if (result.handle < 0) throw std::runtime_error("The system cannot make a socket.");
    return result;
}

/**
 * Get the user on the other side of a local connection.
 * @param socket  The connection.
 */
std::optional<uid_t> peerOf(int socket) {
#ifdef __linux__
    ucred peer{};
    socklen_t size = sizeof peer;
    if (getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0) return std::nullopt;
    return peer.uid;
#else
    uid_t user = 0;
    gid_t group = 0;
    if (getpeereid(socket, &user, &group) != 0) return std::nullopt;
    return user;
#endif
}

}  // namespace

std::string controlAddress(ServerMode mode) {
    return mode == ServerMode::Service ? "/var/run/solidvnc/control" : joinPath(settingsDirectory(), "control");
}

LocalListener::LocalListener(std::string address, ServerMode mode) : address_(std::move(address)), mode_(mode) {
    if (connectLocal(address_, mode)) throw AlreadyOperates();
    const LocalSocket local = makeSocket(address_);
    socket_ = local.handle;
    unlink(address_.c_str());  // The file of a server that ended without a cleanup.
    const mode_t access = mode == ServerMode::Service ? 0666 : 0600;
    if (bind(socket_, local.name(), sizeof local.address) != 0 || chmod(address_.c_str(), access) != 0 ||
        listen(socket_, 8) != 0) {
        close(socket_);
        throw std::runtime_error("The server cannot open " + address_ + ".");
    }
}

LocalListener::~LocalListener() {
    close(socket_);
    unlink(address_.c_str());
}

LocalConnection LocalListener::accept() {
    while (!stopped_) {
        pollfd ready{socket_, POLLIN, 0};
        if (poll(&ready, 1, 200) <= 0) continue;
        const int client = ::accept(socket_, nullptr, nullptr);
        if (client < 0) continue;
        auto stream = std::make_unique<SocketStream>(client);
        const auto user = peerOf(client);
        const bool administrator = user && (*user == 0 || *user == geteuid());
        if (administrator || mode_ == ServerMode::Service) return {std::move(stream), administrator, user.value_or(kNoLogin)};
    }
    return {};
}

std::unique_ptr<Stream> connectLocal(const std::string& address, ServerMode mode) {
    const LocalSocket local = makeSocket(address);
    auto stream = std::make_unique<SocketStream>(local.handle);
    if (connect(local.handle, local.name(), sizeof local.address) != 0) return nullptr;
    // A program of a different user must not look like the server.
    const uid_t expected = mode == ServerMode::Service ? 0 : geteuid();
    if (peerOf(local.handle) != expected) return nullptr;
    return stream;
}

}  // namespace solidvnc::server
