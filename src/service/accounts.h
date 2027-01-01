// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "access_list.h"
#include "solidvnc/base/sign_in.h"

namespace solidvnc::server {

/** What a client sent to sign in. */
struct SignInRequest {
    std::string user;      ///< UTF-8 text.
    std::string password;  ///< UTF-8 text.
    std::string address;   ///< The address of the client, for the log of the system.

    /**
     * Asks the person at the client, for example for a code. It can be empty.
     * It gives nothing if the program of the client cannot show questions.
     */
    std::function<std::optional<std::vector<std::string>>(const SignInQuestions& questions)> ask = {};
};

/**
 * Examine a user name and a password with the accounts of the computer.
 *
 * An empty password never works, because an account without a password would
 * then be open to the network. The guest account of Windows also never works.
 * The function can take some seconds.
 * @param request  The data from the client.
 * @return The user with the groups, or nothing if the sign-in is not correct.
 * @throws NotAvailable  The system has no accounts with passwords (Windows 95, 98 and ME).
 */
std::optional<Account> signIn(const SignInRequest& request);

/** Get the user that operates this program. */
Account currentAccount();

/**
 * Get the account for a correct ticket of Kerberos.
 * @param name   The name in the ticket.
 * @param token  The access token on Windows, or null on other systems.
 * @return The user, or nothing for the guest account of Windows.
 */
std::optional<Account> ticketAccount(const std::string& name, void* token);

}  // namespace solidvnc::server
