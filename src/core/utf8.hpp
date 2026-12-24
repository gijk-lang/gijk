// Strict UTF-8 decoding: overlong forms, surrogates and cut-off sequences are invalid.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace gijk::utf8 {

struct Decoded {
    char32_t value;       // U+FFFD when invalid
    std::uint32_t length; // bytes to step over; 1 when invalid
    bool valid;
};

// `at` must be inside `text`.
constexpr Decoded decode(std::string_view text, std::size_t at) {
    constexpr Decoded bad{0xFFFD, 1, false};
    const auto byte = [&](std::size_t i) { return static_cast<std::uint8_t>(text[at + i]); };
    const std::uint8_t first = byte(0);
    if (first < 0x80) return {first, 1, true};

    std::uint32_t length = 0;
    char32_t value = 0, smallest = 0;
    if ((first & 0xE0) == 0xC0) { length = 2; value = first & 0x1F; smallest = 0x80; }
    else if ((first & 0xF0) == 0xE0) { length = 3; value = first & 0x0F; smallest = 0x800; }
    else if ((first & 0xF8) == 0xF0) { length = 4; value = first & 0x07; smallest = 0x10000; }
    else return bad;

    if (text.size() - at < length) return bad;
    for (std::uint32_t i = 1; i < length; ++i) {
        if ((byte(i) & 0xC0) != 0x80) return bad;
        value = (value << 6) | (byte(i) & 0x3Fu);
    }
    if (value < smallest || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return bad;
    return {value, length, true};
}

} // namespace gijk::utf8
