// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "local_http.h"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <utility>

#include "service/text.h"
#include "solidvnc/base/error.h"

namespace solidvnc::server {
namespace {

constexpr std::size_t kMaxLine = 8192;
constexpr int kMaxHeaders = 100;

/**
 * Read a length.
 * @param text  The digits.
 * @param base  10 or 16.
 */
std::uint64_t parseLength(std::string_view text, int base) {
    std::uint64_t result = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), result, base);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) {
        throw std::runtime_error("The length of the print request is not correct.");
    }
    return result;
}

}  // namespace

std::string LocalHttp::Request::header(const std::string& name) const {
    const auto found = headers.find(name);
    return found == headers.end() ? std::string() : found->second;
}

std::string LocalHttp::line() {
    std::string result;
    for (;;) {
        const char next = static_cast<char>(reader_.u8());
        if (next == '\n') break;
        if (result.size() >= kMaxLine) throw std::runtime_error("The print request has a line that is too long.");
        result += next;
    }
    if (result.ends_with('\r')) result.pop_back();
    return result;
}

void LocalHttp::send(std::string_view text) {
    stream_.write({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}

bool LocalHttp::next(Request& request) {
    std::string first;
    try {
        first = line();
    } catch (const NetworkError&) {
        return false;
    }
    const auto parts = split(first, " ");
    if (parts.size() != 3 || !parts[2].starts_with("HTTP/1.")) throw std::runtime_error("The print request is not HTTP.");
    request = {std::string(parts[0]), std::string(parts[1]), {}};
    for (std::string text = line(); !text.empty(); text = line()) {
        const auto colon = text.find(':');
        if (colon == text.npos || request.headers.size() >= kMaxHeaders) throw std::runtime_error("The print request has an incorrect header.");
        request.headers[lowerCase(std::string_view(text).substr(0, colon))] = trim(std::string_view(text).substr(colon + 1));
    }
    body_.start(request);
    return true;
}

void LocalHttp::answer(std::string_view status, std::string_view type, std::string_view text) {
    std::string result = "HTTP/1.1 " + std::string(status) + "\r\nContent-Length: " + std::to_string(text.size()) + "\r\n";
    if (!type.empty()) result += "Content-Type: " + std::string(type) + "\r\n";
    send(result + "\r\n" + std::string(text));
}

void LocalHttp::Body::start(const Request& request) {
    chunked_ = lowerCase(request.header("transfer-encoding")) == "chunked";
    const std::string length = request.header("content-length");
    remaining_ = chunked_ || length.empty() ? 0 : parseLength(length, 10);
    ended_ = !chunked_ && remaining_ == 0;
    first_ = true;
    waits_ = lowerCase(request.header("expect")) == "100-continue";
}

std::size_t LocalHttp::Body::readSome(std::span<std::uint8_t> out) {
    if (ended_) return 0;
    if (std::exchange(waits_, false)) http_.send("HTTP/1.1 100 Continue\r\n\r\n");
    if (chunked_ && remaining_ == 0) {
        if (!std::exchange(first_, false)) http_.line();
        const std::string size = http_.line();
        remaining_ = parseLength(trim(std::string_view(size).substr(0, size.find(';'))), 16);
        if (remaining_ == 0) {
            while (!http_.line().empty()) {
            }
            ended_ = true;
            return 0;
        }
    }
    const auto part = http_.reader_.takeSome(static_cast<std::size_t>(std::min<std::uint64_t>(out.size(), remaining_)));
    std::ranges::copy(part, out.begin());
    remaining_ -= part.size();
    if (!chunked_ && remaining_ == 0) ended_ = true;
    return part.size();
}

}  // namespace solidvnc::server
