// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <windows.h>

#include <shellapi.h>

#include <stdexcept>

#include "platform/windows.h"
#include "window/server_program.h"

namespace solidvnc::server {
namespace {

/** Get the path of the server program, in the code page of the system. */
std::string serverPath() {
    char path[MAX_PATH] = {};
    if (GetModuleFileNameA(nullptr, path, MAX_PATH - 1) == 0) throw windowsError("GetModuleFileName");
    const std::string program = path;
    return program.substr(0, program.rfind('\\') + 1) + "solidvnc-server.exe";
}

/**
 * Put an argument between quotation marks, as the C library reads it again.
 * @param text  The argument.
 */
std::string quoted(const std::string& text) {
    std::string result = "\"";
    std::size_t backslashes = 0;
    for (const char character : text) {
        // Double the backslashes before a quotation mark.
        if (character == '"') result.append(backslashes + 1, '\\');
        backslashes = character == '\\' ? backslashes + 1 : 0;
        result += character;
    }
    result.append(backslashes, '\\');
    return result + "\"";
}

}  // namespace

CommandResult runAsAdministrator(const std::vector<std::string>& arguments) {
    // Windows 95 has no administrators, and no services that the server can use.
    if (GetVersion() >= 0x80000000U) return CommandResult::NotAvailable;
    const std::string program = serverPath();
    std::string text;
    for (const std::string& argument : arguments) text += quoted(argument) + " ";
    SHELLEXECUTEINFOA info{};
    info.cbSize = sizeof info;
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    info.lpVerb = "runas";
    info.lpFile = program.c_str();
    info.lpParameters = text.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExA(&info)) {
        return GetLastError() == ERROR_CANCELLED ? CommandResult::Declined : CommandResult::NotAvailable;
    }
    if (!info.hProcess) return CommandResult::Failed;
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return code == 0 ? CommandResult::Done : CommandResult::Failed;
}

void startUserServer() {
    const std::string program = serverPath();
    std::string command = quoted(program);
    STARTUPINFOA startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &startup, &process)) {
        throw windowsError("CreateProcess");
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

}  // namespace solidvnc::server
