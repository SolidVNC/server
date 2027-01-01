// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Starts this program again, for a user of the computer or for the service.
#pragma once

#include <sys/types.h>

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "seat.h"

namespace solidvnc::server {

/** The number of the file that the new program uses for its connection to the service. */
inline constexpr int kServiceSocket = 3;

/** The time for a helper to end its changes. */
inline constexpr std::chrono::milliseconds kHelperPatience = std::chrono::seconds(3);

using Environment = std::map<std::string, std::string>;

/** An account of the computer. */
struct LinuxUser {
    uid_t id = 0;
    gid_t group = 0;
    std::string name;
    std::string home;
    std::string shell;
    std::vector<gid_t> groups;

    /** Get the variables that each program of the user needs. */
    Environment environment() const;
};

/**
 * Find an account.
 * @param id  The number of the user.
 * @throws NotAvailable  There is no such user.
 */
LinuxUser findLinuxUser(uid_t id);

/**
 * Find an account.
 * @param name  The name of the user.
 * @throws NotAvailable  There is no such user.
 */
LinuxUser findLinuxUser(const std::string& name);

/**
 * Make a list of pointers for execve().
 * @param texts  The texts. They must exist longer than the list.
 */
std::vector<char*> pointers(std::vector<std::string>& texts);

/**
 * Make the texts for execve().
 * @param variables  The variables.
 */
std::vector<std::string> environmentTexts(const Environment& variables);

/** A program that the service started, and the connection to it. */
struct LinuxProgram {
    std::unique_ptr<HelperProcess> process;
    std::unique_ptr<Stream> stream;
};

/**
 * Start this program again.
 * @param option     The option for its work, for example "--helper". It gets the number of the connection.
 * @param user       The account for the program, or null for the account of the service.
 * @param variables  All variables of the program.
 * @param patience   The time for the program to end after the end of the connection. Then the service stops it.
 * @throws std::runtime_error  The system did not start it.
 */
LinuxProgram startLinuxProgram(const std::string& option, const LinuxUser* user, const Environment& variables,
                               std::chrono::milliseconds patience);

}  // namespace solidvnc::server
