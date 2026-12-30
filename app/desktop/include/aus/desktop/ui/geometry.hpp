#pragma once

#include <cstdint>

namespace aus::desktop::ui {

/// Two-dimensional vector used for sizes, offsets, and pointer positions.
struct Vec2 {
    float x = 0.0F;
    float y = 0.0F;
};

/// Axis-aligned rectangle in UI coordinates (x right, y down).
struct Rect {
    float x      = 0.0F;
    float y      = 0.0F;
    float width  = 0.0F;
    float height = 0.0F;

    [[nodiscard]] constexpr float right() const noexcept { return x + width; }
    [[nodiscard]] constexpr float bottom() const noexcept { return y + height; }
    [[nodiscard]] constexpr bool contains(Vec2 point) const noexcept {
        return point.x >= x && point.x < right() && point.y >= y &&
               point.y < bottom();
    }
    [[nodiscard]] constexpr bool intersects(const Rect &other) const noexcept {
        return x < other.right() && other.x < right() && y < other.bottom() &&
               other.y < bottom();
    }
};

/// 8-bit RGBA color used by skins and draw commands.
struct Color {
    std::uint8_t red   = 0;
    std::uint8_t green = 0;
    std::uint8_t blue  = 0;
    std::uint8_t alpha = 255;

    friend constexpr bool
    operator==(const Color &lhs, const Color &rhs) noexcept {
        return lhs.red == rhs.red && lhs.green == rhs.green &&
               lhs.blue == rhs.blue && lhs.alpha == rhs.alpha;
    }
};

} // namespace aus::desktop::ui