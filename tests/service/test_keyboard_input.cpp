// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <string>
#include <utility>

#include "platform/keyboard_input.h"

using namespace solidvnc::server;

namespace {

/** A keyboard with letters. The code of a key is its small letter. */
class LetterKeyboard : public KeyboardInput {
public:
    LetterKeyboard() : KeyboardInput("letters") {}
    void open() override {}
    void move(Point) override {}
    void button(Button, bool) override {}

    /** Get the keys since the last call. */
    std::string take() { return std::exchange(text_, {}); }

protected:
    static constexpr std::uint32_t kShift = '^';

    Stroke find(std::uint32_t keysym) override {
        if (keysym == symbol::kShiftLeft) return {kShift, {}, false};
        const auto shift = held({symbol::kShiftLeft});
        const bool capital = keysym >= 'A' && keysym <= 'Z';
        const std::uint32_t code = capital ? keysym + 32 : keysym;
        if (capital && shift.empty()) return {code, {kShift}, false};
        if (!capital && !shift.empty()) return {code, shift, true};
        return {code, {}, false};
    }
    void sendKey(std::uint32_t code, bool down) override {
        text_ += down ? '+' : '-';
        text_ += static_cast<char>(code);
    }

private:
    std::string text_;
};

}  // namespace

TEST_CASE("KeyboardInput changes Shift only for a moment") {
    LetterKeyboard keyboard;
    keyboard.key('A', true);
    CHECK(keyboard.take() == "+^+a-^");
    keyboard.key('A', false);
    CHECK(keyboard.take() == "-a");
    keyboard.key(symbol::kShiftLeft, true);
    keyboard.key('A', true);
    CHECK(keyboard.take() == "+^+a");
    keyboard.key('b', true);
    CHECK(keyboard.take() == "-^+b+^");
}

TEST_CASE("KeyboardInput repeats a key, and releases only keys that are down") {
    LetterKeyboard keyboard;
    keyboard.key('A', true);
    keyboard.take();
    keyboard.key('A', true);
    CHECK(keyboard.take() == "+a");
    keyboard.key('A', false);
    keyboard.key('A', false);
    CHECK(keyboard.take() == "-a");
}

TEST_CASE("the table of the special keys gives the numbers of Windows and macOS") {
    REQUIRE(findSpecialKey(0xFFFF));
    CHECK(findSpecialKey(0xFFFF)->windows == 0x2E);
    CHECK(findSpecialKey(0xFFFF)->extended);
    CHECK(findSpecialKey(0xFF51)->mac == 0x7B);
    CHECK_FALSE(findSpecialKey('a'));
    CHECK_FALSE(findSpecialKey(0xFFFE));
}

TEST_CASE("characterOf gives the Unicode character") {
    CHECK(characterOf('a') == U'a');
    CHECK(characterOf(0xE9) == U'\u00E9');
    CHECK(characterOf(0x0101F600) == U'\U0001F600');
    CHECK(characterOf(0x20AC) == U'\u20AC');
    CHECK(characterOf(0xFF0D) == 0);
    // The symbols from before Unicode.
    CHECK(characterOf(0x07E1) == U'\u03B1');
    CHECK(characterOf(0x06C1) == U'\u0430');
    CHECK(characterOf(0x01A3) == U'\u0141');
    CHECK(characterOf(0x0100) == 0);
}
