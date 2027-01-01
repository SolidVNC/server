// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <span>
#include <stdexcept>
#include <string>

#include "printing/ipp_message.h"
#include "solidvnc/base/tcp_stream.h"

namespace solidvnc::server {

/** A program that prints on an IPP printer of this computer. */
class PrintProgram {
public:
    /** @param address  The address of the printer. */
    explicit PrintProgram(const std::string& address)
        : stream_(TcpStream::connect({"127.0.0.1", static_cast<std::uint16_t>(std::stoi(address.substr(address.rfind(':') + 1)))})) {}

    /**
     * Send a request, and wait for the answer.
     * @param text  The request with its headers.
     * @return The first line of the answer. The body of the answer then comes from stream().
     */
    std::string send(const std::string& text) {
        stream_->write(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
        std::string answer;
        while (!answer.ends_with("\r\n\r\n")) {
            std::uint8_t letter = 0;
            if (stream_->readSome(std::span(&letter, 1)) == 0) throw std::runtime_error("The printer closed the connection.");
            answer += static_cast<char>(letter);
        }
        return answer.substr(0, answer.find('\r'));
    }

    /**
     * Do an operation.
     * @param code      The number of the operation.
     * @param add       The attributes of the request.
     * @param document  The document, or an empty text.
     */
    IppMessage perform(std::uint16_t code, const std::vector<IppAttribute>& add = {}, const std::string& document = {}) {
        IppMessage request{2, 0, code, 7, {{IppTag::OperationGroup, add}}};
        const std::string body = request.bytes() + document;
        send("POST /ipp/print HTTP/1.1\r\nHost: 127.0.0.1:631\r\nContent-Type: application/ipp\r\nContent-Length: " +
             std::to_string(body.size()) + "\r\n\r\n" + body);
        return IppMessage::read(*stream_);
    }

    /**
     * Print a document.
     * @param format    The type of the document.
     * @param document  The contents.
     * @param title     The title.
     */
    IppMessage print(const std::string& format, const std::string& document, const std::string& title = "Letter") {
        return perform(2, {{"document-format", {{IppTag::MimeType, format}}}, {"job-name", {{IppTag::Name, title}}}}, document);
    }

    /**
     * Get the state of a job.
     * @param job  The number of the job.
     */
    int state(int job) { return perform(9, {{"job-id", {IppValue::integer(job)}}}).number("job-state", 0); }

    TcpStream& stream() { return *stream_; }

private:
    std::unique_ptr<TcpStream> stream_;
};

}  // namespace solidvnc::server
