// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the messages of the settings window, and for the settings in
// them. A program of each user of the computer can send these messages.
#include <cstdlib>

#include "control/message.h"
#include "service/access_list.h"
#include "service/settings.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc::server;

/** Read all messages, and use their values as settings. */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    solidvnc::ReplayStream stream(std::vector<std::uint8_t>(data, data + size));
    ControlReader reader(stream);
    ServerSettings settings;
    while (const auto message = reader.receive()) {
        for (const auto& [name, value] : message->values) {
            try {
                setSetting(settings, name, value);
            } catch (const SettingError&) {
                // Most of the values are not correct.
            }
        }
    }
    // The server must be able to read its own file again.
    if (parseSettings(formatSettings(settings)) != settings) std::abort();
    return 0;
}
