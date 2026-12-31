#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
"""Make src/platform/key_characters.h from the X11 header with the key symbols.

Usage: key_characters.py KEYSYMDEF_H >src/platform/key_characters.h
"""
import re
import sys

COLUMNS = 6

HEAD = """// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The key symbols from before Unicode, for example for Greek and Cyrillic
// letters. The program tools/key_characters.py makes this file.
#pragma once

#include <cstdint>

namespace solidvnc::server {

/** A key symbol and its character. */
struct KeyCharacter {
    std::uint16_t keysym;
    std::uint16_t character;
};

/** The key symbols, in sequence. */
constexpr KeyCharacter kKeyCharacters[] = {"""


def read_symbols(path):
    """Get the characters of the symbols from 0x100 to 0xFDFF.

    path: The X11 header.
    """
    line = re.compile(r"#define XK_\w+\s+0x([0-9a-f]{4})\s+/\*[ (]U\+([0-9A-F]{4})")
    symbols = {}
    with open(path, encoding="utf-8") as file:
        for found in filter(None, map(line.match, file)):
            keysym = int(found[1], 16)
            if 0x100 <= keysym < 0xFE00:
                symbols.setdefault(keysym, int(found[2], 16))
    return sorted(symbols.items())


print(HEAD)
entries = [f"{{0x{keysym:04X}, 0x{character:04X}}}," for keysym, character in read_symbols(sys.argv[1])]
for start in range(0, len(entries), COLUMNS):
    print("    " + " ".join(entries[start:start + COLUMNS]))
print("};\n\n}  // namespace solidvnc::server")
