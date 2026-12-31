// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Gives a correct sign-in to the logon screen of Windows. The service sends it
// to the credential provider in src/logon.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include <windows.h>

namespace solidvnc::server {

/** A sign-in for the logon screen. The destructor removes the password from the memory. */
struct LogonData {
    std::string domain;
    std::string user;
    std::string password;

    LogonData() = default;
    LogonData(LogonData&&) = default;
    LogonData& operator=(LogonData&&) = default;
    ~LogonData();
};

/** The number of the credential provider, for the registry. */
inline constexpr char kLogonProviderId[] = "{6F0B2C0E-5D0B-4E0C-9C0A-7B1C5E8D2A41}";

/**
 * Offer a sign-in to the logon screen. Only the account SYSTEM can get it.
 * @param data  The sign-in.
 * @param stop  An event. The function stops when a different thread sets it.
 * @param milliseconds  The maximum time to wait for the logon screen.
 * @return True if the logon screen got the sign-in.
 * @throws std::runtime_error  Windows did not make the pipe.
 */
bool offerLogon(const LogonData& data, HANDLE stop, DWORD milliseconds);

/**
 * Get the sign-in that the service offers now. The credential provider uses this function.
 * @return The sign-in, or nothing.
 */
std::optional<LogonData> takeLogon();

}  // namespace solidvnc::server
