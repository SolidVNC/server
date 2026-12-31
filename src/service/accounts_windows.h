// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <windows.h>

#include "accounts.h"

namespace solidvnc::server {

/** Get the name of this computer, as Windows uses it for the local accounts. */
std::wstring localDomain();

/**
 * Get the user of an access token.
 * @param token  The token.
 * @return The user, or nothing for the guest account.
 */
std::optional<Account> accountOf(HANDLE token);

}  // namespace solidvnc::server
