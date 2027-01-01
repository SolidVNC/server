// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Service mode. Each system has its own file for these functions.
#pragma once

#include <string>

namespace solidvnc::server {

/**
 * Operate as the service. The system starts the program with "--service".
 * @return The exit code.
 */
int runService();

/**
 * Operate as the helper on the desktop of a user.
 * @param connection  The connection, as the service wrote it in the command line.
 * @param system      True if the helper has the rights of the system.
 * @return The exit code.
 */
int runHelper(const std::string& connection, bool system);

#ifdef __linux__
/**
 * Operate the own desktop of a user, until the user logs off. The variables of the process tell the user.
 * @param connection  The connection, as the service wrote it in the command line.
 * @return The exit code.
 */
int runDesktop(const std::string& connection);
#endif

/** Install the service, and start it. The caller must be an administrator. */
void installService();

/** Stop the service, and remove it. The settings stay. The caller must be an administrator. */
void removeService();

}  // namespace solidvnc::server
