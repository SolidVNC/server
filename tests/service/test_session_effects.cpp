// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/session_effects.h"
#include "support/fake_platform.h"

using namespace solidvnc::server;
using Steps = std::vector<std::string>;

TEST_CASE("the effects start with the first user and end after the last user") {
    FakePlatform platform;
    SessionEffects effects(platform);
    ServerSettings settings;
    settings.blankScreen = settings.blockLocalInput = true;
    settings.lastUser = LastUserAction::Lock;
    CHECK(effects.userConnected(settings).empty());
    CHECK(effects.userConnected(settings).empty());
    CHECK(platform.steps.list() == Steps{"+blank", "+input-2"});
    CHECK(effects.userDisconnected(settings).empty());
    CHECK(platform.steps.list().size() == 2);
    CHECK(effects.userDisconnected(settings).empty());
    CHECK(platform.steps.list() == Steps{"+blank", "+input-2", "lock", "-input-2", "-blank"});
    CHECK(effects.userDisconnected(settings).empty());
    CHECK(effects.users() == 0);
}

TEST_CASE("each user gets a message for a setting that does not operate") {
    FakePlatform platform;
    SessionEffects effects(platform);
    ServerSettings settings;
    settings.removeBackground = true;
    settings.lastUser = LastUserAction::LogOff;
    CHECK(effects.userConnected(settings).size() == 1);
    CHECK(effects.userConnected(settings).size() == 1);
    CHECK(effects.userDisconnected(settings).empty());
    CHECK(effects.userDisconnected(settings) == Steps{"The action after the last user failed: No log-off."});
}

TEST_CASE("the effects end if the server stops") {
    FakePlatform platform;
    ServerSettings settings;
    settings.blankScreen = true;
    { SessionEffects(platform).userConnected(settings); }
    CHECK(platform.steps.list() == Steps{"+blank", "-blank"});
}
