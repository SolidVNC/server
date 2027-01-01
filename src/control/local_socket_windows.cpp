// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
// Declare all functions of Windows XP. Windows 95 does not have named pipes.
#undef _WIN32_WINNT
#undef WINVER
#define _WIN32_WINNT 0x0501
#define WINVER 0x0501

#include "control/local_socket.h"

#include <aclapi.h>
#include <sddl.h>

#include <exception>
#include <stdexcept>

#include "platform/windows.h"
#include "solidvnc/base/unicode.h"

namespace solidvnc::server {
namespace {

/** Releases memory from LocalAlloc. */
struct LocalRelease {
    void operator()(void* memory) const { LocalFree(memory); }
};
using LocalMemory = std::unique_ptr<void, LocalRelease>;

/** Get the user of this program, as text such as "S-1-5-21-...". */
std::string currentUser() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) throw windowsError("OpenProcessToken");
    const Handle owner(token);
    alignas(TOKEN_USER) BYTE data[256];
    DWORD size = 0;
    char* text = nullptr;
    if (!GetTokenInformation(token, TokenUser, data, sizeof data, &size) ||
        !ConvertSidToStringSidA(reinterpret_cast<TOKEN_USER*>(data)->User.Sid, &text)) {
        throw windowsError("GetTokenInformation");
    }
    const LocalMemory memory(text);
    return text;
}

/**
 * Tell if the client of a pipe is an administrator with active rights.
 * @param pipe  The end of the server.
 */
bool clientIsAdministrator(HANDLE pipe) {
    BYTE group[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof group;
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, group, &size)) return false;
    if (!ImpersonateNamedPipeClient(pipe)) return false;
    BOOL result = FALSE;
    // Without a token, the function examines the client that this thread impersonates.
    if (!CheckTokenMembership(nullptr, group, &result)) result = FALSE;
    // A thread with the wrong user must not continue.
    if (!RevertToSelf()) std::terminate();
    return result != FALSE;
}

/**
 * Get the session of the client of a pipe.
 * @param pipe  The end of the server.
 * @return The number, or kNoLogin. Windows XP and earlier do not have the function.
 */
std::uint32_t clientSession(HANDLE pipe) {
    const auto get = findFunction<BOOL WINAPI(HANDLE, PULONG)>("kernel32.dll", "GetNamedPipeClientSessionId");
    ULONG session = 0;
    return get && get(pipe, &session) ? static_cast<std::uint32_t>(session) : kNoLogin;
}

/**
 * Tell if the system or the administrators made a pipe.
 * @param pipe  The end of the client.
 */
bool systemOwns(HANDLE pipe) {
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR security = nullptr;
    if (GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr,
                        &security) != ERROR_SUCCESS) {
        return false;
    }
    const LocalMemory memory(security);
    return owner && (IsWellKnownSid(owner, WinLocalSystemSid) || IsWellKnownSid(owner, WinBuiltinAdministratorsSid));
}

}  // namespace

std::string controlAddress(ServerMode mode) {
    const std::string service = R"(\\.\pipe\SolidVNC-control)";
    return mode == ServerMode::Service ? service : service + "-" + currentUser();
}

Handle LocalListener::makeEnd(bool first) const {
    // The network has no access. The users can read and write, but they cannot
    // make a second end of the pipe (FILE_CREATE_PIPE_INSTANCE is 4).
    const std::string rights = mode_ == ServerMode::Service
                                   ? "D:P(D;;FA;;;NU)(A;;FA;;;SY)(A;;FA;;;BA)(A;;0x12019b;;;IU)"
                                   : "D:P(D;;FA;;;NU)(A;;FA;;;SY)(A;;FA;;;" + currentUser() + ")";
    PSECURITY_DESCRIPTOR security = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(rights.c_str(), SDDL_REVISION_1, &security, nullptr)) {
        throw windowsError("ConvertStringSecurityDescriptorToSecurityDescriptor");
    }
    const LocalMemory memory(security);
    SECURITY_ATTRIBUTES attributes{sizeof attributes, security, FALSE};
    constexpr DWORD kBuffer = 64 * 1024;
    Handle pipe(CreateNamedPipeA(
        address_.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
        PIPE_TYPE_BYTE | PIPE_WAIT, PIPE_UNLIMITED_INSTANCES, kBuffer, kBuffer, 0, &attributes));
    if (pipe.get() != INVALID_HANDLE_VALUE) return pipe;
    static_cast<void>(pipe.release());
    if (first && GetLastError() == ERROR_ACCESS_DENIED) throw AlreadyOperates();
    throw windowsError("CreateNamedPipe");
}

LocalListener::LocalListener(std::string address, ServerMode mode) : address_(std::move(address)), mode_(mode) {
    next_ = makeEnd(true);
    connected_.reset(CreateEventA(nullptr, TRUE, FALSE, nullptr));
    if (!connected_) throw windowsError("CreateEvent");
}

LocalListener::~LocalListener() = default;

LocalConnection LocalListener::accept() {
    while (!stopped_) {
        if (!next_) next_ = makeEnd(false);
        OVERLAPPED operation{};
        operation.hEvent = connected_.get();
        bool connected = ConnectNamedPipe(next_.get(), &operation) || GetLastError() == ERROR_PIPE_CONNECTED;
        if (!connected && GetLastError() == ERROR_IO_PENDING) {
            while (!stopped_ && WaitForSingleObject(connected_.get(), 200) == WAIT_TIMEOUT) {}
            if (stopped_) CancelIo(next_.get());
            DWORD unused = 0;
            connected = GetOverlappedResult(next_.get(), &operation, &unused, TRUE) != FALSE;
        }
        if (!connected || stopped_) {
            next_.reset();  // The client went away before the server accepted it.
            continue;
        }
        const bool administrator = mode_ == ServerMode::User || clientIsAdministrator(next_.get());
        const std::uint32_t login = clientSession(next_.get());
        return {std::make_unique<PipeStream>(std::move(next_)), administrator, login};
    }
    return {};
}

std::unique_ptr<Stream> connectLocal(const std::string& address, ServerMode mode) {
    for (int i = 0; i < 20; ++i) {
        Handle pipe(CreateFileA(address.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
        if (pipe.get() != INVALID_HANDLE_VALUE) {
            // A program of a different user must not look like the service.
            if (mode == ServerMode::Service && !systemOwns(pipe.get())) return nullptr;
            return std::make_unique<PipeStream>(std::move(pipe));
        }
        static_cast<void>(pipe.release());
        if (GetLastError() != ERROR_PIPE_BUSY) return nullptr;
        Sleep(100);  // The server makes the next end soon.
    }
    return nullptr;
}

}  // namespace solidvnc::server
