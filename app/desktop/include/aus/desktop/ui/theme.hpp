#pragma once

#include <aus/desktop/ui/color.hpp>

#include <cstdint>

namespace aus::desktop::ui {

/// Which generated palette variant a theme is built from.
enum class ThemeMode : std::uint8_t {
    Light,
    Dark,
    Count,
};

/// Semantic colors resolved from the generated design tokens
/// (`vars::kPalette`). Widgets and screens reference these roles instead of raw
/// palette ids, so switching `ThemeMode` re-skins the whole UI. The token set
/// is the Material-3-style palette in `design/tokens/colors.yaml`, chosen for
/// WCAG AA contrast; `contrast_ratio` below lets tests audit it.
///
/// The role set mirrors what the desktop prototype paints: surface container
/// steps for cards / chips / search fields, `outline_variant` for hairline
/// borders, the secondary container for "Copied" badges, the error container
/// for destructive hover states, and the inverse surface for modal scrims.
struct Theme {
    Color background{};
    Color on_background{};
    Color surface{};
    Color on_surface{};
    Color surface_container{};
    Color surface_container_high{};
    Color surface_container_low{};
    Color surface_container_lowest{};
    Color primary{};
    Color on_primary{};
    Color primary_container{};
    Color on_primary_container{};
    Color secondary_container{};
    Color on_secondary_container{};
    Color error{};
    Color on_error{};
    Color error_container{};
    Color on_error_container{};
    Color outline{};
    Color outline_variant{};
    Color on_surface_variant{};
    Color inverse_surface{};
    Color inverse_on_surface{};
};

/// Builds the semantic theme for `mode` from the generated palette.
[[nodiscard]] Theme theme_for(ThemeMode mode) noexcept;

/// WCAG 2.1 relative luminance of an sRGB color (0..1).
[[nodiscard]] float relative_luminance(Color color) noexcept;

/// WCAG 2.1 contrast ratio between two colors (1..21). AA requires 4.5 for
/// normal text and 3.0 for large text.
[[nodiscard]] float contrast_ratio(Color lhs, Color rhs) noexcept;

} // namespace aus::desktop::ui