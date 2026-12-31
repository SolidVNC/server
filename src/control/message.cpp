// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "control/message.h"

#include <span>

namespace solidvnc::server {
namespace {

constexpr std::string_view kSeparator = " = ";

/**
 * Add a text without its control characters.
 * @param result  Gets the text.
 * @param text    The text.
 */
void addLineText(std::string& result, std::string_view text) {
    for (const char character : text) {
        const auto code = static_cast<unsigned char>(character);
        result += code < 0x20 || code == 0x7F ? ' ' : character;
    }
}

}  // namespace

std::string ControlMessage::value(std::string_view name) const {
    for (const auto& [key, text] : values) {
        if (key == name) return text;
    }
    return {};
}

std::vector<std::string> ControlMessage::all(std::string_view name) const {
    std::vector<std::string> result;
    for (const auto& [key, text] : values) {
        if (key == name) result.push_back(text);
    }
    return result;
}

std::string formatControl(const ControlMessage& message) {
    std::string result = message.type + "\n";
    for (const auto& [name, value] : message.values) {
        result += name;
        result += kSeparator;
        addLineText(result, value);
        result += '\n';
    }
    return result + "\n";
}

std::optional<std::string> ControlReader::readLine() {
    std::size_t searched = 0;
    for (;;) {
        const std::size_t end = received_.find('\n', searched);
        if (end != received_.npos) {
            std::string line = received_.substr(0, end);
            received_.erase(0, end + 1);
            return line;
        }
        if (received_.size() > kMaxLength) return std::nullopt;
        searched = received_.size();
        std::uint8_t data[4096];
        const std::size_t count = stream_.readSome(data);
        if (count == 0) return std::nullopt;
        received_.append(reinterpret_cast<const char*>(data), count);
    }
}

std::optional<ControlMessage> ControlReader::receive() {
    auto line = readLine();
    if (!line || line->empty()) return std::nullopt;
    ControlMessage message{std::move(*line), {}};
    std::size_t length = 0;
    while ((line = readLine())) {
        if (line->empty()) return message;
        length += line->size();
        const std::size_t separator = line->find(kSeparator);
        if (separator == line->npos || length > kMaxLength) return std::nullopt;
        message.values.emplace_back(line->substr(0, separator), line->substr(separator + kSeparator.size()));
    }
    return std::nullopt;
}

void sendControl(Stream& stream, const ControlMessage& message) {
    const std::string text = formatControl(message);
    stream.write(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

}  // namespace solidvnc::server
