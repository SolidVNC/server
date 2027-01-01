// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "file_messages.h"

#include <algorithm>

#include "solidvnc/base/error.h"

namespace solidvnc::server {
namespace {

/** The largest block for one read. The limit protects the memory of the helper. */
constexpr std::uint32_t kMaxRead = Channel::kMaxLength / 4;

/**
 * Add a 64-bit number.
 * @param contents  Gets the number.
 * @param value     The number.
 */
ByteWriter& addU64(ByteWriter& contents, std::uint64_t value) {
    return contents.u32(static_cast<std::uint32_t>(value >> 32)).u32(static_cast<std::uint32_t>(value));
}

/**
 * Make the start of a message with the properties of a file, but without the name.
 * @param number  The number of the file.
 * @param info    The properties.
 */
ByteWriter describe(DeskNumber number, const FileInfo& info) {
    ByteWriter contents;
    contents.u32(number);
    addU64(addU64(contents, info.size), static_cast<std::uint64_t>(info.modified));
    return contents;
}

/**
 * Read the properties of a file, but not the name.
 * @param frame  The message.
 */
FileInfo readInfo(Frame& frame) {
    FileInfo info;
    info.size = frame.u64();
    info.modified = static_cast<std::int64_t>(frame.u64());
    return info;
}

/**
 * Read the remaining bytes of a message.
 * @param frame  The message.
 */
FileBlock readBlock(Frame& frame) {
    const auto bytes = frame.take(frame.left());
    return std::make_shared<const std::vector<std::uint8_t>>(bytes.begin(), bytes.end());
}

}  // namespace

void FileDeskSender::receive(DeskNumber number, const FileInfo& info, const std::string& source) {
    ByteWriter contents = describe(number, info);
    contents.u32(static_cast<std::uint32_t>(source.size())).text(source).text(info.name);
    channel_.send(Message::FileReceive, contents);
}

void FileDeskSender::write(DeskNumber number, const FileBlock& data) {
    channel_.send(Message::FileWrite, ByteWriter().u32(number), *data);
}

void FileDeskSender::finish(DeskNumber number) { channel_.send(Message::FileFinish, ByteWriter().u32(number)); }

void FileDeskSender::open(DeskNumber number, const std::string& path) {
    channel_.send(Message::FileOpen, ByteWriter().u32(number).text(path));
}

void FileDeskSender::read(DeskNumber number, std::uint64_t position, std::size_t count) {
    ByteWriter contents;
    contents.u32(number);
    addU64(contents, position).u32(static_cast<std::uint32_t>(std::min<std::size_t>(count, kMaxRead)));
    channel_.send(Message::FileRead, contents);
}

void FileDeskSender::close(DeskNumber number, bool keepPart) {
    channel_.send(Message::FileClose, ByteWriter().u32(number).u8(keepPart));
}

void FileResultSender::onWritten(DeskNumber number, std::uint64_t position) {
    ByteWriter contents;
    contents.u32(number);
    channel_.send(Message::FileWritten, addU64(contents, position));
}

void FileResultSender::onSaved(DeskNumber number, const std::string& path) {
    channel_.send(Message::FileSaved, ByteWriter().u32(number).text(path));
}

void FileResultSender::onOpened(DeskNumber number, const FileInfo& info) {
    channel_.send(Message::FileOpened, describe(number, info).text(info.name));
}

void FileResultSender::onRead(DeskNumber number, FileBlock data) {
    channel_.send(Message::FileData, ByteWriter().u32(number), *data);
}

void FileResultSender::onFailed(DeskNumber number, FileStop reason) {
    channel_.send(Message::FileFailed, ByteWriter().u32(number).u8(static_cast<std::uint8_t>(reason)));
}

bool useFileMessage(Frame& frame, FileDesk& desk) {
    if (!isFileWork(frame.type())) return false;
    const DeskNumber number = frame.u32();
    switch (frame.type()) {
        case Message::FileReceive: {
            FileInfo info = readInfo(frame);
            const std::string source = frame.text(frame.u32());
            info.name = frame.text();
            desk.receive(number, info, source);
            break;
        }
        case Message::FileWrite: desk.write(number, readBlock(frame)); break;
        case Message::FileFinish: desk.finish(number); break;
        case Message::FileOpen: desk.open(number, frame.text()); break;
        case Message::FileRead: {
            const std::uint64_t position = frame.u64();
            desk.read(number, position, std::min(frame.u32(), kMaxRead));
            break;
        }
        default: desk.close(number, frame.u8() != 0); break;
    }
    return true;
}

void useFileResult(Frame& frame, FileDeskListener& listener) {
    const DeskNumber number = frame.u32();
    switch (frame.type()) {
        case Message::FileWritten: listener.onWritten(number, frame.u64()); break;
        case Message::FileSaved: listener.onSaved(number, frame.text()); break;
        case Message::FileOpened: {
            FileInfo info = readInfo(frame);
            info.name = frame.text();
            listener.onOpened(number, info);
            break;
        }
        case Message::FileData: listener.onRead(number, readBlock(frame)); break;
        default: listener.onFailed(number, static_cast<FileStop>(std::min(frame.u8(), static_cast<std::uint8_t>(FileStop::Other)))); break;
    }
}

}  // namespace solidvnc::server
