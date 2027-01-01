// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "input_control.h"

namespace solidvnc::server {

std::unique_ptr<InputSender> openInput(Platform& platform) {
    std::string causes;
    for (auto& sender : platform.senders()) {
        try {
            sender->open();
            return std::move(sender);
        } catch (const std::exception& error) {
            causes += " " + sender->name() + ": " + error.what();
        }
    }
    throw NotAvailable("The server cannot send input." + causes);
}

InputControl::User InputControl::add(Permission permission) {
    users_.emplace(next_, State{permission, {}, 0});
    return next_++;
}

void InputControl::remove(User user) {
    const auto found = users_.find(user);
    if (found == users_.end()) return;
    State state = std::move(found->second);
    users_.erase(found);
    if (controller_ == user) controller_ = 0;
    for (const std::uint32_t keysym : state.keys) sender_.key(keysym, false);
    setButtons(state, 0);
}

void InputControl::removeAll() {
    while (!users_.empty()) remove(users_.begin()->first);
}

InputControl::State* InputControl::take(User user, Permission need, Clock::time_point now) {
    const auto found = users_.find(user);
    if (found == users_.end()) return nullptr;
    State& state = found->second;
    if (!permits(state.permission, need)) return nullptr;
    if (controller_ != user) {
        if (const auto other = users_.find(controller_); other != users_.end()) {
            const bool holds = !other->second.keys.empty() || other->second.buttons != 0;
            if (holds || now - lastControl_ < kQuietTime) return nullptr;
        }
        controller_ = user;
    }
    lastControl_ = now;
    return &state;
}

void InputControl::key(User user, std::uint32_t keysym, bool down, Clock::time_point now) {
    State* state = take(user, Permission::Keyboard, now);
    if (!state) return;
    // The key can be down because of a different person. Release only the keys of this user.
    if (!down && state->keys.erase(keysym) == 0) return;
    if (down) state->keys.insert(keysym);
    sender_.key(keysym, down);
}

void InputControl::pointer(User user, Point position, unsigned buttons, Clock::time_point now) {
    State* state = take(user, Permission::Mouse, now);
    if (!state) return;
    sender_.move(position);
    setButtons(*state, buttons);
}

void InputControl::setButtons(State& state, unsigned buttons) {
    const unsigned changed = state.buttons ^ buttons;
    state.buttons = buttons;
    for (const Button button : {kLeft, kMiddle, kRight, kWheelUp, kWheelDown}) {
        if (changed & button) sender_.button(button, (buttons & button) != 0);
    }
}

}  // namespace solidvnc::server
