// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The small part of HTTP/1.1 that the print systems use.
#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>

#include "solidvnc/base/byte_reader.h"
#include "solidvnc/base/stream.h"

namespace solidvnc::server {

/** Reads the requests of one connection, and answers them. */
class LocalHttp {
public:
    /** @param stream  The connection. It must exist longer than this object. */
    explicit LocalHttp(Stream& stream) : stream_(stream), reader_(stream) {}

    /** The start of a request. */
    struct Request {
        std::string method;
        std::string path;
        std::map<std::string, std::string> headers;  ///< The names have only small letters.

        /**
         * Get a header.
         * @param name  The name in small letters.
         * @return The value, or an empty text.
         */
        std::string header(const std::string& name) const;
    };

    /**
     * Wait for the next request. Before this call, read the full body of the request before.
     * @param request  Gets the request.
     * @return False if the client closed the connection.
     * @throws std::exception  The request is not correct.
     */
    bool next(Request& request);

    /** The body of the current request. Its end is the end of the stream. */
    InputStream& body() { return body_; }

    /**
     * Send an answer.
     * @param status  The status with its text, for example "200 OK".
     * @param type    The type of the contents, or an empty text.
     * @param text    The contents.
     */
    void answer(std::string_view status, std::string_view type, std::string_view text);

private:
    /** Read one line without its end. */
    std::string line();

    /**
     * Send a text.
     * @param text  The text.
     */
    void send(std::string_view text);

    /** Gives only the bytes of the current body. */
    class Body final : public InputStream {
    public:
        /** @param http  The connection. */
        explicit Body(LocalHttp& http) : http_(http) {}

        /**
         * Start with the body of a request.
         * @param request  The request.
         */
        void start(const Request& request);

        std::size_t readSome(std::span<std::uint8_t> out) override;

    private:
        LocalHttp& http_;
        bool chunked_ = false;
        bool first_ = true;            ///< No chunk came before.
        bool waits_ = false;           ///< The client waits for "100 Continue".
        bool ended_ = true;
        std::uint64_t remaining_ = 0;  ///< The bytes of the body, or of the current chunk.
    };

    Stream& stream_;
    ByteReader reader_;
    Body body_{*this};
};

}  // namespace solidvnc::server
