// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts that the services of Linux and macOS have in common.
#pragma once

#include <atomic>
#include <string>
#include <vector>

namespace solidvnc::server {

/**
 * Make sure that the user is root.
 * @throws NotPermitted  The user is not root.
 */
void needRoot();

/**
 * Make a directory that only root can open, if it does not exist.
 * @param path  The directory.
 * @throws std::runtime_error  A different user owns the directory, thus its files are not safe.
 */
void makeRootDirectory(const std::string& path);

/**
 * Make a directory for local sockets, if it does not exist. All users can open it, but only root can change it.
 * @param path  The directory.
 * @throws std::runtime_error  A different user owns the directory.
 */
void makePublicDirectory(const std::string& path);

/**
 * Make a directory of root with files that only root can read. Other users can go
 * through it, for example to the directory with the policies.
 * @param path  The directory.
 * @throws std::runtime_error  The directory belongs to a different user.
 */
void makePassableDirectory(const std::string& path);

/**
 * Start a program, and wait for its end.
 * @param command  The name of the program, and its arguments.
 * @return False if the program did not give the exit code 0.
 */
bool runCommand(std::vector<std::string> command);

/**
 * Put the path of this program into a file of the packaging directory.
 * @param text     The file. It has the mark "@PROGRAM@".
 * @param program  The path.
 */
std::string withProgram(std::string text, const std::string& program);

/** Get a value that becomes true if the system asks the program to stop. */
const std::atomic<bool>& stopOnSignal();

}  // namespace solidvnc::server
