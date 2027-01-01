// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "router/http.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cctype>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

#include "solidvnc/base/tcp_stream.h"

namespace solidvnc::server {
namespace {

using namespace std::chrono_literals;
constexpr auto kTimeout = 5s;
constexpr std::size_t kMaxLength = 256 * 1024;  ///< The limit protects the memory.

/**
 * Read a number.
 * @param text  The text. It can have more characters after the number.
 * @param base  The base of the number.
 * @throws std::invalid_argument  There is no number.
 */
std::size_t toNumber(std::string_view text, int base = 10) {
    std::size_t number = 0;
    if (std::from_chars(text.data(), text.data() + text.size(), number, base).ec != std::errc{}) {
        throw std::invalid_argument("The router sent a wrong number.");
    }
    return number;
}

/** Ends a connection when the time is over, or when the program must stop. */
class Guard {
public:
    /**
     * Start the clock.
     * @param stream  The connection. It must exist longer than this object.
     * @param stop    True to end the connection now.
     */
    Guard(Stream& stream, const std::atomic<bool>& stop)
        : thread_([this, &stream, &stop] {
              const auto end = std::chrono::steady_clock::now() + kTimeout;
              std::unique_lock lock(mutex_);
              while (!done_ && !stop && std::chrono::steady_clock::now() < end) changed_.wait_for(lock, 100ms);
              if (!done_) stream.shutdown();
          }) {}

    ~Guard() {
        {
            const std::scoped_lock lock(mutex_);
            done_ = true;
        }
        changed_.notify_all();
        thread_.join();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool done_ = false;
    std::thread thread_;
};

/**
 * Find a header.
 * @param head  The header lines.
 * @param name  The name, in small letters.
 * @return The value, or nothing.
 */
std::optional<std::string> findHeader(std::string head, const std::string& name) {
    std::ranges::transform(head, head.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::size_t at = head.find("\r\n" + name + ":");
    if (at == head.npos) return std::nullopt;
    at = head.find_first_not_of(" \t", at + name.size() + 3);
    return at == head.npos ? std::string() : head.substr(at, head.find("\r\n", at) - at);
}

/**
 * Get the contents from the "chunked" form.
 * @param data  All data after the header.
 * @return The contents, or nothing if the end is missing.
 */
std::optional<std::string> joinChunks(const std::string& data) {
    std::string result;
    for (std::size_t at = 0;;) {
        const std::size_t line = data.find("\r\n", at);
        if (line == data.npos) return std::nullopt;
        const std::size_t size = toNumber(std::string_view(data).substr(at, line - at), 16);
        if (size == 0) return result;
        if (size > data.size() || line + 2 + size + 2 > data.size()) return std::nullopt;
        result.append(data, line + 2, size);
        at = line + 2 + size + 2;
    }
}

/**
 * Get the contents of an answer.
 * @param head   The header lines.
 * @param data   All data after the header.
 * @param ended  The router closed the connection.
 * @return The contents, or nothing if the answer is not complete.
 */
std::optional<std::string> findBody(const std::string& head, const std::string& data, bool ended) {
    if (findHeader(head, "transfer-encoding") == "chunked") return joinChunks(data);
    if (const auto length = findHeader(head, "content-length")) {
        const std::size_t size = toNumber(*length);
        return data.size() >= size ? std::optional(data.substr(0, size)) : std::nullopt;
    }
    return ended ? std::optional(data) : std::nullopt;
}

}  // namespace

Url Url::parse(std::string_view text) {
    constexpr std::string_view kScheme = "http://";
    if (!text.starts_with(kScheme)) throw std::invalid_argument("The address of the router is wrong.");
    text.remove_prefix(kScheme.size());
    const std::string_view host = text.substr(0, text.find('/'));
    const std::size_t colon = host.find(':');
    Url url;
    url.host = {std::string(host.substr(0, colon)), 80};
    if (colon != host.npos) url.host.port = static_cast<std::uint16_t>(toNumber(host.substr(colon + 1)));
    if (host.size() < text.size()) url.path = text.substr(host.size());
    // The path goes into the request, thus it must stay on one line.
    const bool numeric = url.host.host.find_first_not_of("0123456789.") == std::string::npos;
    const bool oneWord = std::ranges::all_of(url.path, [](unsigned char c) { return c > ' ' && c < 127; });
    if (!numeric || !oneWord) throw std::invalid_argument("The address of the router is wrong.");
    return url;
}

Url Url::resolve(std::string_view link) const {
    if (link.starts_with("http://")) return parse(link);
    const std::string base = "http://" + host.host + ":" + std::to_string(host.port);
    return parse(base + (link.starts_with("/") ? "" : path.substr(0, path.rfind('/') + 1)) + std::string(link));
}

HttpAnswer httpRequest(const Url& url, const std::string& headers, const std::string& body, const std::atomic<bool>& stop) {
    const auto stream = TcpStream::connect(url.host, kTimeout, &stop);
    const Guard guard(*stream, stop);
    const std::string request = (body.empty() ? "GET " : "POST ") + url.path + " HTTP/1.1\r\nHost: " + url.host.host + ":" +
                                std::to_string(url.host.port) + "\r\nConnection: close\r\n" + headers +
                                (body.empty() ? "" : "Content-Length: " + std::to_string(body.size()) + "\r\n") + "\r\n" + body;
    stream->write({reinterpret_cast<const std::uint8_t*>(request.data()), request.size()});
    std::string received;
    for (bool ended = false;;) {
        const std::size_t end = received.find("\r\n\r\n");
        if (end != received.npos) {
            const std::string head = received.substr(0, end + 2);
            if (auto contents = findBody(head, received.substr(end + 4), ended)) {
                const std::size_t space = head.find(' ');
                return {static_cast<int>(toNumber(std::string_view(head).substr(space == head.npos ? 0 : space + 1))), std::move(*contents)};
            }
        }
        if (ended || received.size() > kMaxLength) throw std::runtime_error("The answer of the router is not complete.");
        std::uint8_t buffer[4096];
        const std::size_t length = stream->readSome(buffer);
        received.append(reinterpret_cast<const char*>(buffer), length);
        ended = length == 0;
    }
}

}  // namespace solidvnc::server
