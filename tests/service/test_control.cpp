// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>

#include "control/control_client.h"
#include "control/control_server.h"

using namespace solidvnc::server;

namespace {

/** A server that keeps one setting. */
class FakeTarget : public ControlTarget {
public:
    ControlMessage state() override {
        return {"state", {{"condition", connected ? "connected" : "ready"}, {"address", "192.0.2.1"}, {"address", "192.0.2.2"}}};
    }
    ControlMessage settings(bool) override { return {"settings", {{"port", port()}}}; }
    void change(const ControlMessage& change) override {
        if (change.value("port") == "0") throw std::runtime_error("The port is not correct.");
        const std::scoped_lock lock(mutex_);
        port_ = change.value("port");
    }
    void disconnect(int guest) override { disconnected = guest; }
    void stop() override { stopped = true; }
    void record(bool on) override { recorded = on; }
    void useOneTimeCode(bool on) override { hasCode = on; }
    void chat(const std::string& text) override {
        const std::scoped_lock lock(mutex_);
        chat_ = text;
    }
    void sendFiles(int guest, const std::vector<std::pair<std::string, std::string>>& files) override {
        const std::scoped_lock lock(mutex_);
        for (const auto& [path, name] : files) chat_ += std::to_string(guest) + path + "=" + name + ";";
    }
    bool atComputer(std::uint32_t) override { return present; }

    /** Get the last chat message of the person. */
    std::string chatted() {
        const std::scoped_lock lock(mutex_);
        return chat_;
    }

    /** Get the setting. */
    std::string port() {
        const std::scoped_lock lock(mutex_);
        return port_;
    }

    std::atomic<bool> connected{false};
    std::atomic<int> disconnected{-1};
    std::atomic<bool> stopped{false};
    std::atomic<bool> recorded{false};
    std::atomic<bool> hasCode{false};
    std::atomic<bool> present{true};

private:
    std::mutex mutex_;
    std::string port_ = "5900";
    std::string chat_;
};

/** Get an address that no server of this computer uses. */
std::string testAddress() { return controlAddress(ServerMode::User) + "-test"; }

/** A server and its address. */
struct Fixture {
    FakeTarget target;
    ControlServer server{testAddress(), ServerMode::User, target};

    /** Connect a window. */
    static ControlClient connect() {
        auto stream = connectLocal(testAddress(), ServerMode::User);
        REQUIRE(stream);
        return ControlClient(std::move(stream));
    }
};

}  // namespace

TEST_CASE("a message keeps its values") {
    const ControlMessage message{"state", {{"address", "a"}, {"address", "b = c"}, {"empty", ""}}};
    CHECK(formatControl(message) == "state\naddress = a\naddress = b = c\nempty = \n\n");
    CHECK(message.all("address") == std::vector<std::string>{"a", "b = c"});
    CHECK(message.value("missing").empty());
}

TEST_CASE("a value cannot add a line") {
    CHECK(formatControl({"event", {{"text", "a\r\nb\x7F"}}}) == "event\ntext = a  b \n\n");
}

TEST_CASE("the window reads and changes the server") {
    Fixture f;
    auto window = Fixture::connect();
    CHECK(window.ask({"state", {}}) == f.target.state());
    CHECK(window.ask({"settings", {}}).value("port") == "5900");
    CHECK(window.ask({"change", {{"port", "5901"}}}).type == "done");
    CHECK(f.target.port() == "5901");
    CHECK_THROWS_WITH(window.ask({"change", {{"port", "0"}}}), "The port is not correct.");
    CHECK_THROWS_WITH(window.ask({"fly", {}}), "This server does not know the request \"fly\".");
    CHECK_THROWS(window.ask({"disconnect", {{"guest", "x"}}}));
    CHECK(f.target.disconnected == -1);
    window.ask({"disconnect", {{"guest", "7"}}});
    CHECK(f.target.disconnected == 7);
    window.ask({"record", {{"on", "on"}}});
    CHECK(f.target.recorded);
    window.ask({"record", {{"on", "off"}}});
    CHECK_FALSE(f.target.recorded);
    window.ask({"stop", {}});
    CHECK(f.target.stopped);
}

TEST_CASE("the server sends the state only when it changes") {
    Fixture f;
    auto window = Fixture::connect();
    window.send({"watch", {}});
    CHECK(window.receive()->value("condition") == "ready");
    f.server.stateChanged();  // Nothing changed, thus the window gets no message.
    f.target.connected = true;
    f.server.stateChanged();
    CHECK(window.receive()->value("condition") == "connected");
    f.server.tell("alice connected.");
    CHECK(window.receive() == ControlMessage{"event", {{"text", "alice connected."}}});
}

TEST_CASE("a chat message keeps its lines") {
    for (const char* text : {"", "one", "one\ntwo", "\n\nthree\n"}) {
        CAPTURE(text);
        CHECK(chatText(makeChat(text)) == text);
    }
    CHECK(makeChat("one\r\ntwo", "alice") == ControlMessage{"chat", {{"sender", "alice"}, {"text", "one"}, {"text", "two"}}});
}

TEST_CASE("only the person at the computer can chat") {
    Fixture f;
    auto window = Fixture::connect();
    CHECK(window.ask(makeChat("hello\nyou")).type == "done");
    CHECK(f.target.chatted() == "hello\nyou");
    CHECK_FALSE(f.server.chat("nobody looks", "alice"));
    window.send({"watch", {}});
    REQUIRE(window.receive());
    CHECK(f.server.chat("hi", "alice"));
    CHECK(window.receive() == makeChat("hi", "alice"));

    f.target.present = false;
    CHECK_FALSE(f.server.chat("secret", "alice"));
    CHECK_THROWS_WITH(Fixture::connect().ask(makeChat("no")), "Only the person at the computer can do this.");
}

TEST_CASE("only the person at the computer can send files") {
    Fixture f;
    const ControlMessage request{"send-files", {{"guest", "2"}, {"path", "/a/b"}, {"name", "b"}, {"path", "/c"}, {"name", "d/c"}}};
    auto window = Fixture::connect();
    CHECK(window.ask(request).type == "done");
    CHECK(f.target.chatted() == "2/a/b=b;2/c=d/c;");
    CHECK_THROWS_WITH(window.ask({"send-files", {{"guest", "0"}, {"path", "/a"}}}), "Each file must have a path and a name.");
    f.target.present = false;
    CHECK_THROWS_WITH(window.ask(request), "Only the person at the computer can do this.");
}

TEST_CASE("a window that does not read cannot stop the server") {
    Fixture f;
    auto slow = Fixture::connect();
    slow.send({"watch", {}});
    REQUIRE(slow.receive());
    const std::string text(100 * 1024, 'x');
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i) f.server.tell(text);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
    CHECK(Fixture::connect().ask({"state", {}}).type == "state");
}

TEST_CASE("wrong data ends the connection") {
    Fixture f;
    auto window = Fixture::connect();
    window.send({"state\nnot a value", {}});
    CHECK_FALSE(window.receive());
}

TEST_CASE("only one server can use the address") {
    FakeTarget target;
    {
        Fixture f;
        CHECK_THROWS(ControlServer(testAddress(), ServerMode::User, target));
    }
    CHECK_FALSE(connectLocal(testAddress(), ServerMode::User));
    ControlServer(testAddress(), ServerMode::User, target);
}
