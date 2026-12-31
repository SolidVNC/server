// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <set>

#include "access_list.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/**
 * Sends the input of all users to the computer.
 *
 * Only one user controls the computer at a time. A different user can take
 * the control after the first user releases all keys and buttons, and then
 * does nothing for a short time. Only one thread can use an object of this
 * class, because Windows connects the input to the desktop of a thread.
 */
class InputControl {
public:
    using Clock = std::chrono::steady_clock;
    using User = int;

    static constexpr std::chrono::milliseconds kQuietTime{1000};  ///< The time before a different user can control.

    /** @param sender  Sends the input. It must be open, and exist longer than this object. */
    explicit InputControl(InputSender& sender) : sender_(sender) {}

    /**
     * Add a user.
     * @param permission  The permissions of the user.
     * @param now         The current time.
     * @return The number of the user for the other functions.
     */
    User add(Permission permission, Clock::time_point now = Clock::now());

    /**
     * Remove a user, and release all keys and buttons that the user pressed.
     * @param user  The user.
     */
    void remove(User user);

    /**
     * Press or release a key.
     * @param user    The user.
     * @param keysym  The X11 key symbol.
     * @param down    True to press the key.
     * @param now     The current time.
     */
    void key(User user, std::uint32_t keysym, bool down, Clock::time_point now = Clock::now());

    /**
     * Move the pointer, and press or release the buttons.
     * @param user      The user.
     * @param position  The position on the screen.
     * @param buttons   All buttons that are down, as in the VNC protocol.
     * @param now       The current time.
     */
    void pointer(User user, Point position, unsigned buttons, Clock::time_point now = Clock::now());

    /**
     * Get the time since the last input of a user. The input also counts if the
     * user has no permission to control, because the person is then not idle.
     * @param user  The user.
     * @param now   The current time.
     */
    Clock::duration idleTime(User user, Clock::time_point now = Clock::now()) const;

private:
    struct State {
        Permission permission;
        Clock::time_point lastInput;
        std::set<std::uint32_t> keys;  ///< The keys that are down.
        unsigned buttons = 0;          ///< The buttons that are down.
    };

    /**
     * Record that a user is active, and try to get the control.
     * @param user  The user.
     * @param need  The necessary permission.
     * @param now   The current time.
     * @return The user, or null to ignore the input.
     */
    State* take(User user, Permission need, Clock::time_point now);

    /**
     * Change the buttons of a user.
     * @param state    The user.
     * @param buttons  All buttons that must be down.
     */
    void setButtons(State& state, unsigned buttons);

    InputSender& sender_;
    std::map<User, State> users_;
    User next_ = 1;
    User controller_ = 0;  ///< The user in control, or 0.
    Clock::time_point lastControl_;
};

}  // namespace solidvnc::server
