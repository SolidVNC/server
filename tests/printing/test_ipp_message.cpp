// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>

#include "printing/ipp_message.h"

using namespace solidvnc::server;

namespace {

/** Gives the bytes of a text. */
class TextStream final : public solidvnc::InputStream {
public:
    /** @param text  The text. */
    explicit TextStream(std::string text) : text_(std::move(text)) {}
    std::size_t readSome(std::span<std::uint8_t> out) override {
        const std::size_t size = std::min(out.size(), text_.size() - position_);
        std::copy_n(text_.begin() + static_cast<std::ptrdiff_t>(position_), size, out.begin());
        position_ += size;
        return size;
    }

    /** Get the part that nobody read. */
    std::string rest() const { return text_.substr(position_); }

private:
    std::string text_;
    std::size_t position_ = 0;
};

/** Make a message with all types of values. */
IppMessage example() {
    IppMessage message{2, 0, 0x000B, 42, {}};
    IppGroup group{IppTag::OperationGroup};
    group.add("attributes-charset", IppTag::Charset, {"utf-8"});
    group.add("copies", {IppValue::integer(-3)});
    group.add("sides", IppTag::Keyword, {"one-sided", "two-sided-long-edge"});
    group.add("range", {IppValue::range(1, 999)});
    const IppValue size{IppTag::Collection, {}, {{"x-dimension", {IppValue::integer(21000)}}}};
    group.add("media-col", {{IppTag::Collection, {}, {{"media-size", {size}}, {"media-type", {{IppTag::Keyword, "plain"}}}}}, size});
    group.add("last", {IppValue::boolean(true)});
    message.groups = {group, {IppTag::JobGroup}};
    return message;
}

}  // namespace

TEST_CASE("an IPP message keeps its values, and the document stays in the stream") {
    TextStream stream(example().bytes() + "document");
    const IppMessage message = IppMessage::read(stream);
    CHECK(stream.rest() == "document");
    CHECK(message.code == 0x000B);
    CHECK(message.id == 42);
    CHECK(message.groups.size() == 2);
    CHECK(message.number("copies", 0) == -3);
    CHECK(message.number("sides", 5) == 5);
    CHECK(message.text("sides") == "one-sided");
    CHECK(message.text("missing").empty());
    REQUIRE(message.find("sides")->values.size() == 2);
    const IppAttribute* media = message.find("media-col");
    REQUIRE(media);
    REQUIRE(media->values.size() == 2);
    REQUIRE(media->values[0].members.size() == 2);
    CHECK(media->values[0].members[1].values.at(0).data == "plain");
    CHECK(media->values[0].members[0].values.at(0).members.at(0).values.at(0).number() == 21000);
    CHECK(message.bytes() == example().bytes());
}

TEST_CASE("an incorrect IPP message gives an error") {
    const std::string bytes = example().bytes();
    for (std::size_t size = 0; size < bytes.size(); ++size) {
        TextStream stream(bytes.substr(0, size));
        CHECK_THROWS(IppMessage::read(stream));
    }
    // One changed byte must not stop the program. The message can then be correct or not correct.
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        for (const int value : {0x00, 0x34, 0x37, 0x4A, 0xFF}) {
            std::string changed = bytes;
            changed[i] = static_cast<char>(value);
            TextStream stream(changed);
            try {
                IppMessage::read(stream);
            } catch (const std::exception&) {
            }
        }
    }
    // A collection in a collection, and so on, until the memory is full.
    std::string deep("\2\0\0\x0B\0\0\0\1\1", 9);
    deep += std::string("\x34\0\1a\0\0", 6);
    for (int i = 0; i < 40000; ++i) deep += std::string("\x4A\0\0\0\1b\x34\0\0\0\0", 11);
    TextStream stream(deep);
    CHECK_THROWS(IppMessage::read(stream));
}
