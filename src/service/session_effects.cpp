// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "session_effects.h"

namespace solidvnc::server {

std::vector<std::string> SessionEffects::userConnected(const ServerSettings& settings) {
    if (++users_ > 1) return problems_;
    problems_.clear();
    using Kind = EffectEntry::Kind;
    // The local user must not see the desktop while the other changes start.
    if (settings.blankScreen) apply(Kind::Blank, "make the screen black", problems_);
    if (settings.blockLocalInput) apply(Kind::BlockInput, "block the local keyboard and mouse", problems_);
    if (settings.removeBackground) apply(Kind::Background, "remove the desktop picture", problems_);
    if (settings.disableEffects) apply(Kind::VisualEffects, "stop the visual effects", problems_);
    return problems_;
}

std::vector<std::string> SessionEffects::userDisconnected(const ServerSettings& settings) {
    std::vector<std::string> messages;
    if (users_ == 0 || --users_ > 0) return messages;
    try {
        // Lock before the screen comes back, so that nobody can use the open desktop.
        if (settings.lastUser == LastUserAction::Lock) platform_.lock();
        if (settings.lastUser == LastUserAction::LogOff) platform_.logOff();
    } catch (const std::exception& error) {
        messages.push_back(std::string("The action after the last user failed: ") + error.what());
    }
    restore();
    return messages;
}

void SessionEffects::apply(EffectEntry::Kind kind, const std::string& name,
                           std::vector<std::string>& messages) {
    std::string cause = "This system has no method for it.";
    for (EffectEntry& entry : platform_.effects()) {
        if (entry.kind != kind) continue;
        try {
            entry.effect->apply();
            active_.push_back(std::move(entry.effect));
            return;
        } catch (const std::exception& error) {
            cause = error.what();
        }
    }
    messages.push_back("The server could not " + name + ". " + cause);
}

void SessionEffects::restore() noexcept {
    while (!active_.empty()) {
        try {
            active_.back()->restore();
        } catch (const std::exception&) {
            // Continue, because the other changes must also end.
        }
        active_.pop_back();
    }
}

}  // namespace solidvnc::server
