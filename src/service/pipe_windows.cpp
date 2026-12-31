// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "pipe_windows.h"

#include <algorithm>
#include <atomic>
#include <string>

namespace solidvnc::server {
namespace {

/** Make an event for one thread at a time. */
Handle makeEvent() {
    Handle event(CreateEventA(nullptr, TRUE, FALSE, nullptr));
    if (!event) throw windowsError("CreateEvent");
    return event;
}

}  // namespace

class PipeStream::Use {
public:
    /** @param stream  The stream. */
    explicit Use(PipeStream& stream) : stream_(stream) {
        const std::scoped_lock lock(stream_.mutex_);
        open_ = !stream_.ended_;
        ++stream_.users_;
    }
    ~Use() {
        const std::scoped_lock lock(stream_.mutex_);
        if (--stream_.users_ == 0 && stream_.ended_) stream_.pipe_.reset();
    }
    Use(const Use&) = delete;
    Use& operator=(const Use&) = delete;

    /** Tell if the thread can use the pipe. */
    bool open() const { return open_; }

private:
    PipeStream& stream_;
    bool open_ = false;
};

PipeStream::PipeStream(Handle pipe)
    : pipe_(std::move(pipe)), stopped_(makeEvent()), readEvent_(makeEvent()), writeEvent_(makeEvent()) {}

void PipeStream::shutdown() noexcept {
    SetEvent(stopped_.get());
    const std::scoped_lock lock(mutex_);
    ended_ = true;
    if (users_ == 0) pipe_.reset();
}

DWORD PipeStream::finish(BOOL started, OVERLAPPED& operation) {
    if (!started && GetLastError() != ERROR_IO_PENDING) return 0;
    const HANDLE events[] = {stopped_.get(), operation.hEvent};
    // Windows uses the memory of the caller until the operation ends, thus always wait for the end.
    if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) CancelIo(pipe_.get());
    DWORD count = 0;
    return GetOverlappedResult(pipe_.get(), &operation, &count, TRUE) ? count : 0;
}

std::size_t PipeStream::readSome(std::span<std::uint8_t> out) {
    const Use use(*this);
    if (!use.open()) return 0;
    OVERLAPPED operation{};
    operation.hEvent = readEvent_.get();
    const BOOL started = ReadFile(pipe_.get(), out.data(), static_cast<DWORD>(out.size()), nullptr, &operation);
    return finish(started, operation);
}

void PipeStream::write(std::span<const std::uint8_t> data) {
    const Use use(*this);
    while (!data.empty()) {
        if (!use.open()) throw std::runtime_error("The connection to the helper is closed.");
        OVERLAPPED operation{};
        operation.hEvent = writeEvent_.get();
        const auto part = static_cast<DWORD>(std::min<std::size_t>(data.size(), 64 * 1024));
        const DWORD count = finish(WriteFile(pipe_.get(), data.data(), part, nullptr, &operation), operation);
        if (count == 0) throw std::runtime_error("The connection to the helper ended.");
        data = data.subspan(count);
    }
}

Pipe makePipe() {
    static std::atomic<unsigned> number{0};
    const std::string name =
        "\\\\.\\pipe\\SolidVNC-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++number);
    // The pipe permits one client only, and this function is this client.
    // Thus no other program can connect, or make the pipe before us.
    constexpr DWORD kBuffer = 256 * 1024;
    Handle service(CreateNamedPipeA(name.c_str(),
                                    PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                    PIPE_TYPE_BYTE | PIPE_WAIT, 1, kBuffer, kBuffer, 0, nullptr));
    if (service.get() == INVALID_HANDLE_VALUE) {
        static_cast<void>(service.release());
        throw windowsError("CreateNamedPipe");
    }
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    Handle helper(CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, &inherit, OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr));
    if (helper.get() == INVALID_HANDLE_VALUE) {
        static_cast<void>(helper.release());
        throw windowsError("CreateFile");
    }
    return {std::move(service), std::move(helper)};
}

}  // namespace solidvnc::server
