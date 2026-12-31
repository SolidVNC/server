// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "keyboard_input.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "key_characters.h"

namespace solidvnc::server {
namespace {

/** The keys, in the sequence of their symbols. */
constexpr SpecialKey kSpecialKeys[] = {
    {0xFE03, 0xA5, true, 0x3D},  // AltGr
    {0xFE20, 0x09, false, 0x30},  // Shift+Tab
    {0xFF08, 0x08, false, 0x33},  // Backspace
    {0xFF09, 0x09, false, 0x30},  // Tab
    {0xFF0B, 0x0C, false, 0x47},  // Clear
    {0xFF0D, 0x0D, false, 0x24},  // Return
    {0xFF13, 0x13, false, SpecialKey::kNone},  // Pause
    {0xFF14, 0x91, false, SpecialKey::kNone},  // Scroll Lock
    {0xFF1B, 0x1B, false, 0x35},  // Escape
    {0xFF50, 0x24, true, 0x73},  // Home
    {0xFF51, 0x25, true, 0x7B},  // Left
    {0xFF52, 0x26, true, 0x7E},  // Up
    {0xFF53, 0x27, true, 0x7C},  // Right
    {0xFF54, 0x28, true, 0x7D},  // Down
    {0xFF55, 0x21, true, 0x74},  // Page Up
    {0xFF56, 0x22, true, 0x79},  // Page Down
    {0xFF57, 0x23, true, 0x77},  // End
    {0xFF61, 0x2C, true, SpecialKey::kNone},  // Print Screen
    {0xFF63, 0x2D, true, 0x72},  // Insert, or Help on a Mac
    {0xFF67, 0x5D, true, 0x6E},  // Menu
    {0xFF7E, 0xA5, true, 0x3D},  // Mode switch, the same as AltGr
    {0xFF7F, 0x90, true, 0x47},  // Num Lock, or Clear on a Mac
    {0xFF8D, 0x0D, true, 0x4C},  // Number pad Enter
    {0xFF95, 0x24, false, 0x59},  // Number pad Home
    {0xFF96, 0x25, false, 0x56},  // Number pad Left
    {0xFF97, 0x26, false, 0x5B},  // Number pad Up
    {0xFF98, 0x27, false, 0x58},  // Number pad Right
    {0xFF99, 0x28, false, 0x54},  // Number pad Down
    {0xFF9A, 0x21, false, 0x5C},  // Number pad Page Up
    {0xFF9B, 0x22, false, 0x55},  // Number pad Page Down
    {0xFF9C, 0x23, false, 0x53},  // Number pad End
    {0xFF9D, 0x0C, false, 0x57},  // Number pad 5 without Num Lock
    {0xFF9E, 0x2D, false, 0x52},  // Number pad Insert
    {0xFF9F, 0x2E, false, 0x41},  // Number pad Delete
    {0xFFAA, 0x6A, false, 0x43},  // Number pad *
    {0xFFAB, 0x6B, false, 0x45},  // Number pad +
    {0xFFAC, 0x6C, false, 0x41},  // Number pad separator
    {0xFFAD, 0x6D, false, 0x4E},  // Number pad -
    {0xFFAE, 0x6E, false, 0x41},  // Number pad decimal point
    {0xFFAF, 0x6F, true, 0x4B},  // Number pad /
    {0xFFB0, 0x60, false, 0x52},  // Number pad 0
    {0xFFB1, 0x61, false, 0x53},  // Number pad 1
    {0xFFB2, 0x62, false, 0x54},  // Number pad 2
    {0xFFB3, 0x63, false, 0x55},  // Number pad 3
    {0xFFB4, 0x64, false, 0x56},  // Number pad 4
    {0xFFB5, 0x65, false, 0x57},  // Number pad 5
    {0xFFB6, 0x66, false, 0x58},  // Number pad 6
    {0xFFB7, 0x67, false, 0x59},  // Number pad 7
    {0xFFB8, 0x68, false, 0x5B},  // Number pad 8
    {0xFFB9, 0x69, false, 0x5C},  // Number pad 9
    {0xFFBE, 0x70, false, 0x7A},  // F1
    {0xFFBF, 0x71, false, 0x78},  // F2
    {0xFFC0, 0x72, false, 0x63},  // F3
    {0xFFC1, 0x73, false, 0x76},  // F4
    {0xFFC2, 0x74, false, 0x60},  // F5
    {0xFFC3, 0x75, false, 0x61},  // F6
    {0xFFC4, 0x76, false, 0x62},  // F7
    {0xFFC5, 0x77, false, 0x64},  // F8
    {0xFFC6, 0x78, false, 0x65},  // F9
    {0xFFC7, 0x79, false, 0x6D},  // F10
    {0xFFC8, 0x7A, false, 0x67},  // F11
    {0xFFC9, 0x7B, false, 0x6F},  // F12
    {0xFFCA, 0x7C, false, 0x69},  // F13
    {0xFFCB, 0x7D, false, 0x6B},  // F14
    {0xFFCC, 0x7E, false, 0x71},  // F15
    {0xFFCD, 0x7F, false, 0x6A},  // F16
    {0xFFCE, 0x80, false, 0x40},  // F17
    {0xFFCF, 0x81, false, 0x4F},  // F18
    {0xFFD0, 0x82, false, 0x50},  // F19
    {0xFFD1, 0x83, false, 0x5A},  // F20
    {0xFFD2, 0x84, false, SpecialKey::kNone},  // F21
    {0xFFD3, 0x85, false, SpecialKey::kNone},  // F22
    {0xFFD4, 0x86, false, SpecialKey::kNone},  // F23
    {0xFFD5, 0x87, false, SpecialKey::kNone},  // F24
    {0xFFE1, 0xA0, false, 0x38},  // Left Shift
    {0xFFE2, 0xA1, false, 0x3C},  // Right Shift
    {0xFFE3, 0xA2, false, 0x3B},  // Left Ctrl
    {0xFFE4, 0xA3, true, 0x3E},  // Right Ctrl
    {0xFFE5, 0x14, false, 0x39},  // Caps Lock
    {0xFFE7, 0x5B, true, 0x37},  // Left Meta, or Command on a Mac
    {0xFFE8, 0x5C, true, 0x36},  // Right Meta
    {0xFFE9, 0xA4, false, 0x3A},  // Left Alt, or Option on a Mac
    {0xFFEA, 0xA5, true, 0x3D},  // Right Alt
    {0xFFEB, 0x5B, true, 0x37},  // Left Windows key, or Command on a Mac
    {0xFFEC, 0x5C, true, 0x36},  // Right Windows key
    {0xFFFF, 0x2E, true, 0x75},  // Delete
};
static_assert(std::is_sorted(std::begin(kSpecialKeys), std::end(kSpecialKeys),
                             [](const SpecialKey& a, const SpecialKey& b) { return a.keysym < b.keysym; }));

static_assert(std::ranges::is_sorted(kKeyCharacters, {}, &KeyCharacter::keysym));

}  // namespace

const SpecialKey* findSpecialKey(std::uint32_t keysym) {
    const auto found = std::lower_bound(std::begin(kSpecialKeys), std::end(kSpecialKeys), keysym,
                                        [](const SpecialKey& key, std::uint32_t value) { return key.keysym < value; });
    return found != std::end(kSpecialKeys) && found->keysym == keysym ? found : nullptr;
}

char32_t characterOf(std::uint32_t keysym) {
    if (keysym >= 0x20 && keysym <= 0xFF) return keysym;
    if (keysym >= 0x01000020 && keysym <= 0x0110FFFF) return keysym - 0x01000000;
    const auto found = std::ranges::lower_bound(kKeyCharacters, keysym, {}, &KeyCharacter::keysym);
    return found != std::end(kKeyCharacters) && found->keysym == keysym ? found->character : 0;
}

void KeyboardInput::key(std::uint32_t keysym, bool down) {
    const auto pressed = pressed_.find(keysym);
    if (!down) {
        // Release the same key, also if the state of Shift changed after the press.
        if (pressed == pressed_.end()) return;
        const std::uint32_t code = pressed->second;
        pressed_.erase(pressed);
        sendKey(code, false);
    } else if (pressed != pressed_.end()) {
        sendKey(pressed->second, true);
    } else {
        const Stroke stroke = find(keysym);
        for (const std::uint32_t code : stroke.modifiers) sendKey(code, !stroke.release);
        sendKey(stroke.code, true);
        for (const std::uint32_t code : stroke.modifiers) sendKey(code, stroke.release);
        pressed_[keysym] = stroke.code;
    }
    finishStroke();
}

std::vector<std::uint32_t> KeyboardInput::held(std::initializer_list<std::uint32_t> keysyms) const {
    std::vector<std::uint32_t> codes;
    for (const std::uint32_t keysym : keysyms) {
        if (const auto found = pressed_.find(keysym); found != pressed_.end()) codes.push_back(found->second);
    }
    return codes;
}

}  // namespace solidvnc::server
