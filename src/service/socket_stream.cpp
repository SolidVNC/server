// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "socket_stream.h"

#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <stdexcept>

namespace solidvnc::server {

// macOS has no such option. There, the program ignores the signal SIGPIPE.
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

SocketStream::~SocketStream() { close(socket_); }

std::size_t SocketStream::readSome(std::span<std::uint8_t> out) {
    ssize_t count;
    do count = recv(socket_, out.data(), out.size(), 0);
    while (count < 0 && errno == EINTR);
    return count > 0 ? static_cast<std::size_t>(count) : 0;
}

void SocketStream::write(std::span<const std::uint8_t> data) {
    while (!data.empty()) {
        const ssize_t count = send(socket_, data.data(), data.size(), MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error("The connection to the helper ended.");
        data = data.subspan(static_cast<std::size_t>(count));
    }
}

void SocketStream::shutdown() noexcept { ::shutdown(socket_, SHUT_RDWR); }

}  // namespace solidvnc::server
