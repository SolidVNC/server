// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>

#ifdef _WIN32
#include "control/pipe_windows.h"
#else
#include <sys/socket.h>

#include <stdexcept>

#include "control/socket_stream.h"
#endif

namespace solidvnc::server {

/** Two ends of the connection that the service and the helper use on this system. */
struct StreamPair {
    std::unique_ptr<Stream> service;
    std::unique_ptr<Stream> helper;
};

/** Make a connection in this program. */
inline StreamPair makeStreamPair() {
#ifdef _WIN32
    Pipe pipe = makePipe();
    return {std::make_unique<PipeStream>(std::move(pipe.service)), std::make_unique<PipeStream>(std::move(pipe.helper))};
#else
    int sockets[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) != 0) throw std::runtime_error("socketpair failed.");
    return {std::make_unique<SocketStream>(sockets[0]), std::make_unique<SocketStream>(sockets[1])};
#endif
}

}  // namespace solidvnc::server
