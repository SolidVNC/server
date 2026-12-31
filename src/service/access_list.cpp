// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "access_list.h"

#include <algorithm>

#include "settings.h"
#include "text.h"

namespace solidvnc::server {
namespace {

/** The texts of the presets and the permissions. */
constexpr struct {
    std::string_view name;
    Permission permission;
} kNames[] = {
    {"none", Permission::None},           {"view", Permission::View},
    {"normal", Permission::Normal},       {"admin", Permission::Administrator},
    {"keyboard", Permission::Keyboard},   {"mouse", Permission::Mouse},
    {"clipboard", Permission::Clipboard}, {"skip-approval", Permission::SkipApproval},
};

/**
 * Compare two account names. Windows does not see a difference between
 * small and capital letters, but Linux and macOS do.
 * @param a  The first name.
 * @param b  The second name.
 */
bool sameName(std::string_view a, std::string_view b) {
#ifdef _WIN32
    return lowerCase(a) == lowerCase(b);
#else
    return a == b;
#endif
}

/**
 * Read one permission.
 * @param text  The name.
 * @throws SettingError  There is no such permission.
 */
Permission parsePermission(std::string_view text) {
    for (const auto& entry : kNames) {
        if (entry.name == text) return entry.permission;
    }
    throw SettingError("There is no permission with the name \"" + std::string(text) + "\".");
}

}  // namespace

AccessList::AccessList(std::string_view text) {
    if (trim(text).empty()) return;
    for (const std::string_view part : split(text, ",")) {
        const std::string_view entry = trim(part);
        const std::size_t colon = entry.rfind(':');
        std::string_view name = trim(entry.substr(0, colon));
        Kind kind = Kind::User;
        if (name == "*") {
            kind = Kind::Everyone;
        } else if (name.starts_with('@')) {
            kind = Kind::Group;
            name.remove_prefix(1);
        }
        if (colon == entry.npos || name.empty()) {
            throw SettingError("The permission entry \"" + std::string(entry) + "\" is not correct.");
        }
        Permission permission = Permission::None;
        for (const std::string_view item : split(entry.substr(colon + 1), "+")) {
            permission = permission | parsePermission(trim(item));
        }
        entries_.push_back({kind, std::string(name), permission});
    }
}

Permission AccessList::find(const Account& account) const {
    std::optional<Permission> user;
    std::optional<Permission> groups;
    std::optional<Permission> everyone;
    const auto add = [](std::optional<Permission>& set, Permission permission) {
        set = set.value_or(Permission::None) | permission;
    };
    for (const Entry& entry : entries_) {
        switch (entry.kind) {
            case Kind::User:
                if (sameName(entry.name, account.name)) add(user, entry.permission);
                break;
            case Kind::Group:
                if (std::any_of(account.groups.begin(), account.groups.end(),
                                [&](const std::string& group) { return sameName(entry.name, group); })) {
                    add(groups, entry.permission);
                }
                break;
            case Kind::Everyone:
                add(everyone, entry.permission);
                break;
        }
    }
    const Permission result = user ? *user : groups ? *groups : everyone.value_or(Permission::None);
    // Without the picture, the other permissions let a user type blindly.
    return permits(result, Permission::View) ? result : Permission::None;
}

}  // namespace solidvnc::server
