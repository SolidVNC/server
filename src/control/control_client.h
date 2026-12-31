// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <optional>

#include "control/local_socket.h"
#include "control/message.h"

namespace solidvnc::server {

/** The connection of a window or a command to the server. */
class ControlClient {
public:
    /**
     * Connect to a server on this computer.
     * @param mode  The mode of the server.
     * @return The connection, or null if there is no such server.
     */
    static std::unique_ptr<ControlClient> connect(ServerMode mode);

    /** @param stream  The connection. */
    explicit ControlClient(std::unique_ptr<Stream> stream) : stream_(std::move(stream)), reader_(*stream_) {}

    /**
     * Send a request, and wait for its answer. Do not use this function after a "watch" request.
     * @param request  The request.
     * @throws std::runtime_error  The server refused the request, or the connection ended.
     */
    ControlMessage ask(const ControlMessage& request);

    /**
     * Send a request.
     * @param request  The request.
     * @throws std::runtime_error  The connection ended.
     */
    void send(const ControlMessage& request) { sendControl(*stream_, request); }

    /**
     * Wait for a message.
     * @return The message, or nothing at the end.
     */
    std::optional<ControlMessage> receive() { return reader_.receive(); }

    /** End the connection. Any thread can call this function. */
    void close() { stream_->shutdown(); }

private:
    std::unique_ptr<Stream> stream_;
    ControlReader reader_;
};

}  // namespace solidvnc::server
