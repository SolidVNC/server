// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <windows.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** Closes a Windows handle. */
struct HandleCloser {
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, HandleCloser>;

/**
 * Get a function that old versions of Windows do not have.
 * @param library  The name of the DLL.
 * @param name     The name of the function.
 * @return The function, or null.
 */
template <typename Function>
Function* findFunction(const char* library, const char* name) {
    const HMODULE module = LoadLibraryA(library);
    return module ? reinterpret_cast<Function*>(reinterpret_cast<void*>(GetProcAddress(module, name))) : nullptr;
}

/**
 * Make an exception from the last Windows error.
 * @param action  The function that did not work.
 */
std::runtime_error windowsError(const std::string& action);

/**
 * Change a text of the system to Unicode. The functions of Windows 95 use the code page of the system.
 * @param text  The text in this code page.
 */
std::wstring systemToWide(const std::string& text);

/**
 * Change a Unicode text to the code page of the system.
 * @param text  The text.
 */
std::string wideToSystem(const std::wstring& text);

/**
 * Tell if this Windows is a version or later.
 * @param major  The major version.
 * @param build  The minimum build number, for Windows 10 and 11.
 */
bool isWindows(DWORD major, DWORD build = 0);

/** The result of a program. */
struct ProgramResult {
    std::optional<DWORD> code;  ///< The exit code, or nothing if the program did not end.
    std::string output;         ///< The start of its text.
};

/**
 * Start a program of Windows without a window, and wait for its end.
 * @param path       The path in the system directory, for example "netsh.exe".
 * @param arguments  The arguments, as one text.
 * @param timeout    The maximum time. Then the function stops the program.
 * @param cancel     Stops the program when it becomes true, or null.
 * @throws std::runtime_error  The program cannot start.
 */
ProgramResult runSystemProgram(const std::string& path, const std::string& arguments, std::chrono::milliseconds timeout,
                               const std::atomic<bool>* cancel = nullptr);

/** Make the capture method that uses DirectX. It needs Windows 8 or later. */
std::unique_ptr<ScreenCapture> makeDxgiCapture();

/** Start to record the sound of the computer. It needs Windows Vista or later. */
std::unique_ptr<SoundCapture> makeWindowsSound();

}  // namespace solidvnc::server
