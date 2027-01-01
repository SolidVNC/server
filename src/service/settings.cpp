// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "settings.h"

#include <charconv>
#include <type_traits>
#include <utility>

#include "access_list.h"
#include "address_rules.h"
#include "radius.h"
#include "solidvnc/p2p/gateway.h"
#include "text.h"

namespace solidvnc::server {
namespace {

/** The text of one value of an enumeration. */
template <class Enum>
struct ValueName {
    Enum value;
    std::string_view name;
};

/** Get the texts of the values. The parameter only selects the enumeration. */
const std::vector<ValueName<Approval>>& names(Approval) {
    static const std::vector<ValueName<Approval>> table{{Approval::Never, "never"},
                                                        {Approval::Always, "always"},
                                                        {Approval::WhenLoggedOn, "when-logged-on"}};
    return table;
}

/** Get the texts of the values. The parameter only selects the enumeration. */
const std::vector<ValueName<LastUserAction>>& names(LastUserAction) {
    static const std::vector<ValueName<LastUserAction>> table{{LastUserAction::Nothing, "nothing"},
                                                              {LastUserAction::Lock, "lock"},
                                                              {LastUserAction::LogOff, "log-off"}};
    return table;
}

/** Get the texts of the values. The parameter only selects the enumeration. */
const std::vector<ValueName<Encryption>>& names(Encryption) {
    static const std::vector<ValueName<Encryption>> table{{Encryption::Require256, "require-256"},
                                                          {Encryption::Require, "require"},
                                                          {Encryption::Optional, "optional"}};
    return table;
}

/**
 * Make the error for a value that is not correct.
 * @param info      The setting.
 * @param expected  The values that are correct.
 */
SettingError wrongValue(const SettingInfo& info, const std::string& expected) {
    return SettingError(std::string("The setting \"") + info.name + "\" must be " + expected + ".");
}

/**
 * Read the address of a different computer.
 * @param setting  The name of the setting, for the error.
 * @param text     The value.
 * @param port     The standard port.
 * @throws SettingError  The text is not correct.
 */
Endpoint parseAddress(const std::string& setting, const std::string& text, std::uint16_t port) {
    try {
        Endpoint address = parseEndpoint(text, port);
        if (!address.host.empty()) return address;
    } catch (const std::invalid_argument&) {
        // The message below is better for a setting.
    }
    throw SettingError("The setting \"" + setting + "\" must be an address, for example " + setting.substr(0, setting.find('-')) +
                       ".example.com.");
}

}  // namespace

const std::vector<SettingInfo>& settingTable() {
    using S = ServerSettings;
    static const std::vector<SettingInfo> table{
        {"port", &S::port, "The TCP port for connections.", 1, 65535},
        {"encryption", &S::encryption, "The smallest protection: require-256, require or optional."},
        {"addresses", &S::addresses,
         "The computers that can connect, for example \"+192.168.0.0/16, -*\". Empty permits all."},
        {"permissions", &S::permissions,
         "The users that can connect, for example \"alice:admin, @helpers:view\"."},
        {"blank-screen", &S::blankScreen, "Make the screen black while a user is connected."},
        {"block-local-input", &S::blockLocalInput,
         "Stop the local keyboard and mouse while a user is connected."},
        {"notify", &S::notify, "Show a message when a user connects or disconnects."},
        {"approval", &S::approval, "Ask the local user: never, always or when-logged-on."},
        {"approval-seconds", &S::approvalSeconds, "The time to answer. Then the server refuses.", 5, 600},
        {"idle-minutes", &S::idleMinutes, "Disconnect idle users after this time. 0 is off.", 0, 10080},
        {"remove-background", &S::removeBackground, "Remove the desktop picture while a user is connected."},
        {"disable-effects", &S::disableEffects, "Stop the visual effects while a user is connected."},
        {"last-user", &S::lastUser, "After the last user: nothing, lock or log-off."},
        {"directx", &S::directX, "Use DirectX to read the screen, where Windows supports it."},
        {"video", &S::video, "Send the video on the screen as H.264, if this computer and the client have the functions."},
        {"pass-sign-in", &S::passSignIn, "In service mode, unlock the computer with the sign-in of the user."},
        {"router-port", &S::routerPort, "Ask the router to open a port, for connections from the internet."},
        {"record", &S::record, "Record each session to a file. The connected users see that."},
        {"record-directory", &S::recordDirectory, "The directory for the recordings. Empty uses \"recordings\" beside this file."},
        {"own-desktop", &S::ownDesktop, "In service mode on Linux, give each user an own desktop. Off shares the monitor."},
        {"desktop-size", &S::desktopSize, "The size of a new own desktop, for example 1280x800."},
        {"desktop-command", &S::desktopCommand, "The command that starts the programs of an own desktop. Empty uses the standard desktop."},
        {"password", &S::password, "Permit a user name with a password. Off permits only single sign-on."},
        {"kerberos", &S::kerberos, "Permit single sign-on with an account of a Windows domain or a Kerberos realm."},
        {"openid-issuer", &S::openIdIssuer, "The https address of the account service for OpenID Connect. Empty is off."},
        {"openid-client", &S::openIdClient, "The client ID of SolidVNC at the account service."},
        {"openid-secret", &S::openIdSecret, "The client secret, if the account service gives one. All clients can read it."},
        {"radius-server", &S::radiusServer, "The address of a RADIUS server that examines each user after the password. Empty is off."},
        {"radius-secret", &S::radiusSecret, "The common secret of this computer and the RADIUS server.", 0, 0, true},
        {"radius-seconds", &S::radiusSeconds, "The time for the answer of the RADIUS server. Then the server refuses.", 5, 300},
        {"radius-ask", &S::radiusAsk, "Ask the user for a code, and send it to the RADIUS server. Off sends the password."},
        {"gateway", &S::gateway, "The address of a SolidVNC gateway. Clients can then connect with a code. Empty is off."},
        {"gateway-key", &S::gatewayKey, "The access key of the gateway, if it needs one.", 0, 0, true},
        {"gateway-signature", &S::gatewaySignature, "The signature of the gateway that you accepted."},
    };
    return table;
}

const SettingInfo& findSetting(std::string_view name) {
    for (const SettingInfo& info : settingTable()) {
        if (info.name == name) return info;
    }
    throw SettingError("There is no setting with the name \"" + std::string(name) + "\".");
}

std::vector<std::string> choicesOf(const SettingInfo& info) {
    return std::visit(
        [](auto member) {
            std::vector<std::string> choices;
            using Value = std::remove_cvref_t<decltype(std::declval<ServerSettings>().*member)>;
            if constexpr (std::is_enum_v<Value>) {
                for (const auto& entry : names(Value{})) choices.emplace_back(entry.name);
            }
            return choices;
        },
        info.member);
}

void setSetting(ServerSettings& settings, std::string_view name, std::string_view value) {
    const SettingInfo& info = findSetting(name);
    ServerSettings changed = settings;
    std::visit(
        [&](auto member) {
            auto& target = changed.*member;
            using Value = std::remove_reference_t<decltype(target)>;
            if constexpr (std::is_same_v<Value, std::string>) {
                // A new line would let a value add more settings to the file.
                if (value.find_first_of("\r\n") != value.npos) throw wrongValue(info, "one line of text");
                // The file has no spaces at the start and the end. Thus the value must be the same before and after a restart.
                target = trim(value);
            } else if constexpr (std::is_same_v<Value, bool>) {
                if (value != "on" && value != "off") throw wrongValue(info, "on or off");
                target = value == "on";
            } else if constexpr (std::is_same_v<Value, int>) {
                int number = 0;
                const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
                if (error != std::errc{} || end != value.data() + value.size() ||
                    number < info.minimum || number > info.maximum) {
                    throw wrongValue(info, "a number from " + std::to_string(info.minimum) + " to " +
                                               std::to_string(info.maximum));
                }
                target = number;
            } else {
                std::string expected;
                for (const auto& entry : names(Value{})) {
                    if (entry.name == value) {
                        target = entry.value;
                        return;
                    }
                    expected += (expected.empty() ? "" : ", ") + std::string(entry.name);
                }
                throw wrongValue(info, "one of these: " + expected);
            }
        },
        info.member);
    // The rules have their own grammar. Find an error now, and not at the first connection.
    static_cast<void>(AddressRules(changed.addresses));
    static_cast<void>(AccessList(changed.permissions));
    if (!changed.openIdIssuer.empty() && !changed.openIdIssuer.starts_with("https://")) {
        throw SettingError("The setting \"openid-issuer\" must start with https://.");
    }
    static_cast<void>(parseDesktopSize(changed.desktopSize));
    if (!changed.radiusServer.empty()) static_cast<void>(parseRadiusServer(changed.radiusServer));
    if (!changed.gateway.empty()) static_cast<void>(parseGateway(changed.gateway));
    settings = std::move(changed);
}

std::string getSetting(const ServerSettings& settings, const SettingInfo& info) {
    return std::visit(
        [&](auto member) -> std::string {
            const auto& value = settings.*member;
            using Value = std::remove_cvref_t<decltype(value)>;
            if constexpr (std::is_same_v<Value, std::string>) {
                return value;
            } else if constexpr (std::is_same_v<Value, bool>) {
                return value ? "on" : "off";
            } else if constexpr (std::is_same_v<Value, int>) {
                return std::to_string(value);
            } else {
                for (const auto& entry : names(value)) {
                    if (entry.value == value) return std::string(entry.name);
                }
                return {};
            }
        },
        info.member);
}

std::string getSetting(const ServerSettings& settings, std::string_view name) {
    return getSetting(settings, findSetting(name));
}

Endpoint parseGateway(const std::string& text) {
    return parseAddress("gateway", text, p2p::kGatewayPort);
}

Endpoint parseRadiusServer(const std::string& text) { return parseAddress("radius-server", text, radius::kPort); }

DesktopSize parseDesktopSize(std::string_view text) {
    constexpr int kMinimum = 320;
    constexpr int kMaximum = 8192;
    DesktopSize size{0, 0};
    const char* const end = text.data() + text.size();
    const auto width = std::from_chars(text.data(), end, size.width);
    if (width.ec == std::errc{} && width.ptr != end && *width.ptr == 'x') {
        const auto height = std::from_chars(width.ptr + 1, end, size.height);
        const auto good = [](int length) { return length >= kMinimum && length <= kMaximum; };
        if (height.ec == std::errc{} && height.ptr == end && good(size.width) && good(size.height)) return size;
    }
    throw SettingError("The setting \"desktop-size\" must be a width and a height from " + std::to_string(kMinimum) + " to " +
                       std::to_string(kMaximum) + ", for example 1280x800.");
}

ServerSettings parseSettings(std::string_view text) {
    ServerSettings settings;
    int number = 0;
    for (const std::string_view line : split(text, "\n")) {
        ++number;
        const std::string_view content = trim(line);
        if (content.empty() || content.front() == '#') continue;
        try {
            const std::size_t sign = content.find('=');
            if (sign == content.npos) throw SettingError("The character \"=\" is missing.");
            setSetting(settings, trim(content.substr(0, sign)), trim(content.substr(sign + 1)));
        } catch (const SettingError& error) {
            throw SettingError("Line " + std::to_string(number) + ": " + error.what());
        }
    }
    return settings;
}

std::string formatSettings(const ServerSettings& settings) {
    std::string text;
    for (const SettingInfo& info : settingTable()) {
        text += std::string("# ") + info.help + "\n" + info.name + " = " + getSetting(settings, info) + "\n\n";
    }
    return text;
}

}  // namespace solidvnc::server
