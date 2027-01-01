// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// A fuzz test for the requests to the virtual printer. All programs of the
// computer can send them.
#include <array>
#include <cstdlib>

#include "printing/ipp_message.h"
#include "printing/local_http.h"
#include "solidvnc/base/recording.h"

using namespace solidvnc::server;

/** Read all requests of a connection. */
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    solidvnc::ReplayStream stream(std::vector<std::uint8_t>(data, data + size));
    LocalHttp http(stream);
    try {
        for (LocalHttp::Request request; http.next(request);) {
            const IppMessage message = IppMessage::read(http.body());
            static_cast<void>(message.text("job-name"));
            static_cast<void>(message.number("copies", 1));
            // The message must be the same after it is written and read again.
            const std::string bytes = message.bytes();
            solidvnc::ReplayStream copy(std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
            if (IppMessage::read(copy).bytes() != bytes) std::abort();
            std::array<std::uint8_t, 4096> document;
            while (http.body().readSome(document) != 0) {
            }
            http.answer("200 OK", "application/ipp", bytes);
        }
    } catch (const std::runtime_error&) {
        // Most of the data is not correct.
    }
    return 0;
}
