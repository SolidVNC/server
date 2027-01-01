// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages between the service and its helper. The helper operates on the
// desktop of a user. docs/helper-channel.md describes the messages.
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::server {

/** The type of a message. */
enum class Message : std::uint8_t {
    // From the service to the helper.
    Screen = 1,        ///< Start or stop to read the screen: active (u8), DirectX (u8).
    Grab = 2,          ///< Send the changes: the maximum wait in milliseconds (u32).
    Key = 3,           ///< A key: X11 key symbol (u32), down (u8).
    Move = 4,          ///< The pointer: x (s32), y (s32).
    PointerButton = 5, ///< A button: number (u8), down (u8).
    SetClipboard = 6,  ///< The new text of the clipboard.
    Request = 7,       ///< Work with an answer: number (u32), action (u8), parameters.

    // Files. Each message starts with the number of the file (u32). FileDesk explains the work.
    FileReceive = 8,   ///< FileInfo, source length (u32), source, name.
    FileWrite = 9,     ///< The bytes.
    FileFinish = 10,
    FileOpen = 11,     ///< The path.
    FileRead = 12,     ///< Position (u64), count (u32).
    FileClose = 13,    ///< Keep the part (u8).

    // From the helper to the service.
    Rows = 64,         ///< Changed rows: width, height, first row (u32), and the pixels.
    Grabbed = 65,      ///< The end of a Grab: result (u8), cause.
    ClipboardText = 66,///< The clipboard has new text.
    Reply = 67,        ///< The answer to a request: number (u32), result (u8), cause.
    Problem = 68,      ///< Some work without an answer failed: cause.
    Pointer = 69,      ///< The new shape of the pointer: width, height (u32), hotspot x, y (s32), pixels.
    Monitors = 70,     ///< The areas of the monitors: x, y, width, height (s32) for each. It follows the rows.
    Sound = 71,        ///< Sound with 48,000 samples in each second: left, right (s16, little-endian).

    // The results for files. Each message starts with the number of the file (u32).
    FileWritten = 72,  ///< Position (u64).
    FileSaved = 73,    ///< The path.
    FileOpened = 74,   ///< FileInfo, name.
    FileData = 75,     ///< The bytes. There are none at the end of the file.
    FileFailed = 76,   ///< FileStop (u8).
};

/** The work of a request. */
enum class Action : std::uint8_t {
    OpenInput = 1,
    OpenClipboard = 2,
    StartEffect = 3,  ///< The kind of the effect (u8).
    EndEffect = 4,    ///< The kind of the effect (u8).
    Ask = 5,          ///< Seconds (u32), title length (u32), title, text.
    Notify = 6,       ///< Title length (u32), title, text.
    Lock = 7,
    LogOff = 8,
    Unlock = 9,       ///< The password that the helper types on the lock screen.
    OpenPointer = 10, ///< Send Message::Pointer for each new shape.
    ClosePointer = 11,
    OpenSound = 12,   ///< Send Message::Sound while a program plays sound.
    CloseSound = 13,
};

/** The result of a request or a grab. */
enum class Outcome : std::uint8_t {
    Yes = 0,           ///< The work is complete, the person accepted, or the screen changed.
    No = 1,            ///< The person refused, or the screen did not change.
    NotAvailable = 2,  ///< The system does not have the function.
    NotPermitted = 3,  ///< The program does not have the permission.
    Failed = 4,        ///< A different problem.
};

/** One message. The functions read its values, in sequence. */
class Frame {
public:
    /**
     * Make a message from the channel.
     * @param type  The type.
     * @param data  The contents.
     */
    Frame(Message type, std::vector<std::uint8_t> data) : type_(type), data_(std::move(data)) {}

    Message type() const { return type_; }

    // Each function throws ProtocolError if the message is too short.
    std::uint8_t u8() { return take(1)[0]; }
    std::uint32_t u32();
    std::uint64_t u64();
    std::int32_t s32() { return static_cast<std::int32_t>(u32()); }

    /**
     * Read a text.
     * @param length  The number of bytes.
     */
    std::string text(std::size_t length);

    /** Read the text up to the end of the message. */
    std::string text() { return text(data_.size() - position_); }

    /**
     * Get the next bytes.
     * @param count  The number of bytes.
     */
    std::span<const std::uint8_t> take(std::size_t count);

    /** Get the number of bytes up to the end. */
    std::size_t left() const { return data_.size() - position_; }

private:
    Message type_;
    std::vector<std::uint8_t> data_;
    std::size_t position_ = 0;
};

/**
 * Sends and receives messages through a stream.
 *
 * Each message is its type (u8), the length of its contents (u32) and the
 * contents. All threads can send. Only one thread can receive.
 */
class Channel {
public:
    static constexpr std::uint32_t kMaxLength = 4 * 1024 * 1024;  ///< The limit protects the service.

    /** @param stream  The connection. */
    explicit Channel(std::unique_ptr<Stream> stream) : stream_(std::move(stream)), reader_(*stream_) {}

    /**
     * Send a message. If the other side is gone, the function has no effect.
     * receive() then also tells the end.
     * @param type      The type.
     * @param contents  The contents.
     * @param pixels    More contents, which the function does not copy.
     */
    void send(Message type, const ByteWriter& contents = {}, std::span<const std::uint8_t> pixels = {});

    /**
     * Wait for a message.
     * @return The message, or nothing at the end.
     */
    std::optional<Frame> receive();

    /** End the connection. Any thread can call this function. */
    void close() { stream_->shutdown(); }

private:
    std::unique_ptr<Stream> stream_;
    ByteReader reader_;
    std::mutex mutex_;  ///< Protects the sending side.
};

/**
 * Get the result for the exception that the caller handles now.
 * @param cause  Gets the message.
 */
Outcome outcomeOfException(std::string& cause);

/**
 * Throw the exception for a result.
 * @param outcome  The result. Yes and No throw nothing.
 * @param cause    The message.
 */
void throwOutcome(Outcome outcome, const std::string& cause);

}  // namespace solidvnc::server
