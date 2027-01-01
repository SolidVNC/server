// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Changes the functions of FileDesk and FileDeskListener to messages between
// the service and the helper, and back.
#pragma once

#include "helper_channel.h"
#include "solidvnc/files/file_desk.h"

namespace solidvnc::server {

/** Sends the work for files to the helper. */
class FileDeskSender {
public:
    /** @param channel  The connection to the helper. It must exist longer than this object. */
    explicit FileDeskSender(Channel& channel) : channel_(channel) {}

    // The functions have the same names and parameters as in FileDesk.
    void receive(DeskNumber number, const FileInfo& info, const std::string& source);
    void write(DeskNumber number, const FileBlock& data);
    void finish(DeskNumber number);
    void open(DeskNumber number, const std::string& path);
    void read(DeskNumber number, std::uint64_t position, std::size_t count);
    void close(DeskNumber number, bool keepPart);

private:
    Channel& channel_;
};

/** Sends the results for files to the service. */
class FileResultSender : public FileDeskListener {
public:
    /** @param channel  The connection to the service. It must exist longer than this object. */
    explicit FileResultSender(Channel& channel) : channel_(channel) {}

    /** The service knows the user of the helper. */
    void onDeskChanged(const std::string&) override {}
    void onWritten(DeskNumber number, std::uint64_t position) override;
    void onSaved(DeskNumber number, const std::string& path) override;
    void onOpened(DeskNumber number, const FileInfo& info) override;
    void onRead(DeskNumber number, FileBlock data) override;
    void onFailed(DeskNumber number, FileStop reason) override;

private:
    Channel& channel_;
};

/**
 * Do the work of a message from the service.
 * @param frame  The message.
 * @param desk   Does the work.
 * @return False if the message is not for files.
 * @throws ProtocolError  The message is too short.
 */
bool useFileMessage(Frame& frame, FileDesk& desk);

/**
 * Give a message from the helper to a listener.
 * @param frame     The message.
 * @param listener  Gets the result.
 * @throws ProtocolError  The message is not correct.
 */
void useFileResult(Frame& frame, FileDeskListener& listener);

/**
 * Tell if a message has a result for a file.
 * @param type  The type.
 */
constexpr bool isFileResult(Message type) { return type >= Message::FileWritten && type <= Message::FileFailed; }

/**
 * Tell if a message has work for a file.
 * @param type  The type.
 */
constexpr bool isFileWork(Message type) { return type >= Message::FileReceive && type <= Message::FileClose; }

}  // namespace solidvnc::server
