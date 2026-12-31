// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "service/activity_log.h"

using namespace solidvnc::server;

TEST_CASE("the log has one line for each event") {
    const std::chrono::system_clock::time_point time{std::chrono::seconds(1798714953)};
    CHECK(formatActivity({Activity::Connected, "10.0.0.1", "alice", ""}, time) ==
          "2026-12-31T11:02:33Z connected address=\"10.0.0.1\" user=\"alice\"");
}

TEST_CASE("a client cannot write its own line") {
    const std::string line = formatActivity({Activity::SignInFailed, "", "x\"\n2026 connected\\\x7f", ""}, {});
    CHECK(line == "1970-01-01T00:00:00Z sign-in-failed user=\"x\\x22\\x0a2026 connected\\x5c\\x7f\"");
    CHECK(formatActivity({Activity::SignInFailed, "", std::string(100000, 'a'), ""}, {}).size() < 400);
}

TEST_CASE("the log gives each line to its destination") {
    std::vector<std::string> lines;
    ActivityLog log([&](std::string_view line) { lines.emplace_back(line); });
    log.add({Activity::Started, "", "", "port 5900"});
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].ends_with(" started detail=\"port 5900\""));
}
