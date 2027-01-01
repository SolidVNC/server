// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "logon_pipe.h"

#include <sddl.h>

#include <array>
#include <memory>
#include <stdexcept>

#include "solidvnc/base/byte_writer.h"
#include "solidvnc/base/text.h"

namespace solidvnc::server {
namespace {

constexpr char kPipeName[] = "\\\\.\\pipe\\SolidVNC-logon";

/** Closes a Windows handle. */
struct Closer {
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Owner = std::unique_ptr<void, Closer>;

/**
 * Take one text from the start of a message. Each text has its length in two bytes.
 * @param message  The message. The function removes the text from it.
 */
std::optional<std::string> takeText(std::string_view& message) {
    if (message.size() < 2) return std::nullopt;
    const std::size_t length = static_cast<unsigned char>(message[0]) * 256U + static_cast<unsigned char>(message[1]);
    if (message.size() < length + 2) return std::nullopt;
    std::string text(message.substr(2, length));
    message.remove_prefix(length + 2);
    return text;
}

}  // namespace

LogonData::~LogonData() { wipe(password); }

bool offerLogon(const LogonData& data, HANDLE stop, DWORD milliseconds) {
    // Windows XP and earlier use a different logon screen, thus the import can be static only in new builds.
    using Convert = BOOL WINAPI(LPCSTR, DWORD, PSECURITY_DESCRIPTOR*, PULONG);
    const auto convert = reinterpret_cast<Convert*>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleA("advapi32.dll"), "ConvertStringSecurityDescriptorToSecurityDescriptorA")));
    PSECURITY_DESCRIPTOR security = nullptr;
    if (!convert || !convert("D:P(A;;GA;;;SY)", SDDL_REVISION_1, &security, nullptr)) {
        throw std::runtime_error("The program cannot protect the pipe to the logon screen.");
    }
    SECURITY_ATTRIBUTES attributes{sizeof attributes, security, FALSE};
    const HANDLE handle = CreateNamedPipeA(
        kPipeName, PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, &attributes);
    LocalFree(security);
    if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("The program cannot make the pipe to the logon screen.");
    const Owner pipe(handle);
    const Owner event(CreateEventA(nullptr, TRUE, FALSE, nullptr));

    // Wait for an operation of the pipe, or for the stop event.
    const auto finish = [&](OVERLAPPED& operation) {
        const HANDLE events[] = {event.get(), stop};
        if (WaitForMultipleObjects(2, events, FALSE, milliseconds) != WAIT_OBJECT_0) CancelIo(pipe.get());
        DWORD count = 0;
        return GetOverlappedResult(pipe.get(), &operation, &count, TRUE) != FALSE;
    };

    OVERLAPPED connection{};
    connection.hEvent = event.get();
    if (!ConnectNamedPipe(pipe.get(), &connection) && GetLastError() != ERROR_PIPE_CONNECTED &&
        (GetLastError() != ERROR_IO_PENDING || !finish(connection))) {
        return false;
    }

    ByteWriter message;
    for (const std::string* text : {&data.domain, &data.user, &data.password}) {
        message.u16(static_cast<std::uint16_t>(text->size())).text(*text);
    }
    ResetEvent(event.get());
    OVERLAPPED writing{};
    writing.hEvent = event.get();
    const bool started = WriteFile(pipe.get(), message.data().data(), static_cast<DWORD>(message.size()), nullptr,
                                   &writing) ||
                         GetLastError() == ERROR_IO_PENDING;
    const bool sent = started && finish(writing);
    message.wipe();
    // Without this wait, Windows removes the bytes that the other side did not read.
    return sent && FlushFileBuffers(pipe.get());
}

std::optional<LogonData> takeLogon() {
    const HANDLE handle = CreateFileA(kPipeName, GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                      SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return std::nullopt;
    const Owner pipe(handle);
    std::array<char, 4096> buffer{};
    DWORD count = 0;
    // The service sends all of the texts in one operation, and they are smaller than the buffer of the pipe.
    if (!ReadFile(pipe.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr)) return std::nullopt;
    std::string_view message(buffer.data(), count);
    auto domain = takeText(message);
    auto user = takeText(message);
    auto password = takeText(message);
    SecureZeroMemory(buffer.data(), buffer.size());
    if (!domain || !user || !password) return std::nullopt;
    LogonData data;
    data.domain = std::move(*domain);
    data.user = std::move(*user);
    data.password = std::move(*password);
    return data;
}

}  // namespace solidvnc::server
