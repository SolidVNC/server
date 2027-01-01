// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The messages of the Internet Printing Protocol (RFC 8010).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "solidvnc/base/stream.h"

namespace solidvnc::server {

/** The types of the values, and the starts of the groups. */
enum class IppTag : std::uint8_t {
    OperationGroup = 0x01,
    JobGroup = 0x02,
    End = 0x03,
    PrinterGroup = 0x04,
    Unsupported = 0x10,
    Integer = 0x21,
    Boolean = 0x22,
    Enum = 0x23,
    Resolution = 0x32,
    Range = 0x33,
    Collection = 0x34,
    EndCollection = 0x37,
    Text = 0x41,
    Name = 0x42,
    Keyword = 0x44,
    Uri = 0x45,
    Charset = 0x47,
    Language = 0x48,
    MimeType = 0x49,
    MemberName = 0x4A,
};

struct IppAttribute;

/** One value. */
struct IppValue {
    /**
     * Make a value.
     * @param type      The type.
     * @param bytes     The bytes in the message.
     * @param contents  The members of a collection.
     */
    IppValue(IppTag type, std::string bytes);
    IppValue(IppTag type, std::string bytes, std::vector<IppAttribute> contents);

    IppTag tag;
    std::string data;
    std::vector<IppAttribute> members;

    /**
     * Make a number.
     * @param number  The number.
     * @param tag     Integer or Enum.
     */
    static IppValue integer(std::int32_t number, IppTag tag = IppTag::Integer);

    /** @param value  True or false. */
    static IppValue boolean(bool value);

    /**
     * Make a range of numbers.
     * @param first  The smallest number.
     * @param last   The largest number.
     */
    static IppValue range(std::int32_t first, std::int32_t last);

    /** @param dpi  The dots in 25.4 mm. */
    static IppValue resolution(std::int32_t dpi);

    /** Get the number, or nothing if this is a different type. */
    std::optional<std::int32_t> number() const;
};

/** A name with its values. */
struct IppAttribute {
    std::string name;
    std::vector<IppValue> values;
};

// The compiler must know IppAttribute here.
inline IppValue::IppValue(IppTag type, std::string bytes, std::vector<IppAttribute> contents)
    : tag(type), data(std::move(bytes)), members(std::move(contents)) {}
inline IppValue::IppValue(IppTag type, std::string bytes) : IppValue(type, std::move(bytes), {}) {}
inline IppValue IppValue::boolean(bool value) { return {IppTag::Boolean, std::string(1, value ? '\1' : '\0')}; }

/** The attributes of one part of a message. */
struct IppGroup {
    IppTag tag = IppTag::OperationGroup;
    std::vector<IppAttribute> attributes = {};

    /**
     * Add an attribute.
     * @param name    The name.
     * @param values  The values.
     */
    void add(std::string name, std::vector<IppValue> values) { attributes.push_back({std::move(name), std::move(values)}); }

    /**
     * Add an attribute with texts.
     * @param name   The name.
     * @param tag    The type of each text.
     * @param texts  The texts.
     */
    void add(std::string name, IppTag tag, const std::vector<std::string>& texts);
};

/** A request or an answer. */
struct IppMessage {
    std::uint8_t major = 2;
    std::uint8_t minor = 0;
    std::uint16_t code = 0;  ///< The operation of a request, or the status of an answer.
    std::uint32_t id = 0;
    std::vector<IppGroup> groups = {};

    /**
     * Read a message. The document of a print job comes after it in the stream.
     * @param in  The source. The function reads only the bytes of the message.
     * @throws std::runtime_error  The message is not correct, or it is longer than 256 KB.
     */
    static IppMessage read(InputStream& in);

    /** Get the bytes of the message. */
    std::string bytes() const;

    /**
     * Find an attribute.
     * @param name  The name.
     * @return The attribute, or null.
     */
    const IppAttribute* find(std::string_view name) const;

    /**
     * Get the first value of an attribute as text.
     * @param name  The name.
     * @return The text, or an empty text.
     */
    std::string text(std::string_view name) const;

    /**
     * Get the first value of an attribute as a number.
     * @param name      The name.
     * @param fallback  The result if there is no such number.
     */
    std::int32_t number(std::string_view name, std::int32_t fallback) const;
};

}  // namespace solidvnc::server
