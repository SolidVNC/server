// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <string>
#include <utility>

#include "service/input_control.h"

using namespace solidvnc::server;
using namespace std::chrono_literals;

namespace {

/** Writes the input to a text. */
class FakeSender : public InputSender {
public:
    FakeSender() : InputSender("fake") {}
    void open() override {}
    void key(std::uint32_t keysym, bool down) override { add(down, "k" + std::to_string(keysym)); }
    void move(Point position) override { text += "@" + std::to_string(position.x) + " "; }
    void button(Button button, bool down) override { add(down, "b" + std::to_string(button)); }

    /** Get the input since the last call. */
    std::string take() { return std::exchange(text, {}); }

private:
    /**
     * Add one press or release.
     * @param down  True for a press.
     * @param name  The key or the button.
     */
    void add(bool down, const std::string& name) { text += (down ? "+" : "-") + name + " "; }

    std::string text;
};

const InputControl::Clock::time_point kStart{1h};

}  // namespace

TEST_CASE("InputControl releases the keys and buttons of a user that goes away") {
    FakeSender sender;
    InputControl control(sender);
    const auto user = control.add(Permission::Normal, kStart);
    control.key(user, 65, true, kStart);
    control.pointer(user, {5, 5}, kLeft | kWheelUp, kStart);
    control.pointer(user, {6, 5}, kLeft, kStart);
    CHECK(sender.take() == "+k65 @5 +b1 +b8 @6 -b8 ");
    control.remove(user);
    CHECK(sender.take() == "-k65 -b1 ");
    control.key(user, 65, true, kStart);
    CHECK(sender.take().empty());
}

TEST_CASE("InputControl applies the permissions") {
    FakeSender sender;
    InputControl control(sender);
    const auto viewer = control.add(Permission::ViewOnly, kStart);
    const auto typist = control.add(Permission::View | Permission::Keyboard, kStart);
    control.key(viewer, 65, true, kStart + 10s);
    control.pointer(typist, {5, 5}, kLeft, kStart);
    CHECK(sender.take().empty());
    control.key(typist, 65, true, kStart);
    CHECK(sender.take() == "+k65 ");
    CHECK(control.idleTime(viewer, kStart + 15s) == 5s);
}

TEST_CASE("InputControl permits one controller at a time") {
    FakeSender sender;
    InputControl control(sender);
    const auto first = control.add(Permission::Normal, kStart);
    const auto second = control.add(Permission::Normal, kStart);
    control.key(first, 65, true, kStart);
    control.key(second, 66, true, kStart + 5s);
    CHECK(sender.take() == "+k65 ");
    control.key(first, 65, false, kStart + 6s);
    control.key(second, 66, true, kStart + 6500ms);
    CHECK(sender.take() == "-k65 ");
    // The second user did not press this key, thus the release has no effect.
    control.key(second, 66, false, kStart + 7100ms);
    CHECK(sender.take().empty());
    control.key(second, 66, true, kStart + 7200ms);
    CHECK(sender.take() == "+k66 ");
    control.remove(second);
    control.key(first, 67, true, kStart + 7300ms);
    CHECK(sender.take() == "-k66 +k67 ");
}
