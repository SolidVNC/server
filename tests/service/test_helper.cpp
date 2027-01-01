// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <atomic>
#include <thread>

#include "service/helper_host.h"
#include "service/helper_keeper.h"
#include "service/helper_platform.h"
#include "service/session_effects.h"
#include "support/fake_platform.h"
#include "support/stream_pair.h"

using namespace solidvnc::server;
using namespace std::chrono_literals;
using Steps = std::vector<std::string>;

namespace {

/** A helper on a computer for tests. */
class Helper {
public:
    /** @param service  The service that uses the helper. */
    explicit Helper(HelperPlatform& service) {
        platform.screens = {{"gdi", true}};
        StreamPair pair = makeStreamPair();
        thread_ = std::thread([this, stream = std::move(pair.helper)]() mutable {
            HelperHost(platform, std::move(stream)).run();
        });
        service.attach(std::move(pair.service));
    }
    ~Helper() { join(); }

    /** Wait for the end of the helper. */
    void join() {
        if (thread_.joinable()) thread_.join();
    }

    FakePlatform platform;

private:
    std::thread thread_;
};

/**
 * Get the picture of the helper.
 * @param capture  The capture.
 * @param image    Gets the picture.
 */
bool grab(ScreenCapture& capture, Image& image) { return capture.grab(image, 10ms); }

}  // namespace

TEST_CASE("the service gets the picture through the helper") {
    HelperPlatform service(true);
    Helper helper(service);
    const auto capture = std::move(service.captures()[0]);
    capture->open();
    Image image;
    REQUIRE(grab(*capture, image));
    CHECK(image.width() == FakePlatform::kWidth);
    CHECK(image.height() == FakePlatform::kHeight);
    CHECK(image.at({FakePlatform::kWidth - 1, FakePlatform::kHeight - 1}) == FakePlatform::kColor);
    service.attach(nullptr);
}

TEST_CASE("the service gets the areas of the monitors") {
    HelperPlatform service(true);
    StreamPair pair = makeStreamPair();
    FakePlatform platform;
    platform.screens = {{"gdi", true}};
    platform.monitors = {{0, 0, 20, 30}, {20, 5, 20, 25}};
    std::thread thread([&] { HelperHost(platform, std::move(pair.helper)).run(); });
    service.attach(std::move(pair.service));
    const auto capture = std::move(service.captures()[0]);
    capture->open();
    Image image;
    REQUIRE(grab(*capture, image));
    CHECK(image.monitors() == platform.monitors);
    service.attach(nullptr);
    thread.join();
}

TEST_CASE("the service sends the input through the helper, which releases it at the end") {
    HelperPlatform service(true);
    Helper helper(service);
    const auto sender = std::move(service.senders()[0]);
    sender->open();
    sender->move({7, 8});
    sender->button(kLeft, true);
    sender->key(65, true);
    REQUIRE(helper.platform.steps.waitFor(4));
    service.attach(nullptr);
    helper.join();
    CHECK(helper.platform.steps.list() ==
          Steps{"move 7,8", "move 7,8", "+button 1", "+key 65", "-key 65", "-button 1"});
}

TEST_CASE("a new helper gets the active effects, and the old one ends them") {
    HelperPlatform service(true);
    Helper first(service);
    const auto effect = startEffect(service, EffectEntry::Kind::Blank);
    CHECK(first.platform.steps.list() == Steps{"+blank"});
    Helper second(service);
    REQUIRE(second.platform.steps.waitFor(1));
    first.join();
    CHECK(first.platform.steps.list() == Steps{"+blank", "-blank"});
    effect->restore();
    CHECK(second.platform.steps.list() == Steps{"+blank", "-blank"});
    service.attach(nullptr);
}

TEST_CASE("the service gets the cause of a problem on the desktop") {
    HelperPlatform service(true);
    Helper helper(service);
    CHECK_THROWS_WITH_AS(startEffect(service, EffectEntry::Kind::Background), "This system has no method for it.",
                         NotAvailable);
    CHECK_THROWS_WITH_AS(service.logOff(), "No log-off.", NotAvailable);
    service.lock();
    CHECK(helper.platform.steps.list() == Steps{"lock"});
    service.attach(nullptr);
}

TEST_CASE("the helper types a password only on the lock screen") {
    HelperPlatform service(true);
    Helper helper(service);
    service.unlock("A1");
    CHECK(helper.platform.steps.list().empty());
    helper.platform.locked = true;
    service.unlock("A1");
    CHECK(helper.platform.steps.list() ==
          Steps{"+key 65", "-key 65", "+key 49", "-key 49", "+key 65293", "-key 65293"});
    service.attach(nullptr);
}

TEST_CASE("the question and the messages go to the desktop") {
    HelperPlatform service(true);
    Helper helper(service);
    CHECK_FALSE(service.ask("title", "question", 1s));
    service.notify("title", "message");
    REQUIRE(helper.platform.messages.waitFor(1));
    CHECK(helper.platform.messages.list() == Steps{"message"});
    service.attach(nullptr);
}

TEST_CASE("the clipboard goes through the helper") {
    HelperPlatform service(true);
    Helper helper(service);
    const auto clipboard = service.clipboard();
    clipboard->set("from the service");
    REQUIRE(helper.platform.steps.waitFor(1));
    CHECK(helper.platform.steps.list() == Steps{"clipboard from the service"});
    helper.platform.copy("from the desktop");
    std::optional<std::string> text;
    for (int i = 0; i < 200 && !text; ++i) {
        std::this_thread::sleep_for(10ms);
        text = clipboard->take();
    }
    CHECK(text == "from the desktop");
    service.attach(nullptr);
}

TEST_CASE("the shape of the pointer goes through the helper, and also through the next one") {
    HelperPlatform service(true);
    const PointerShape arrow{2, 1, {1, 0}, {0xFF102030, 0}};
    const PointerShape beam{1, 1, {0, 0}, {0xFFFFFFFF}};
    Helper first(service);
    first.platform.pointer.set(arrow);
    const auto watch = service.pointerWatch();
    const auto next = [&] {
        std::optional<PointerShape> shape;
        for (int i = 0; i < 200 && !shape; ++i) {
            std::this_thread::sleep_for(10ms);
            shape = watch->take();
        }
        return shape;
    };
    CHECK(next() == arrow);
    Helper second(service);
    second.platform.pointer.set(beam);
    CHECK(next() == beam);
    service.attach(nullptr);
}

TEST_CASE("the service has no desktop without a helper") {
    HelperPlatform service(true);
    const auto capture = std::move(service.captures()[0]);
    capture->open();
    Image nothing;
    CHECK_FALSE(grab(*capture, nothing));
    {
        Helper helper(service);
        capture->open();
        Image image;
        CHECK(grab(*capture, image));
        service.attach(nullptr);
        CHECK_THROWS_AS(grab(*capture, image), NotAvailable);
    }
    CHECK_THROWS_AS(service.lock(), NotAvailable);
}

TEST_CASE("work without a desktop waits for the next helper") {
    StepList attention;
    HelperPlatform service(true, {}, [&] { attention.add("secure attention"); });
    const auto effect = startEffect(service, EffectEntry::Kind::Blank);
    const auto sender = std::move(service.senders()[0]);
    sender->open();
    sender->key(65, true);
    CHECK_FALSE(service.clipboard()->take());

    Helper helper(service);
    REQUIRE(helper.platform.steps.waitFor(1));
    CHECK(helper.platform.steps.list() == Steps{"+blank"});

    // Ctrl+Alt+Delete.
    for (const std::uint32_t key : {0xFFE3U, 0xFFE9U}) sender->key(key, true);
    CHECK(attention.list().empty());
    sender->key(0xFFFF, true);
    CHECK(attention.list() == Steps{"secure attention"});
    service.attach(nullptr);
}

TEST_CASE("the service gets the problems that belong to no request") {
    StepList problems;
    HelperPlatform service(true, [&](const std::string& text) { problems.add(text); });
    const auto effect = startEffect(service, EffectEntry::Kind::Background);
    Helper helper(service);
    REQUIRE(problems.waitFor(1));
    CHECK(problems.list() == Steps{"This system has no method for it."});
    service.attach(nullptr);
}

namespace {

/** A monitor for tests. Its helpers operate in this process. */
class FakeSeat : public Seat {
public:
    /** The helper of the seat. */
    class Process : public HelperProcess {
    public:
        /**
         * Start the helper.
         * @param seat    The seat.
         * @param stream  The connection to the service.
         */
        Process(FakeSeat& seat, std::unique_ptr<solidvnc::Stream> stream)
            : seat_(seat), host_(platform_, std::move(stream)), thread_([this] { host_.run(); }) {}
        ~Process() override { thread_.join(); }
        bool running() override {
            if (seat_.failure.exchange(false)) {
                ended_ = true;
                host_.stop();
            }
            return !ended_;
        }

    private:
        FakeSeat& seat_;
        bool ended_ = false;
        FakePlatform platform_;
        HelperHost host_;
        std::thread thread_;
    };

    std::string desktop() override {
        const std::scoped_lock lock(mutex_);
        return desktop_;
    }
    StartedHelper startHelper() override {
        const std::string name = desktop();
        starts.add(name);
        if (name == "bad") throw std::runtime_error("The system refused.");
        StreamPair pair = makeStreamPair();
        return {std::make_unique<Process>(*this, std::move(pair.helper)), std::move(pair.service)};
    }
    bool someoneLoggedOn() override { return !desktop().empty(); }
    bool hasMonitor(std::uint32_t) override { return true; }

    /**
     * Show a different desktop.
     * @param name  The name.
     */
    void show(std::string name) {
        const std::scoped_lock lock(mutex_);
        desktop_ = std::move(name);
    }

    StepList starts;
    std::atomic<bool> failure{false};

private:
    std::mutex mutex_;
    std::string desktop_;
};

}  // namespace

TEST_CASE("the keeper starts a helper on each new desktop, and after a failure") {
    StepList problems;
    FakeSeat seat;
    HelperPlatform service(true);
    {
        const HelperKeeper keeper(seat, service, [&](const std::string& text) { problems.add(text); });
        seat.show("alice");
        REQUIRE(seat.starts.waitFor(1));
        seat.show("bob");
        REQUIRE(seat.starts.waitFor(2));
        seat.failure = true;
        REQUIRE(seat.starts.waitFor(3));
        seat.show("bad");
        // The keeper tries again, and it reports the cause one time.
        REQUIRE(seat.starts.waitFor(9));
        CHECK(problems.list() == Steps{"The system refused."});
    }
    const Steps starts = seat.starts.list();
    CHECK(Steps(starts.begin(), starts.begin() + 5) == Steps{"alice", "bob", "bob", "bad", "bad"});
    CHECK_THROWS_AS(service.lock(), NotAvailable);
}

TEST_CASE("the service stops to use a helper that sends wrong data") {
    using solidvnc::ByteWriter;
    // Rows that are not in the picture, an incorrect size, a short message, and an unknown one.
    const std::pair<Message, ByteWriter> messages[] = {
        {Message::Rows, ByteWriter().u32(1).u32(1).u32(1).u32(0)},
        {Message::Rows, ByteWriter().u32(1).u32(2).u32(1).u32(0).u32(0)},
        {Message::Rows, ByteWriter().u32(0xFFFFFFFF).u32(0xFFFFFFFF).u32(0).u32(0)},
        {Message::Rows, ByteWriter().u32(0).u32(1).u32(0)},
        {Message::Reply, ByteWriter().u8(1)},
        {static_cast<Message>(200), ByteWriter()}};
    for (const auto& [type, contents] : messages) {
        CAPTURE(static_cast<int>(type));
        HelperPlatform service(true);
        StreamPair pair = makeStreamPair();
        Channel helper(std::move(pair.helper));
        service.attach(std::move(pair.service));
        helper.send(type, contents);
        CHECK_THROWS_WITH_AS(service.lock(), "The desktop closed.", NotAvailable);
    }
}
