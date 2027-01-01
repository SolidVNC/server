// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "helper_channel.h"

#include "solidvnc/base/error.h"
#include "solidvnc/server/platform.h"

namespace solidvnc::server {

std::uint32_t Frame::u32() {
    const auto bytes = take(4);
    return std::uint32_t{bytes[0]} << 24 | std::uint32_t{bytes[1]} << 16 | std::uint32_t{bytes[2]} << 8 | bytes[3];
}

std::uint64_t Frame::u64() {
    const std::uint64_t high = u32();
    return high << 32 | u32();
}

std::string Frame::text(std::size_t length) {
    const auto bytes = take(length);
    return {bytes.begin(), bytes.end()};
}

std::span<const std::uint8_t> Frame::take(std::size_t count) {
    if (count > left()) throw ProtocolError("A message between the service and the helper is too short.");
    const std::span<const std::uint8_t> bytes(data_.data() + position_, count);
    position_ += count;
    return bytes;
}

void Channel::send(Message type, const ByteWriter& contents, std::span<const std::uint8_t> pixels) {
    ByteWriter message;
    message.u8(static_cast<std::uint8_t>(type))
        .u32(static_cast<std::uint32_t>(contents.size() + pixels.size()))
        .bytes(contents.data());
    const std::scoped_lock lock(mutex_);
    try {
        stream_->write(message.data());
        if (!pixels.empty()) stream_->write(pixels);
    } catch (const std::exception&) {
        stream_->shutdown();
    }
}

std::optional<Frame> Channel::receive() {
    try {
        const auto type = static_cast<Message>(reader_.u8());
        const std::uint32_t length = reader_.u32();
        if (length > kMaxLength) return std::nullopt;
        std::vector<std::uint8_t> data(length);
        reader_.read(data);
        return Frame(type, std::move(data));
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

Outcome outcomeOfException(std::string& cause) {
    try {
        throw;
    } catch (const NotAvailable& error) {
        cause = error.what();
        return Outcome::NotAvailable;
    } catch (const NotPermitted& error) {
        cause = error.what();
        return Outcome::NotPermitted;
    } catch (const std::exception& error) {
        cause = error.what();
        return Outcome::Failed;
    }
}

void throwOutcome(Outcome outcome, const std::string& cause) {
    switch (outcome) {
        case Outcome::Yes:
        case Outcome::No: return;
        case Outcome::NotAvailable: throw NotAvailable(cause);
        case Outcome::NotPermitted: throw NotPermitted(cause);
        default: throw std::runtime_error(cause);
    }
}

}  // namespace solidvnc::server
