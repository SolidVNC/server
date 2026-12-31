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

    ViewOnly = View,
    Normal = View | Keyboard | Mouse | Clipboard,
    Administrator = Normal | SkipApproval,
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

/** A user that signed in with an account of the computer. */
struct Account {
    std::string name;
    std::vector<std::string> groups;
    bool administrator = false;  ///< The user can change the full computer.
};

/**
 * The permissions of the users.
 *
 * An entry is a user name, "@" and a group name, or "*" for all users. Then
 * comes ":" and a preset (none, view, normal or admin) or a list of
 * permissions, for example "alice:view+clipboard".
 */
class AccessList {
public:
    /**
     * Read the entries.
     * @param text  The entries, with a comma between them.
     * @throws SettingError  An entry is not correct.
     */
    explicit AccessList(std::string_view text);

    /** Tell if there are no entries. The server then uses the default of its mode. */
    bool empty() const { return entries_.empty(); }

    /**
     * Find the permissions of a user. An entry for the user is the most
     * important, then all entries for the groups together, then "*".
     * @param account  The user.
     * @return The permissions. None refuses the connection.
     */
    Permission find(const Account& account) const;

private:
    enum class Kind { User, Group, Everyone };
    struct Entry {
        Kind kind;
        std::string name;
        Permission permission;
    };
    std::vector<Entry> entries_;
};

}  // namespace solidvnc::server
