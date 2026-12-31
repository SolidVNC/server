// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <thread>

#include "service/helper_host.h"
#include "service/helper_platform.h"
#include "service/session_effects.h"
#include "solidvnc/base/tcp_listener.h"
#include "support/fake_platform.h"

using namespace solidvnc::server;
using namespace std::chrono_literals;
using Steps = std::vector<std::string>;

namespace {

/** Two ends of one connection. */
struct Pair {
    std::unique_ptr<solidvnc::Stream> service;
    std::unique_ptr<solidvnc::Stream> helper;
};

/** Make a connection in this computer. */
Pair connectPair() {
    solidvnc::TcpListener listener({"127.0.0.1", 0});
    std::unique_ptr<solidvnc::Stream> client;
    std::thread thread([&] { client = solidvnc::TcpStream::connect({"127.0.0.1", listener.port()}); });
    auto server = listener.accept();
    thread.join();
    return {std::move(client), std::move(server)};
}

/** A helper on a computer for tests. */
class Helper {
public:
    /** @param service  The service that uses the helper. */
    explicit Helper(HelperPlatform& service) {
        platform.screens = {{"gdi", true}};
        Pair pair = connectPair();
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

TEST_CASE("the service has no desktop without a helper") {
    HelperPlatform service(true);
    const auto capture = std::move(service.captures()[0]);
    CHECK_THROWS_AS(capture->open(), NotAvailable);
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
        Pair pair = connectPair();
        Channel helper(std::move(pair.helper));
        service.attach(std::move(pair.service));
        helper.send(type, contents);
        CHECK_THROWS_WITH_AS(service.lock(), "The desktop closed.", NotAvailable);
    }
}
