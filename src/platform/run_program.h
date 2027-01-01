// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <vector>

namespace solidvnc::server {

/**
 * Start a program without a shell, and wait for its end.
 * @param command  The name of the program, and its arguments.
 * @param timeout  The maximum time. Then the function stops the program.
 * @param silent   True for a program that must not write to the terminal, and must not ask there for a password.
 * @param cancel   Stops the program when it becomes true, or null.
 * @return The exit code, or nothing if the program does not exist or did not end.
 */
std::optional<int> runProgram(std::vector<std::string> command, std::chrono::milliseconds timeout, bool silent = false,
                              const std::atomic<bool>* cancel = nullptr);

}  // namespace solidvnc::server
