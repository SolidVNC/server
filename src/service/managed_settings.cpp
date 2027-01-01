// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "managed_settings.h"

#include <utility>
#include <vector>

namespace solidvnc::server {

ServerSettings withPolicy(ServerSettings settings, const policy::Policy& policy) {
    for (const auto& [name, value] : policy.values()) {
        try {
            if (findSetting(name).secret) throw SettingError("All users can read a policy, thus \"" + name + "\" cannot be there.");
            setSetting(settings, name, value);
        } catch (const SettingError& error) {
            throw SettingError(std::string("The policy of your organization is not correct. ") + error.what());
        }
    }
    return settings;
}

policy::Template makePolicyTemplate() {
    std::vector<policy::Setting> settings;
    for (const SettingInfo& info : settingTable()) {
        if (info.secret) continue;
        policy::Setting setting{info.name, info.help, policy::ValueType::Text, info.minimum, info.maximum, choicesOf(info)};
        if (std::holds_alternative<bool ServerSettings::*>(info.member)) setting.type = policy::ValueType::Switch;
        if (std::holds_alternative<int ServerSettings::*>(info.member)) setting.type = policy::ValueType::Number;
        if (!setting.choices.empty()) setting.type = policy::ValueType::Choice;
        settings.push_back(std::move(setting));
    }
    return policy::makeTemplate(policy::Program::Server, settings);
}

bool PolicyWatch::changed() {
    const Values before = std::exchange(last_, current());
    return last_ != used_ && last_ == before;
}

PolicyWatch::Values PolicyWatch::current() const {
    try {
        return read_().values();
    } catch (const policy::PolicyError& error) {
        return {{"", error.what()}};
    }
}

}  // namespace solidvnc::server
