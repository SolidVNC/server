// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <atomic>
#include <string>
#include <string_view>

#include "solidvnc/base/endpoint.h"

namespace solidvnc::server {

/** The address of a page on a router. */
struct Url {
    Endpoint host;
    std::string path = "/";

    /**
     * Read an address.
     * @param text  The address, which starts with "http://". The host must be a numeric IPv4 address.
     * @throws std::invalid_argument  The text is not such an address.
     */
    static Url parse(std::string_view text);

    /**
     * Get the address that a link on this page has.
     * @param link  A full address, or only a path.
     */
    Url resolve(std::string_view link) const;
};

/** The answer of a web server. */
struct HttpAnswer {
    int status = 0;
    std::string body;
};

/**
 * Send one request to a router, and read the answer. A slow router cannot stop the program.
 * @param url      The address.
 * @param headers  More header lines. Each one has "\r\n" at its end.
 * @param body     The data to send. If it is empty, the function only gets the page.
 * @param stop     A different thread sets this value to true to end the wait.
 * @throws std::runtime_error  The router did not answer in 5 seconds, or its answer is wrong.
 */
HttpAnswer httpRequest(const Url& url, const std::string& headers, const std::string& body, const std::atomic<bool>& stop);

}  // namespace solidvnc::server
