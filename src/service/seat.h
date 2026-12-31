// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>

#include "accounts.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::server {

/** A helper program that operates now. The destructor stops it. */
class HelperProcess {
public:
    virtual ~HelperProcess() = default;

    /** Tell if the program operates. */
    virtual bool running() = 0;
};

/** A new helper, and the connection to it. */
struct StartedHelper {
    std::unique_ptr<HelperProcess> process;
    std::unique_ptr<Stream> stream;
};

/** The monitor and the keyboard of a computer, and the sessions of the users that share them. */
class Seat {
public:
    virtual ~Seat() = default;

    /**
     * Tell which desktop the monitor shows now. If the text changes, the
     * service must start a new helper.
     * @return A name for the desktop, or an empty text if there is no desktop.
     */
    virtual std::string desktop() = 0;

    /**
     * Start a helper on the desktop.
     * @throws std::exception  The system did not start it.
     */
    virtual StartedHelper startHelper() = 0;

    /** Tell if a person is logged on at the monitor. */
    virtual bool someoneLoggedOn() = 0;

    /**
     * Log a user on at the logon screen, or unlock the computer of the user.
     * The function has no effect if the monitor shows a usual desktop, or if a
     * different user locked the computer.
     * @param request  The correct sign-in.
     * @param account  The user.
     * @return False if the helper must type the password on the lock screen.
     */
    virtual bool logOn(const SignInRequest& request, const Account& account) {
        static_cast<void>(request);
        static_cast<void>(account);
        return true;
    }

    /** Do the work of Ctrl+Alt+Delete, on systems that keep these keys from programs. */
    virtual void pressSecureAttention() {}
};

}  // namespace solidvnc::server
