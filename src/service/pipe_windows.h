// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The connection between the service and the helper on Windows.
#pragma once

#include <memory>
#include <mutex>

#include "platform/windows.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::server {

/** Closes a Windows handle. */
struct HandleCloser {
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, HandleCloser>;

/**
 * One end of a pipe in two directions.
 *
 * The other end finds the end of the connection only when this end is closed.
 * Thus shutdown() closes the pipe as soon as no thread uses it.
 */
class PipeStream : public Stream {
public:
    /** @param pipe  The end of the pipe. It must have the option FILE_FLAG_OVERLAPPED. */
    explicit PipeStream(Handle pipe);

    std::size_t readSome(std::span<std::uint8_t> out) override;
    void write(std::span<const std::uint8_t> data) override;
    void shutdown() noexcept override;

private:
    /** Tells that a thread uses the pipe, and closes the pipe after the last use. */
    class Use;

    /**
     * Wait for the end of an operation, or for shutdown().
     * @param started    The result of the function that started the operation.
     * @param operation  The operation.
     * @return The number of bytes, or 0 if the connection ended.
     */
    DWORD finish(BOOL started, OVERLAPPED& operation);

    std::mutex mutex_;  ///< Protects users_, ended_ and the end of pipe_.
    int users_ = 0;
    bool ended_ = false;
    Handle pipe_;
    Handle stopped_;
    Handle readEvent_;
    Handle writeEvent_;
};

/** The two ends of a new pipe. */
struct Pipe {
    Handle service;
    Handle helper;  ///< A new program can inherit this handle.
};

/**
 * Make a pipe.
 * @throws std::runtime_error  Windows did not make it.
 */
Pipe makePipe();

}  // namespace solidvnc::server
