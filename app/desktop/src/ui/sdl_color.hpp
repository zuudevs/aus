#pragma once

#include <aus/desktop/ui/color.hpp>

#include <SDL3/SDL_pixels.h>

namespace aus::desktop::ui {

/// Converts a UI `Color` to SDL's 8-bit RGBA color.
template <> struct ColorConverter<SDL_Color> {
    [[nodiscard]] static constexpr SDL_Color from(Color color) noexcept {
        return SDL_Color{color.red, color.green, color.blue, color.alpha};
    }
};

/// Converts a UI `Color` to SDL's normalized floating-point RGBA color.
template <> struct ColorConverter<SDL_FColor> {
    [[nodiscard]] static constexpr SDL_FColor from(Color color) noexcept {
        return SDL_FColor{
            static_cast<float>(color.red) / 255.0F,
            static_cast<float>(color.green) / 255.0F,
            static_cast<float>(color.blue) / 255.0F,
            static_cast<float>(color.alpha) / 255.0F,
        };
    }
};

} // namespace aus::desktop::ui
