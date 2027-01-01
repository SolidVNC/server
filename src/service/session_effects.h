// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <string>
#include <vector>

#include "settings.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/**
 * Make one change with the first method that operates.
 * @param platform  The computer.
 * @param kind      The change.
 * @return The active change. Call restore() to end it.
 * @throws NotAvailable  No method operates.
 */
std::unique_ptr<SessionEffect> startEffect(Platform& platform, EffectEntry::Kind kind);

/**
 * Makes the temporary changes to the computer while users are connected.
 *
 * The changes start with the first user and end after the last user. The
 * destructor also ends them. Only one thread can use an object of this class.
 */
class SessionEffects {
public:
    /**
     * Prepare the changes.
     * @param platform  The computer. It must exist longer than this object.
     */
    explicit SessionEffects(Platform& platform) : platform_(platform) {}
    ~SessionEffects() { restore(); }
    SessionEffects(const SessionEffects&) = delete;
    SessionEffects& operator=(const SessionEffects&) = delete;

    /**
     * One more user is connected.
     * @param settings  The settings.
     * @return A message for each change that the system does not permit. Show
     *         them to the user, because privacy mode is then not complete.
     */
    std::vector<std::string> userConnected(const ServerSettings& settings);

    /**
     * One user disconnected.
     * @param settings  The settings.
     * @return A message for each action that failed.
     */
    std::vector<std::string> userDisconnected(const ServerSettings& settings);

    /** Get the number of connected users. */
    int users() const { return users_; }

private:
    /**
     * Make one change.
     * @param kind      The change.
     * @param name      The name of the change, for a message.
     * @param messages  Gets a message if no method operates.
     */
    void apply(EffectEntry::Kind kind, const std::string& name, std::vector<std::string>& messages);

    /** End all changes, with the newest one first. */
    void restore() noexcept;

    Platform& platform_;
    std::vector<std::unique_ptr<SessionEffect>> active_;
    std::vector<std::string> problems_;
    int users_ = 0;
};

}  // namespace solidvnc::server
