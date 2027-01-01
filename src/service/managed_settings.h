// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The settings that the administrator of an organization makes for many computers.
#pragma once

#include <functional>
#include <map>
#include <string>

#include "settings.h"
#include "solidvnc/policy/policy.h"
#include "solidvnc/policy/template.h"

namespace solidvnc::server {

/**
 * Set the values that the administrator made. They have priority over all other values.
 * @param settings  The settings of this computer.
 * @param policy    The values of the administrator.
 * @throws SettingError  The server does not know a name, a value is not correct, or the setting is secret.
 */
ServerSettings withPolicy(ServerSettings settings, const policy::Policy& policy);

/** Make the files for the Group Policy editor of Windows, with all settings that can have a policy. */
policy::Template makePolicyTemplate();

/**
 * Finds a change of the policies while the server operates.
 *
 * Windows removes all policies for a moment when it updates them. Thus a change
 * counts only if two tests in sequence find the same policies.
 */
class PolicyWatch {
public:
    using Reader = std::function<policy::Policy()>;

    /**
     * Keep the policies that the server uses now.
     * @param used  The policies.
     * @param read  Reads the policies of the computer.
     */
    PolicyWatch(const policy::Policy& used, Reader read) : used_(used.values()), read_(std::move(read)), last_(used_) {}

    /** Read the policies again, and tell if the server must use the new ones. */
    bool changed();

private:
    using Values = policy::Policy::Values;

    /** Read the policies. A policy that is not correct gives its error as the value of an empty name. */
    Values current() const;

    const Values used_;
    const Reader read_;
    Values last_;  ///< The result of the last test.
};

}  // namespace solidvnc::server
