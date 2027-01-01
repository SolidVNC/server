// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Local connections between two programs of one computer: a socket file, or
// a named pipe on Windows. The other computers of the network cannot connect.
#pragma once

#include <atomic>
#include <memory>
#include <stdexcept>
#include <string>

#include "solidvnc/base/stream.h"

#ifdef _WIN32
#include "control/pipe_windows.h"
#endif

namespace solidvnc::server {

/** The server that a local connection goes to. */
enum class ServerMode {
    User,     ///< The server that the current user started. No other user can connect to it.
    Service,  ///< The service. All local users can see its state, and administrators can change it.
};

/**
 * Get the name of the socket file or of the pipe.
 * @param mode  The server.
 */
std::string controlAddress(ServerMode mode);

/** A different server of the same mode operates on this computer. */
class AlreadyOperates : public std::runtime_error {
public:
    AlreadyOperates() : std::runtime_error("A SolidVNC server already operates.") {}
};

/** The system did not tell who the other side is. */
inline constexpr std::uint32_t kNoLogin = 0xFFFFFFFF;

/** A connection that the listener accepted. */
struct LocalConnection {
    std::unique_ptr<Stream> stream;
    bool administrator = false;  ///< The other side has the rights to change the server.
    /** The user identifier on Linux and macOS, or the number of the session on Windows. */
    std::uint32_t login = kNoLogin;
};

/** Accepts local connections. */
class LocalListener {
public:
    /**
     * Start to listen.
     * @param address  The address from controlAddress().
     * @param mode     Selects who can connect.
     * @throws AlreadyOperates     A different server uses the address.
     * @throws std::runtime_error  The system does not permit the address.
     */
    LocalListener(std::string address, ServerMode mode);
    ~LocalListener();
    LocalListener(const LocalListener&) = delete;
    LocalListener& operator=(const LocalListener&) = delete;

    /**
     * Wait for a connection. Only one thread at a time can call this function.
     * @return The connection. Its stream is null after stop().
     */
    LocalConnection accept();

    /** Make accept() stop in less than one second. */
    void stop() noexcept { stopped_ = true; }

private:
    const std::string address_;
    const ServerMode mode_;
    std::atomic<bool> stopped_{false};
#ifdef _WIN32
    /**
     * Make the next end of the pipe.
     * @param first  True for the first one. Then the pipe must not exist.
     */
    Handle makeEnd(bool first) const;

    Handle next_;
    Handle connected_;  ///< The event of the operation that waits for a client.
#else
    int socket_ = -1;
#endif
};

/**
 * Connect to a server on this computer.
 * @param address  The address from controlAddress().
 * @param mode     The mode of the server. The function refuses a service that has no rights of the system.
 * @return The connection, or null if there is no such server.
 */
std::unique_ptr<Stream> connectLocal(const std::string& address, ServerMode mode);

}  // namespace solidvnc::server
