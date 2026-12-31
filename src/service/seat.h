// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>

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

    /** Do the work of Ctrl+Alt+Delete, on systems that keep these keys from programs. */
    virtual void pressSecureAttention() {}
};

}  // namespace solidvnc::server
