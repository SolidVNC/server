// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the messages of a helper. The service has more rights than
// the helper, which operates with the account of a user.
#include "service/helper_platform.h"
#include "solidvnc/base/recording.h"
#include "solidvnc/files/file_exchange.h"

using namespace solidvnc::server;

/** Give the data to the service as the messages of a helper. */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    HelperPlatform platform(false, [](const std::string&) {});
    const auto capture = std::move(platform.captures().front());
    const auto clipboard = platform.clipboard();
    const auto pointer = platform.pointerWatch();
    const auto sound = platform.soundCapture();
    /** Ignores the changes of the transfers. */
    struct Listener final : solidvnc::FileExchangeListener {
        void onTransfersChanged() override {}
    } listener;
    solidvnc::FileExchange files(platform.fileDesk(), listener);
    platform.attach(std::make_unique<solidvnc::ReplayStream>(std::vector<std::uint8_t>(data, data + size)), "alice");
    Image picture;
    try {
        // Without an answer, this waits for the end of the data.
        for (;;) capture->grab(picture, std::chrono::milliseconds(0));
    } catch (const std::exception&) {
        // The helper is gone.
    }
    return 0;
}
