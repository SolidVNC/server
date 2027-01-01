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
    {"clipboard", Permission::Clipboard}, {"chat", Permission::Chat},
    {"send-files", Permission::SendFiles}, {"get-files", Permission::GetFiles}, {"sound", Permission::Sound},
    {"print", Permission::Print},
    {"record", Permission::Record},       {"skip-approval", Permission::SkipApproval},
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

std::vector<AccessEntry> parseAccess(std::string_view text) {
    std::vector<AccessEntry> result;
    if (trim(text).empty()) return result;
    for (const std::string_view part : split(text, ",")) {
        const std::string_view entry = trim(part);
        const std::size_t colon = entry.rfind(':');
        const std::string_view name = trim(entry.substr(0, colon));
        if (colon == entry.npos || name.empty() || name == "@") {
            throw SettingError("The permission entry \"" + std::string(entry) + "\" is not correct.");
        }
        Permission permission = Permission::None;
        for (const std::string_view item : split(entry.substr(colon + 1), "+")) {
            permission = permission | parsePermission(trim(item));
        }
        result.push_back({std::string(name), permission});
    }
    return result;
}

std::string formatAccess(const std::vector<AccessEntry>& entries) {
    std::string result;
    for (const AccessEntry& entry : entries) {
        std::string items;
        for (const auto& known : kNames) {
            // Use a preset if it has the same permissions. If not, name each one.
            if (known.permission == entry.permission) {
                items = known.name;
                break;
            }
            const auto bits = static_cast<std::uint32_t>(known.permission);
            const bool single = bits != 0 && (bits & (bits - 1)) == 0;
            if (single && permits(entry.permission, known.permission)) {
                items += (items.empty() ? "" : "+") + std::string(known.name);
            }
        }
        result += (result.empty() ? "" : ", ") + entry.name + ":" + items;
    }
    return result;
}

Permission AccessList::find(const Account& account) const {
    std::optional<Permission> user;
    std::optional<Permission> groups;
    std::optional<Permission> everyone;
    const auto add = [](std::optional<Permission>& set, Permission permission) {
        set = set.value_or(Permission::None) | permission;
    };
    // The numbers of an account service can be different only in small and capital letters.
    const auto same = [&](std::string_view a, std::string_view b) { return account.outside ? a == b : sameName(a, b); };
    for (const AccessEntry& entry : entries_) {
        const std::string_view name = entry.name;
        if (name == "*") {
            if (!account.outside) add(everyone, entry.permission);
        } else if (!name.starts_with('@')) {
            if (same(name, account.name)) add(user, entry.permission);
        } else if (std::ranges::any_of(account.groups, [&](const auto& group) { return same(name.substr(1), group); })) {
            add(groups, entry.permission);
        }
    }
    const Permission result = user ? *user : groups ? *groups : everyone.value_or(Permission::None);
    // Without the picture, the other permissions let a user type blindly.
    return permits(result, Permission::View) ? result : Permission::None;
}

}  // namespace solidvnc::server
