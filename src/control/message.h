// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages between the server and the window with its settings. A Go
// program can use them too. docs/control-channel.md describes them.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "solidvnc/base/stream.h"

namespace solidvnc::server {

/** The version of the messages. The server sends it in each state. */
inline constexpr int kControlVersion = 1;

/** One message: a type, and lines with a name and a value. */
struct ControlMessage {
    std::string type;
    std::vector<std::pair<std::string, std::string>> values;  ///< A name can occur more than one time.

    /**
     * Get the first value with a name.
     * @param name  The name.
     * @return The value, or an empty text.
     */
    std::string value(std::string_view name) const;

    /**
     * Get all of the values with a name.
     * @param name  The name.
     */
    std::vector<std::string> all(std::string_view name) const;

    bool operator==(const ControlMessage&) const = default;
};

/**
 * Make the text of a message. Control characters in a value become spaces,
 * thus the text from a client cannot add a line.
 * @param message  The message.
 */
std::string formatControl(const ControlMessage& message);

/**
 * Make a "chat" message. Each line of the text is one value.
 * @param text    The UTF-8 text.
 * @param sender  The user who wrote it, or an empty text for the person at the computer.
 */
ControlMessage makeChat(const std::string& text, const std::string& sender = {});

/**
 * Get the text of a "chat" message.
 * @param message  The message.
 */
std::string chatText(const ControlMessage& message);

/** Reads messages from a stream. */
class ControlReader {
public:
    static constexpr std::size_t kMaxLength = 256 * 1024;  ///< The limit for one message protects the memory.

    /** @param stream  The connection. It must exist longer than this object. */
    explicit ControlReader(Stream& stream) : stream_(stream) {}

    /**
     * Wait for a message.
     * @return The message, or nothing at the end, or if the other side sent a wrong message.
     */
    std::optional<ControlMessage> receive();

private:
    /**
     * Read one line, without its end.
     * @return The line, or nothing at the end of the connection.
     */
    std::optional<std::string> readLine();

    Stream& stream_;
    std::string received_;  ///< The bytes that no message used until now.
};

/**
 * Send a message.
 * @param stream   The connection.
 * @param message  The message.
 * @throws std::runtime_error  The connection ended.
 */
void sendControl(Stream& stream, const ControlMessage& message);

}  // namespace solidvnc::server
