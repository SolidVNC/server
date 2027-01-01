// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "windows.h"

namespace solidvnc::server {

ProgramResult runSystemProgram(const std::string& path, const std::string& arguments, std::chrono::milliseconds timeout,
                               const std::atomic<bool>* cancel) {
    constexpr DWORD kPipeSize = 65536;
    SECURITY_ATTRIBUTES inherited{sizeof inherited, nullptr, TRUE};
    HANDLE ends[2] = {};
    if (!CreatePipe(&ends[0], &ends[1], &inherited, kPipeSize)) throw windowsError("CreatePipe");
    const Handle output(ends[0]);
    Handle input(ends[1]);

    char system[MAX_PATH] = {};
    GetSystemDirectoryA(system, MAX_PATH);
    const std::string program = std::string(system) + "\\" + path;
    std::string command = "\"" + program + "\" " + arguments;
    STARTUPINFOA startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = startup.hStdError = input.get();
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(program.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
        throw windowsError(path);
    }
    CloseHandle(process.hThread);
    const Handle owner(process.hProcess);
    input.reset();

    ProgramResult result;
    constexpr DWORD kStep = 50;
    const auto limit = static_cast<DWORD>(timeout.count());
    DWORD wait = WAIT_TIMEOUT;
    for (DWORD used = 0; wait == WAIT_TIMEOUT && used < limit && !(cancel && *cancel); used += kStep) {
        wait = WaitForSingleObject(owner.get(), kStep);
    }
    if (wait == WAIT_OBJECT_0) {
        DWORD code = 0;
        if (GetExitCodeProcess(owner.get(), &code)) result.code = code;
    } else {
        TerminateProcess(owner.get(), 1);
    }
    DWORD size = 0;
    if (PeekNamedPipe(output.get(), nullptr, 0, nullptr, &size, nullptr) && size > 0) {
        result.output.resize(size);
        if (!ReadFile(output.get(), result.output.data(), size, &size, nullptr)) size = 0;
        result.output.resize(size);
    }
    return result;
}

}  // namespace solidvnc::server
