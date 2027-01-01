// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace solidvnc::server {

/** What a connected user can do. Join the values with the | operator. */
enum class Permission : std::uint32_t {
    None = 0,
    View = 1U << 0,
    Keyboard = 1U << 1,
    Mouse = 1U << 2,
    Clipboard = 1U << 3,
    SkipApproval = 1U << 4,  ///< The local user does not have to accept the connection.
    Chat = 1U << 5,
    SendFiles = 1U << 6,     ///< The user can send files to this computer.
    GetFiles = 1U << 7,      ///< This computer can offer files to the user.
    Sound = 1U << 8,         ///< The user hears the sound of this computer.
    Record = 1U << 9,        ///< The user can record the session.
    Print = 1U << 10,        ///< This computer can use the printer of the user.

    ViewOnly = View,
    Normal = View | Keyboard | Mouse | Clipboard | Chat | SendFiles | GetFiles | Sound | Print,
    Administrator = Normal | Record | SkipApproval,
};

/**
 * Join two sets.
 * @param a  The first set.
 * @param b  The second set.
 */
constexpr Permission operator|(Permission a, Permission b) {
    return static_cast<Permission>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}

/**
 * Tell if a set contains a permission.
 * @param set   The set.
 * @param item  The permission.
 */
constexpr bool permits(Permission set, Permission item) {
    return (static_cast<std::uint32_t>(set) & static_cast<std::uint32_t>(item)) ==
           static_cast<std::uint32_t>(item);
}

/** One entry of the setting "permissions". */
struct AccessEntry {
    std::string name;  ///< A user name, "@" and a group name, or "*" for all users.
    Permission permission = Permission::None;

    bool operator==(const AccessEntry&) const = default;
};

/**
 * Read the entries of the setting "permissions".
 *
 * An entry has a name. Then comes ":" and a preset (none, view, normal or
 * admin) or a list of permissions, for example "alice:view+clipboard".
 * @param text  The entries, with a comma between them.
 * @throws SettingError  An entry is not correct.
 */
std::vector<AccessEntry> parseAccess(std::string_view text);

/**
 * Make the text for the setting "permissions".
 * @param entries  The entries.
 */
std::string formatAccess(const std::vector<AccessEntry>& entries);

/** A user that signed in. */
struct Account {
    std::string name;
    std::vector<std::string> groups;
    bool administrator = false;  ///< The user can change the full computer.

    /**
     * The account is not one of this computer. Possibly all persons in the
     * world can have such an account, thus it needs its own entry in the settings.
     */
    bool outside = false;

    std::string label{};  ///< A name for persons to read, or an empty text. Never use it for a decision.

    /** Get the name to show to persons. */
    const std::string& shownName() const { return label.empty() ? name : label; }
};

/** The permissions of the users. */
class AccessList {
public:
    /**
     * Read the entries.
     * @param text  The text for parseAccess().
     * @throws SettingError  An entry is not correct.
     */
    explicit AccessList(std::string_view text) : entries_(parseAccess(text)) {}

    /** Tell if there are no entries. The server then uses the default of its mode. */
    bool empty() const { return entries_.empty(); }

    /**
     * Find the permissions of a user. An entry for the user is the most
     * important, then all entries for the groups together, then "*". The entry
     * "*" is only for the accounts of the computer.
     * @param account  The user.
     * @return The permissions. None refuses the connection.
     */
    Permission find(const Account& account) const;

private:
    std::vector<AccessEntry> entries_;
};

}  // namespace solidvnc::server
