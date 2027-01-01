// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <windows.h>

#include <memory>
#include <string>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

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

/** Make the capture method that uses DirectX. It needs Windows 8 or later. */
std::unique_ptr<ScreenCapture> makeDxgiCapture();

/** Start to record the sound of the computer. It needs Windows Vista or later. */
std::unique_ptr<SoundCapture> makeWindowsSound();

}  // namespace solidvnc::server
