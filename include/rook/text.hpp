#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace rook {

// ASCII controls are left to the caller because some formats legitimately use
// tabs and line breaks.  This rejects malformed UTF-8 and Unicode C1 controls,
// including both raw 0x80..0x9f bytes and their valid UTF-8 encodings.
[[nodiscard]] inline bool has_unsafe_utf8(
    const std::string_view value) noexcept {
    const auto continuation = [](const unsigned char byte) noexcept {
        return byte >= 0x80U && byte <= 0xbfU;
    };

    std::size_t index = 0;
    while (index < value.size()) {
        const auto first = static_cast<unsigned char>(value[index]);
        if (first < 0x80U) {
            ++index;
            continue;
        }

        std::size_t length = 0;
        std::uint32_t codepoint = 0;
        if (first >= 0xc2U && first <= 0xdfU) {
            length = 2;
            codepoint = first & 0x1fU;
        } else if (first >= 0xe0U && first <= 0xefU) {
            length = 3;
            codepoint = first & 0x0fU;
        } else if (first >= 0xf0U && first <= 0xf4U) {
            length = 4;
            codepoint = first & 0x07U;
        } else {
            return true;
        }
        if (length > value.size() - index) {
            return true;
        }

        const auto second = static_cast<unsigned char>(value[index + 1]);
        if (!continuation(second) ||
            (first == 0xe0U && second < 0xa0U) ||
            (first == 0xedU && second > 0x9fU) ||
            (first == 0xf0U && second < 0x90U) ||
            (first == 0xf4U && second > 0x8fU)) {
            return true;
        }
        for (std::size_t offset = 1; offset < length; ++offset) {
            const auto byte =
                static_cast<unsigned char>(value[index + offset]);
            if (!continuation(byte)) {
                return true;
            }
            codepoint = (codepoint << 6U) | (byte & 0x3fU);
        }
        if (codepoint >= 0x80U && codepoint <= 0x9fU) {
            return true;
        }
        index += length;
    }
    return false;
}

}  // namespace rook
