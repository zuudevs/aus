#pragma once

#include <aus/desktop/ui/color.hpp>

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

} // namespace aus::desktop::ui
