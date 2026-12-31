#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace aus::desktop::ui {

/// 8-bit sRGB RGBA color used by themes, skins, and draw commands.
struct Color {
    std::uint8_t red   = 0;
    std::uint8_t green = 0;
    std::uint8_t blue  = 0;
    std::uint8_t alpha = 255;

    friend constexpr bool
    operator==(const Color &lhs, const Color &rhs) noexcept = default;
};

namespace detail {

/// Decodes one ASCII hex digit. Returns 0xFF for non-hex characters.
[[nodiscard]] constexpr std::uint8_t hex_nibble(char character) noexcept {
    const auto byte  = static_cast<unsigned char>(character);
    const auto digit = static_cast<std::uint8_t>(byte - '0');
    if (digit < 10U) {
        return digit;
    }
    const auto lower = static_cast<unsigned char>(byte | 0x20U);
    const auto alpha = static_cast<std::uint8_t>(lower - 'a');
    if (alpha < 6U) {
        return static_cast<std::uint8_t>(alpha + 10U);
    }
    return 0xFFU;
}

} // namespace detail

/// Parses a hex color in `#RRGGBB`, `#RRGGBBAA`, `RRGGBB`, or `RRGGBBAA`
/// form. Hex digits are case-insensitive; a 6-digit color is fully opaque.
/// Returns `std::nullopt` when the input is malformed (missing/extra `#`,
/// wrong length, or any non-hex character).
[[nodiscard]] constexpr std::optional<Color>
parse_hex_color(std::string_view text) noexcept {
    if (text.starts_with('#')) {
        text.remove_prefix(1);
    }
    if (text.size() != 6 && text.size() != 8) {
        return std::nullopt;
    }

    std::uint8_t channels[4]        = {0, 0, 0, 255};
    const std::size_t channel_count = text.size() / 2;
    for (std::size_t index = 0; index < channel_count; ++index) {
        const std::uint8_t high = detail::hex_nibble(text[index * 2]);
        const std::uint8_t low  = detail::hex_nibble(text[index * 2 + 1]);
        if (high == 0xFFU || low == 0xFFU) {
            return std::nullopt;
        }
        channels[index] = static_cast<std::uint8_t>(
            (static_cast<unsigned int>(high) << 4U) |
            static_cast<unsigned int>(low)
        );
    }
    return Color{channels[0], channels[1], channels[2], channels[3]};
}

/// Customization point for converting a `Color` into a renderer-specific type.
/// The primary template is intentionally undefined: each target layer (such as
/// the SDL renderer) provides a specialization next to its own API, keeping
/// this header free of renderer dependencies.
template <typename Target> struct ColorConverter;

/// Converts `color` to `Target` through its `ColorConverter` specialization.
template <typename Target>
[[nodiscard]] constexpr Target convert_into(Color color) noexcept {
    return ColorConverter<Target>::from(color);
}

} // namespace aus::desktop::ui
