// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "ipp_message.h"

#include <stdexcept>

namespace solidvnc::server {
namespace {

constexpr std::size_t kMaxMessage = 256 * 1024;
constexpr int kMaxDepth = 8;  ///< The collections in a collection.

/** Adds big-endian values to a text. */
class Writer {
public:
    /**
     * Add a number.
     * @param value  The number.
     * @param bytes  Its length.
     */
    void number(std::uint32_t value, int bytes) {
        for (int shift = (bytes - 1) * 8; shift >= 0; shift -= 8) text_ += static_cast<char>(value >> shift & 0xFF);
    }

    /**
     * Add a tag, a name and a value.
     * @param tag   The tag.
     * @param name  The name. It is empty for the second value of an attribute.
     * @param data  The value.
     */
    void value(IppTag tag, std::string_view name, std::string_view data) {
        if (name.size() > 0x7FFF || data.size() > 0x7FFF) throw std::runtime_error("A printer value is too long.");
        number(static_cast<std::uint32_t>(tag), 1);
        for (const std::string_view part : {name, data}) {
            number(static_cast<std::uint32_t>(part.size()), 2);
            text_ += part;
        }
    }

    /**
     * Add the values of an attribute.
     * @param name    The name.
     * @param values  The values.
     */
    void values(std::string_view name, const std::vector<IppValue>& values) {
        for (const IppValue& item : values) {
            value(item.tag, name, item.data);
            name = {};
            if (item.tag != IppTag::Collection) continue;
            for (const IppAttribute& member : item.members) {
                value(IppTag::MemberName, {}, member.name);
                this->values({}, member.values);
            }
            value(IppTag::EndCollection, {}, {});
        }
    }

    std::string take() { return std::move(text_); }

private:
    std::string text_;
};

/** Reads big-endian values. It never reads more than the message. */
class Reader {
public:
    /** @param in  The source. */
    explicit Reader(InputStream& in) : in_(in) {}

    /**
     * Read bytes.
     * @param count  The number of bytes.
     */
    std::string bytes(std::size_t count) {
        if ((total_ += count) > kMaxMessage) fail();
        std::string result(count, '\0');
        for (std::size_t done = 0; done < count;) {
            const std::size_t part = in_.readSome({reinterpret_cast<std::uint8_t*>(result.data()) + done, count - done});
            if (part == 0) fail();
            done += part;
        }
        return result;
    }

    /**
     * Read a number.
     * @param count  Its length in bytes.
     */
    std::uint32_t number(std::size_t count) {
        std::uint32_t result = 0;
        for (const char byte : bytes(count)) result = result << 8 | static_cast<std::uint8_t>(byte);
        return result;
    }

    /** Read a length and a text. */
    std::string text() { return bytes(number(2)); }

    /**
     * Read the values of a collection up to its end.
     * @param depth  The number of collections around this one.
     */
    std::vector<IppAttribute> members(int depth) {
        if (depth > kMaxDepth) fail();
        std::vector<IppAttribute> result;
        for (;;) {
            const auto tag = static_cast<IppTag>(number(1));
            text();  // The name is always empty here.
            std::string data = text();
            if (tag == IppTag::EndCollection) return result;
            if (tag == IppTag::MemberName) {
                result.push_back({std::move(data), {}});
            } else {
                if (result.empty()) fail();
                result.back().values.push_back(value(tag, std::move(data), depth));
            }
        }
    }

    /**
     * Complete a value.
     * @param tag    The type.
     * @param data   The bytes.
     * @param depth  The number of collections around it.
     */
    IppValue value(IppTag tag, std::string data, int depth) {
        IppValue result{tag, std::move(data)};
        if (tag == IppTag::Collection) result.members = members(depth + 1);
        return result;
    }

    /** @throws std::runtime_error  Always. */
    [[noreturn]] static void fail() { throw std::runtime_error("The print request is not correct."); }

private:
    InputStream& in_;
    std::size_t total_ = 0;
};

}  // namespace

IppValue IppValue::integer(std::int32_t number, IppTag tag) {
    Writer writer;
    writer.number(static_cast<std::uint32_t>(number), 4);
    return {tag, writer.take()};
}

IppValue IppValue::range(std::int32_t first, std::int32_t last) {
    return {IppTag::Range, integer(first).data + integer(last).data};
}

IppValue IppValue::resolution(std::int32_t dpi) {
    constexpr char kDotsPerInch = 3;
    return {IppTag::Resolution, integer(dpi).data + integer(dpi).data + kDotsPerInch};
}

std::optional<std::int32_t> IppValue::number() const {
    if ((tag != IppTag::Integer && tag != IppTag::Enum) || data.size() != 4) return std::nullopt;
    std::uint32_t result = 0;
    for (const char byte : data) result = result << 8 | static_cast<std::uint8_t>(byte);
    return static_cast<std::int32_t>(result);
}

void IppGroup::add(std::string name, IppTag type, const std::vector<std::string>& texts) {
    std::vector<IppValue> values;
    for (const std::string& text : texts) values.push_back({type, text});
    add(std::move(name), std::move(values));
}

IppMessage IppMessage::read(InputStream& in) {
    Reader reader(in);
    IppMessage message;
    message.major = static_cast<std::uint8_t>(reader.number(1));
    message.minor = static_cast<std::uint8_t>(reader.number(1));
    message.code = static_cast<std::uint16_t>(reader.number(2));
    message.id = reader.number(4);
    for (;;) {
        const auto tag = static_cast<IppTag>(reader.number(1));
        if (tag == IppTag::End) return message;
        // All numbers below 0x10 start a group.
        if (static_cast<std::uint8_t>(tag) < 0x10) {
            message.groups.push_back({tag});
            continue;
        }
        if (message.groups.empty()) Reader::fail();
        auto& attributes = message.groups.back().attributes;
        std::string name = reader.text();
        std::string data = reader.text();
        if (!name.empty()) attributes.push_back({std::move(name), {}});
        if (attributes.empty()) Reader::fail();
        attributes.back().values.push_back(reader.value(tag, std::move(data), 0));
    }
}

std::string IppMessage::bytes() const {
    Writer writer;
    writer.number(major, 1);
    writer.number(minor, 1);
    writer.number(code, 2);
    writer.number(id, 4);
    for (const IppGroup& group : groups) {
        writer.number(static_cast<std::uint32_t>(group.tag), 1);
        for (const IppAttribute& attribute : group.attributes) writer.values(attribute.name, attribute.values);
    }
    writer.number(static_cast<std::uint32_t>(IppTag::End), 1);
    return writer.take();
}

const IppAttribute* IppMessage::find(std::string_view name) const {
    for (const IppGroup& group : groups) {
        for (const IppAttribute& attribute : group.attributes) {
            if (attribute.name == name && !attribute.values.empty()) return &attribute;
        }
    }
    return nullptr;
}

std::string IppMessage::text(std::string_view name) const {
    const IppAttribute* attribute = find(name);
    return attribute ? attribute->values.front().data : std::string();
}

std::int32_t IppMessage::number(std::string_view name, std::int32_t fallback) const {
    const IppAttribute* attribute = find(name);
    return attribute ? attribute->values.front().number().value_or(fallback) : fallback;
}

}  // namespace solidvnc::server
