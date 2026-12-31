// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The parts of the keyboard input that are the same for all systems.
#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "solidvnc/server/platform.h"

namespace solidvnc::server {

/** The X11 key symbols that the program uses by name. */
namespace symbol {
constexpr std::uint32_t kAltGr = 0xFE03;
constexpr std::uint32_t kModeSwitch = 0xFF7E;
constexpr std::uint32_t kShiftLeft = 0xFFE1;
constexpr std::uint32_t kShiftRight = 0xFFE2;
constexpr std::uint32_t kControlLeft = 0xFFE3;
constexpr std::uint32_t kControlRight = 0xFFE4;
constexpr std::uint32_t kAltLeft = 0xFFE9;
constexpr std::uint32_t kAltRight = 0xFFEA;
}  // namespace symbol

/** A key that has no character, with its numbers in Windows and macOS. */
struct SpecialKey {
    static constexpr std::uint8_t kNone = 0xFF;  ///< The system does not have this key.

    std::uint32_t keysym;
    std::uint8_t windows;  ///< The virtual key.
    bool extended;         ///< Windows must know that this is not a key of the number pad.
    std::uint8_t mac;      ///< The virtual key.
};

/**
 * Find a key that has no character.
 * @param keysym  The X11 key symbol.
 * @return The key, or null if the symbol is a character or not known.
 */
const SpecialKey* findSpecialKey(std::uint32_t keysym);

/**
 * Get the Unicode character of a key symbol.
 * @param keysym  The X11 key symbol.
 * @return The character, or 0 if there is none.
 */
char32_t characterOf(std::uint32_t keysym);

/**
 * An input method that uses a keyboard with numbered keys.
 *
 * A client sends characters, but a system wants keys. A character can need a
 * different state of Shift than the client has. Then this class changes the
 * modifier keys for a moment. A derived class knows the keyboard layout.
 */
class KeyboardInput : public InputSender {
public:
    using InputSender::InputSender;

    void key(std::uint32_t keysym, bool down) final;

protected:
    /** How to type one key symbol. */
    struct Stroke {
        std::uint32_t code = 0;                ///< The number of the key, for the derived class.
        std::vector<std::uint32_t> modifiers;  ///< The modifier keys to change for a moment.
        bool release = false;                  ///< Release the modifier keys, and do not press them.
    };

    /**
     * Find the key for a symbol.
     * @param keysym  The X11 key symbol.
     */
    virtual Stroke find(std::uint32_t keysym) = 0;

    /**
     * Press or release a key.
     * @param code  The number of the key.
     * @param down  True to press the key.
     */
    virtual void sendKey(std::uint32_t code, bool down) = 0;

    /** All events of one stroke are complete. */
    virtual void finishStroke() {}

    /**
     * Get the numbers of the keys that the client holds.
     * @param keysyms  The key symbols to look for.
     */
    std::vector<std::uint32_t> held(std::initializer_list<std::uint32_t> keysyms) const;

private:
    std::map<std::uint32_t, std::uint32_t> pressed_;  ///< The symbols that are down, and their keys.
};

}  // namespace solidvnc::server
