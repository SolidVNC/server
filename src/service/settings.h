// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "solidvnc/base/endpoint.h"

namespace solidvnc::server {

/** When the person at the computer must accept a connection. */
enum class Approval { Never, Always, WhenLoggedOn };

/** What to do when the last user disconnects. */
enum class LastUserAction { Nothing, Lock, LogOff };

/** The smallest protection that the server accepts. */
enum class Encryption {
    Require256,  ///< Only 256-bit keys.
    Require,     ///< Each encrypted connection.
    Optional,    ///< Also connections without encryption.
};

/** The settings of the server. The table in settings.cpp gives each one a name. */
struct ServerSettings {
    int port = 5900;
    Encryption encryption = Encryption::Require;
    std::string addresses;    ///< The rules for AddressRules.
    std::string permissions;  ///< The entries for AccessList.
    bool blankScreen = false;
    bool blockLocalInput = false;
    bool notify = true;
    Approval approval = Approval::Never;
    int approvalSeconds = 30;
    int idleMinutes = 0;  ///< 0 does not disconnect idle users.
    bool removeBackground = false;
    bool disableEffects = false;
    LastUserAction lastUser = LastUserAction::Nothing;
    bool directX = true;
    bool video = true;  ///< Send the video on the screen as H.264.
    bool passSignIn = true;
    bool routerPort = false;
    bool record = false;
    bool password = true;       ///< Permit a user name with a password.
    bool kerberos = false;      ///< Permit the tickets of a domain or a realm.
    std::string openIdIssuer;   ///< The address of the account service.
    std::string openIdClient;   ///< The number of SolidVNC at the account service.
    std::string openIdSecret;   ///< Some services need it. All clients get it.
    std::string radiusServer;    ///< The address of the RADIUS server, or empty.
    std::string radiusSecret;
    int radiusSeconds = 60;      ///< The person needs this time, for example to answer on a telephone.
    bool radiusAsk = false;      ///< Ask for a code, and do not send the password.
    std::string gateway;           ///< The address of the gateway, or empty.
    std::string gatewayKey;
    std::string gatewaySignature;  ///< The fingerprint of the gateway that the administrator accepted.
    bool ownDesktop = false;    ///< Each user gets a desktop that no monitor shows.
    std::string desktopSize = "1280x800";
    std::string desktopCommand;  ///< If it is empty, the distribution selects the programs.
    std::string recordDirectory;  ///< If it is empty, the recordings are beside the settings.

    bool operator==(const ServerSettings&) const = default;
};

/** A wrong setting. The message is for a person. */
class SettingError : public std::invalid_argument {
    using std::invalid_argument::invalid_argument;
};

/**
 * One setting.
 *
 * The settings file, the command line and the window all use this
 * description. Thus a new setting needs only one new table row.
 */
struct SettingInfo {
    using Member = std::variant<bool ServerSettings::*, int ServerSettings::*,
                                std::string ServerSettings::*, Approval ServerSettings::*,
                                LastUserAction ServerSettings::*, Encryption ServerSettings::*>;

    const char* name;
    Member member;
    const char* help;
    int minimum = 0;  ///< The limits of a number.
    int maximum = 0;
    bool secret = false;  ///< Only an administrator can see the value.
};

/** Get all of the settings. */
const std::vector<SettingInfo>& settingTable();

/**
 * Find a setting.
 * @param name  The name.
 * @throws SettingError  There is no such setting.
 */
const SettingInfo& findSetting(std::string_view name);

/**
 * Get the texts that a setting can have.
 * @param info  The setting.
 * @return The texts, or nothing for a switch, a number and a text that a person writes.
 */
std::vector<std::string> choicesOf(const SettingInfo& info);

/**
 * Change one setting.
 * @param settings  The settings to change.
 * @param name      The name of the setting.
 * @param value     The new value as text.
 * @throws SettingError  There is no such setting, or the value is not correct.
 */
void setSetting(ServerSettings& settings, std::string_view name, std::string_view value);

/**
 * Get the value of one setting as text.
 * @param settings  The settings.
 * @param info      The setting.
 */
std::string getSetting(const ServerSettings& settings, const SettingInfo& info);

/**
 * Get the value of one setting as text.
 * @param settings  The settings.
 * @param name      The name of the setting.
 * @throws SettingError  There is no such setting.
 */
std::string getSetting(const ServerSettings& settings, std::string_view name);

/**
 * Read the address of the gateway.
 * @param text  The address, for example "gateway.example.com" or "gateway.example.com::5990".
 * @throws SettingError  The text is not correct.
 */
Endpoint parseGateway(const std::string& text);

/**
 * Read the address of the RADIUS server.
 * @param text  The address, for example "radius.example.com" or "radius.example.com::1645".
 * @throws SettingError  The text is not correct.
 */
Endpoint parseRadiusServer(const std::string& text);

/** The width and the height of an own desktop. */
struct DesktopSize {
    int width;
    int height;
};

/**
 * Read the setting "desktop-size".
 * @param text  The text, for example "1280x800".
 * @throws SettingError  The size is not correct.
 */
DesktopSize parseDesktopSize(std::string_view text);

/**
 * Read the contents of a settings file. An incorrect line stops the function,
 * because a server must not start with only a part of its access rules.
 * @param text  The contents.
 * @throws SettingError  A line is not correct. The message has its number.
 */
ServerSettings parseSettings(std::string_view text);

/**
 * Make the contents of a settings file, with a comment for each setting.
 * @param settings  The settings.
 */
std::string formatSettings(const ServerSettings& settings);

}  // namespace solidvnc::server
