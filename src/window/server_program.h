// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Starts the server program, which is in the directory of the window.
#pragma once

#include <string>
#include <vector>

namespace solidvnc::server {

/** The result of a command that an administrator must permit. */
enum class CommandResult {
    Done,
    Declined,      ///< The person did not permit it.
    NotAvailable,  ///< The system cannot ask for the permission.
    Failed,        ///< The command started, but it did not do its work.
};

/**
 * Start the server program with the rights of an administrator, and wait for its end. The system asks the
 * person for the permission.
 * @param arguments  The arguments.
 */
CommandResult runAsAdministrator(const std::vector<std::string>& arguments);

/**
 * Start the server in user mode. It stays in operation after the end of this program.
 * @throws std::runtime_error  The program did not start.
 */
void startUserServer();

}  // namespace solidvnc::server
