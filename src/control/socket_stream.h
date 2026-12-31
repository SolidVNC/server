// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The connection between the service and the helper on Linux and macOS.
#pragma once

#include "solidvnc/base/stream.h"

namespace solidvnc::server {

/** One end of a local socket. */
class SocketStream : public Stream {
public:
    /** @param socket  The socket. The object closes it. */
    explicit SocketStream(int socket) : socket_(socket) {}
    ~SocketStream() override;
    SocketStream(const SocketStream&) = delete;
    SocketStream& operator=(const SocketStream&) = delete;

    std::size_t readSome(std::span<std::uint8_t> out) override;
    void write(std::span<const std::uint8_t> data) override;
    void shutdown() noexcept override;

private:
    int socket_;
};

}  // namespace solidvnc::server
