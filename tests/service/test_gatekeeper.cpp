// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include "service/gatekeeper.h"
#include "solidvnc/server/platform.h"

using namespace solidvnc::server;

namespace {

/** A computer with the users "alice" and "bob". The password of each one is "good". */
class FakeDoorway : public Doorway {
public:
    std::optional<Account> signIn(const SignInRequest& request) override {
        if (broken) throw NotAvailable("No accounts.");
        ++signIns;
        const bool known = request.user == "alice" || request.user == "bob";
        if (!known || request.password != "good") return std::nullopt;
        return Account{request.user, {}};
    }
    Permission defaultPermission(const Account& account) override {
        return account.name == "alice" ? Permission::Normal : Permission::None;
    }
    bool someoneLoggedOn() override { return loggedOn; }
    bool askPerson(const Account&, const std::string&, std::chrono::seconds timeout) override {
        ++questions;
        time = timeout;
        return accepts;
    }

    bool broken = false;
    bool loggedOn = true;
    bool accepts = false;
    int signIns = 0;
    int questions = 0;
    std::chrono::seconds time{0};
};

/** A gatekeeper that keeps its log in memory. */
struct Fixture {
    /** @param settings  The settings of the gatekeeper. */
    explicit Fixture(const ServerSettings& settings = {})
        : log([this](std::string_view line) { text += std::string(line) + "\n"; }), gate(settings, doorway, log) {}

    std::string text;
    FakeDoorway doorway;
    ActivityLog log;
    Gatekeeper gate;
};

}  // namespace

TEST_CASE("the default of the mode applies without a list of users") {
    Fixture f;
    const auto visitor = f.gate.signIn({"alice", "good", "10.0.0.1"});
    REQUIRE(visitor);
    CHECK(visitor->permission == Permission::Normal);
    CHECK_FALSE(f.gate.signIn({"bob", "good", "10.0.0.1"}));
    CHECK_FALSE(f.gate.signIn({"alice", "bad-secret", "10.0.0.1"}));
    CHECK(f.text.find("bad-secret") == f.text.npos);
}

TEST_CASE("the list of users replaces the default of the mode") {
    ServerSettings settings;
    settings.permissions = "bob:view";
    Fixture f(settings);
    CHECK_FALSE(f.gate.signIn({"alice", "good", "10.0.0.1"}));
    CHECK(f.gate.signIn({"bob", "good", "10.0.0.1"})->permission == Permission::View);
}

TEST_CASE("the address rules refuse an address") {
    ServerSettings settings;
    settings.addresses = "+10.0.0.0/8";
    Fixture f(settings);
    CHECK(f.gate.permitsAddress("10.1.2.3"));
    CHECK_FALSE(f.gate.permitsAddress("192.168.0.1"));
}

TEST_CASE("an address with many wrong passwords must wait, also with an account that has no permission") {
    Fixture f;
    for (int i = 0; i < 20; ++i) {
        f.gate.signIn({"alice", "bad", "10.0.0.1"});
        f.gate.signIn({"bob", "good", "10.0.0.1"});
    }
    CHECK(f.doorway.signIns < 10);
    CHECK_FALSE(f.gate.signIn({"alice", "good", "10.0.0.1"}));
    CHECK(f.gate.signIn({"alice", "good", "10.0.0.2"}));
}

TEST_CASE("a computer without accounts refuses") {
    Fixture f;
    f.doorway.broken = true;
    CHECK_FALSE(f.gate.signIn({"alice", "good", "10.0.0.1"}));
    CHECK(f.text.find("No accounts.") != f.text.npos);
}

TEST_CASE("the person at the computer accepts or refuses") {
    ServerSettings settings;
    settings.approvalSeconds = 7;
    const Visitor user{{"alice", {}}, "10.0.0.1", Permission::Normal};
    const Visitor administrator{{"alice", {}}, "10.0.0.1", Permission::Administrator};

    SUBCASE("never") {
        Fixture f(settings);
        CHECK(f.gate.approve(user));
        CHECK(f.doorway.questions == 0);
    }
    SUBCASE("always") {
        settings.approval = Approval::Always;
        Fixture f(settings);
        f.doorway.loggedOn = false;
        CHECK_FALSE(f.gate.approve(user));
        CHECK(f.doorway.time == std::chrono::seconds(7));
        f.doorway.accepts = true;
        CHECK(f.gate.approve(user));
        CHECK(f.gate.approve(administrator));
        CHECK(f.doorway.questions == 2);
    }
    SUBCASE("only when a person is logged on") {
        settings.approval = Approval::WhenLoggedOn;
        Fixture f(settings);
        CHECK_FALSE(f.gate.approve(user));
        f.doorway.loggedOn = false;
        CHECK(f.gate.approve(user));
    }
}
