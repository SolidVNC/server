// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <memory>

#include "accounts.h"
#include "settings.h"

namespace solidvnc::server {

/** A second examination of a user who sent a correct password. All threads can use an object of this class. */
class SecondFactor {
public:
    virtual ~SecondFactor() = default;

    /**
     * Examine a user. The function can wait until the person answers, for example on a telephone.
     * @param account  The user, after the computer accepted the password.
     * @param request  The data from the client.
     * @throws std::exception  The user is not correct, or there is no result. The text is for the activity log.
     */
    virtual void check(const Account& account, const SignInRequest& request) = 0;

    /** Stop check() in all threads, and refuse the next calls of it. */
    void cancel() { cancelled_ = true; }

protected:
    /** Tell if there was a call of cancel(). */
    bool cancelled() const { return cancelled_; }

private:
    std::atomic<bool> cancelled_{false};
};

/**
 * Make the second factor that the settings select.
 * @param settings  The settings.
 * @return The second factor, or null if the password is sufficient.
 * @throws SettingError  A necessary setting is missing.
 */
std::unique_ptr<SecondFactor> makeSecondFactor(const ServerSettings& settings);

}  // namespace solidvnc::server
