// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
// Declare all functions of Windows Vista. This file finds the new ones when the program operates.
#undef _WIN32_WINNT
#undef WINVER
#define _WIN32_WINNT 0x0600
#define WINVER 0x0600

#include "seat_windows.h"

#include <atomic>
#include <thread>
#include <vector>

#include <wtsapi32.h>

#include "accounts_windows.h"
#include "helper_host.h"
#include "logon/logon_pipe.h"
#include "solidvnc/base/unicode.h"

namespace solidvnc::server {
namespace {

constexpr DWORD kNoSession = 0xFFFFFFFF;

// The exit codes of the helper.
constexpr DWORD kNeedsSystem = 20;
constexpr DWORD kNeedsUser = 21;

/**
 * Get a necessary function that old versions of Windows do not have.
 * @param library  The name of the DLL.
 * @param name     The name of the function.
 * @throws NotAvailable  This Windows does not have the function.
 */
template <typename Function>
Function* needFunction(const char* library, const char* name) {
    auto* function = findFunction<Function>(library, name);
    if (!function) throw NotAvailable(std::string("This Windows does not have ") + name + ".");
    return function;
}

/** Limits the handles that a new program inherits to one. Windows XP does not have this function. */
class InheritOne {
public:
    /**
     * Prepare the list.
     * @param startup  Gets the list. It must be the first part of a STARTUPINFOEXA.
     * @param handle   The handle.
     */
    InheritOne(STARTUPINFOEXA& startup, HANDLE handle) : handle_(handle) {
        const auto start = findFunction<decltype(InitializeProcThreadAttributeList)>(
            "kernel32.dll", "InitializeProcThreadAttributeList");
        const auto update =
            findFunction<decltype(UpdateProcThreadAttribute)>("kernel32.dll", "UpdateProcThreadAttribute");
        if (!start || !update) return;
        SIZE_T size = 0;
        start(nullptr, 1, 0, &size);
        memory_.resize(size);
        const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory_.data());
        if (!start(list, 1, 0, &size) ||
            !update(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &handle_, sizeof handle_, nullptr, nullptr)) {
            throw windowsError("UpdateProcThreadAttribute");
        }
        startup.lpAttributeList = list;
        startup.StartupInfo.cb = sizeof(STARTUPINFOEXA);
    }

    ~InheritOne() {
        const auto remove = findFunction<decltype(DeleteProcThreadAttributeList)>("kernel32.dll",
                                                                                 "DeleteProcThreadAttributeList");
        if (remove && !memory_.empty()) remove(reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory_.data()));
    }

    InheritOne(const InheritOne&) = delete;
    InheritOne& operator=(const InheritOne&) = delete;

private:
    HANDLE handle_;
    std::vector<BYTE> memory_;
};

/** Get the token of this process, for a program in a different session. */
Handle copyOwnToken() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), MAXIMUM_ALLOWED, &token)) throw windowsError("OpenProcessToken");
    const Handle own(token);
    HANDLE copy = nullptr;
    if (!DuplicateTokenEx(own.get(), MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary, &copy)) {
        throw windowsError("DuplicateTokenEx");
    }
    return Handle(copy);
}

/**
 * Tell if the user of a session locked the computer.
 * @param session  The number of the session.
 */
bool sessionLocked(DWORD session) {
    const auto query = findFunction<decltype(WTSQuerySessionInformationA)>("wtsapi32.dll", "WTSQuerySessionInformationA");
    const auto release = findFunction<decltype(WTSFreeMemory)>("wtsapi32.dll", "WTSFreeMemory");
    LPSTR data = nullptr;
    DWORD size = 0;
    if (!query || !release || !query(nullptr, session, WTSSessionInfoEx, &data, &size)) return false;
    const auto* info = reinterpret_cast<const WTSINFOEXA*>(data);
    const LONG flags = size >= sizeof *info && info->Level == 1 ? info->Data.WTSInfoExLevel1.SessionFlags : -1;
    release(data);
    // Windows 7 and Windows Server 2008 R2 have the two values in the wrong sequence.
    const DWORD version = GetVersion();
    const bool reversed = LOBYTE(LOWORD(version)) == 6 && HIBYTE(LOWORD(version)) == 1;
    return flags == (reversed ? WTS_SESSIONSTATE_UNLOCK : WTS_SESSIONSTATE_LOCK);
}

/** Get the name of the desktop on the monitor, or an empty text if this account cannot open it. */
std::string inputDesktopName() {
    const HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) return {};
    char name[256] = {};
    DWORD size = 0;
    GetUserObjectInformationA(desktop, UOI_NAME, name, sizeof name - 1, &size);
    CloseDesktop(desktop);
    return name;
}

}  // namespace

/** A helper that the seat started. */
class WindowsSeat::Process : public HelperProcess {
public:
    /**
     * Keep a process.
     * @param seat     Gets the exit code.
     * @param process  The process.
     */
    Process(WindowsSeat& seat, Handle process) : seat_(seat), process_(std::move(process)) {}

    ~Process() override {
        // The connection is closed now, thus the helper ends its changes and then ends.
        if (WaitForSingleObject(process_.get(), 3000) != WAIT_OBJECT_0) TerminateProcess(process_.get(), 1);
    }

    bool running() override {
        DWORD code = 0;
        if (GetExitCodeProcess(process_.get(), &code) && code == STILL_ACTIVE) return true;
        seat_.helperEnded(code);
        return false;
    }

private:
    WindowsSeat& seat_;
    Handle process_;
};

DWORD WindowsSeat::session() {
    // Windows 2000 and earlier have only one session for the monitor.
    static const auto get =
        findFunction<decltype(WTSGetActiveConsoleSessionId)>("kernel32.dll", "WTSGetActiveConsoleSessionId");
    return get ? get() : 0;
}

Handle WindowsSeat::userToken() {
    static const auto get = findFunction<BOOL WINAPI(ULONG, PHANDLE)>("wtsapi32.dll", "WTSQueryUserToken");
    HANDLE token = nullptr;
    if (!get || !get(session(), &token)) return nullptr;
    return Handle(token);
}

void WindowsSeat::helperEnded(DWORD exitCode) {
    if (exitCode == kNeedsSystem) needsSystem_ = true;
    if (exitCode == kNeedsUser) needsSystem_ = false;
}

std::string WindowsSeat::desktop() {
    const DWORD current = session();
    if (current != std::exchange(lastSession_, current)) needsSystem_ = false;
    if (current == kNoSession) return {};
    return std::to_string(current) + (!needsSystem_ && userToken() ? " user" : " system");
}

bool WindowsSeat::someoneLoggedOn() { return userToken() != nullptr; }

WindowsSeat::~WindowsSeat() { stopLogon(); }

void WindowsSeat::stopLogon() {
    const std::scoped_lock lock(logonMutex_);
    if (!logon_.joinable()) return;
    SetEvent(logonStop_.get());
    logon_.join();
}

bool WindowsSeat::hasMonitor(std::uint32_t login) { return login != kNoSession && session() == login; }

LogonStep WindowsSeat::logOn(const SignInRequest& request, const Account& account) {
    if (const Handle owner = userToken()) {
        const auto user = accountOf(owner.get());
        if (!sessionLocked(session()) || !user || user->name != account.name) return LogonStep::None;
    }
    stopLogon();
    LogonData data;
    const auto slash = account.name.find('\\');
    data.domain = slash == account.name.npos ? wideToUtf8(localDomain()) : account.name.substr(0, slash);
    data.user = slash == account.name.npos ? account.name : account.name.substr(slash + 1);
    data.password = request.password;
    const std::scoped_lock lock(logonMutex_);
    logonStop_.reset(CreateEventA(nullptr, TRUE, FALSE, nullptr));
    logon_ = std::thread([this, data = std::move(data), stop = logonStop_.get()] {
        try {
            // The logon screen possibly shows only a picture, and waits for these keys.
            pressSecureAttention();
            offerLogon(data, stop, 20000);
        } catch (const std::exception&) {
            // The user can still type the password.
        }
    });
    return LogonStep::CloseMessage;
}

void WindowsSeat::pressSecureAttention() {
    // Windows ignores the call and gives no error if the policy does not permit it.
    needFunction<void WINAPI(BOOL)>("sas.dll", "SendSAS")(FALSE);
}

StartedHelper WindowsSeat::startHelper() {
    Handle token = needsSystem_ ? nullptr : userToken();
    const bool system = !token;
    const auto owner = system ? std::nullopt : accountOf(token.get());
    if (system) {
        token = copyOwnToken();
        DWORD number = session();
        if (!SetTokenInformation(token.get(), TokenSessionId, &number, sizeof number)) {
            throw windowsError("SetTokenInformation");
        }
    } else {
        // Without this right, the user cannot control the windows of administrator programs.
        // Windows XP does not have the right, and does not need it.
        DWORD access = 1;
        SetTokenInformation(token.get(), TokenUIAccess, &access, sizeof access);
    }

    Pipe pipe = makePipe();
    char program[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, program, MAX_PATH - 1) == 0) throw windowsError("GetModuleFileName");
    std::string command = "\"" + std::string(program) + "\" --helper=" +
                           std::to_string(reinterpret_cast<std::uintptr_t>(pipe.helper.get())) +
                           (system ? " --system" : "");
    std::string desktopName = system ? "winsta0\\winlogon" : "winsta0\\default";
    STARTUPINFOEXA startup{};
    startup.StartupInfo.cb = sizeof(STARTUPINFOA);
    startup.StartupInfo.lpDesktop = desktopName.data();
    const InheritOne inherit(startup, pipe.helper.get());
    const DWORD flags = CREATE_NO_WINDOW | (startup.lpAttributeList ? EXTENDED_STARTUPINFO_PRESENT : 0);
    PROCESS_INFORMATION process{};
    const auto create = needFunction<decltype(CreateProcessAsUserA)>("advapi32.dll", "CreateProcessAsUserA");
    if (!create(token.get(), nullptr, command.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr,
                &startup.StartupInfo, &process)) {
        throw windowsError("CreateProcessAsUser");
    }
    CloseHandle(process.hThread);
    return {std::make_unique<Process>(*this, Handle(process.hProcess)),
            std::make_unique<PipeStream>(std::move(pipe.service)), owner ? owner->name : std::string()};
}

int runWindowsHelper(const std::string& pipe, bool system) {
    const auto platform = makePlatform();
    HelperHost host(*platform, std::make_unique<PipeStream>(
                                   Handle(reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::stoull(pipe))))));
    std::atomic<bool> ended{false};
    std::atomic<DWORD> code{0};
    std::thread watcher([&] {
        while (!ended) {
            const std::string name = inputDesktopName();
            // The names are not translations. All versions of Windows use them.
            if (system ? name == "Default" : name.empty()) {
                code = system ? kNeedsUser : kNeedsSystem;
                host.stop();
                return;
            }
            Sleep(100);
        }
    });
    host.run();
    ended = true;
    watcher.join();
    return static_cast<int>(code.load());
}

}  // namespace solidvnc::server
