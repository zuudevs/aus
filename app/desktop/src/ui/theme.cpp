#include <aus/desktop/ui/theme.hpp>

#include <vars/palette.hpp>

#include <cmath>
#include <cstdint>
#include <utility>

namespace aus::desktop::ui {

namespace {

Color palette_color(vars::PaletteId id) noexcept {
    const auto parsed =
        parse_hex_color(vars::kPalette[static_cast<unsigned char>(id)]);
    return parsed.value_or(Color{});
}

} // namespace

Theme theme_for(ThemeMode mode) noexcept {
    const bool dark = mode == ThemeMode::Dark;
    auto pick =
        [&dark](vars::PaletteId light_id, vars::PaletteId dark_id) noexcept {
            return palette_color(dark ? dark_id : light_id);
        };

    Theme theme;
    theme.background = pick(
        vars::PaletteId::kLightBackground,
        vars::PaletteId::kDarkBackground
    );
    theme.on_background = pick(
        vars::PaletteId::kLightOnBackground,
        vars::PaletteId::kDarkOnBackground
    );
    theme.surface =
        pick(vars::PaletteId::kLightSurface, vars::PaletteId::kDarkSurface);
    theme.on_surface =
        pick(vars::PaletteId::kLightOnSurface, vars::PaletteId::kDarkOnSurface);
    theme.surface_container = pick(
        vars::PaletteId::kLightSurfaceContainer,
        vars::PaletteId::kDarkSurfaceContainer
    );
    theme.surface_container_high = pick(
        vars::PaletteId::kLightSurfaceContainerHigh,
        vars::PaletteId::kDarkSurfaceContainerHigh
    );
    theme.surface_container_low = pick(
        vars::PaletteId::kLightSurfaceContainerLow,
        vars::PaletteId::kDarkSurfaceContainerLow
    );
    theme.surface_container_lowest = pick(
        vars::PaletteId::kLightSurfaceContainerLowest,
        vars::PaletteId::kDarkSurfaceContainerLowest
    );
    theme.primary =
        pick(vars::PaletteId::kLightPrimary, vars::PaletteId::kDarkPrimary);
    theme.on_primary =
        pick(vars::PaletteId::kLightOnPrimary, vars::PaletteId::kDarkOnPrimary);
    theme.primary_container = pick(
        vars::PaletteId::kLightPrimaryContainer,
        vars::PaletteId::kDarkPrimaryContainer
    );
    theme.on_primary_container = pick(
        vars::PaletteId::kLightOnPrimaryContainer,
        vars::PaletteId::kDarkOnPrimaryContainer
    );
    theme.secondary_container = pick(
        vars::PaletteId::kLightSecondaryContainer,
        vars::PaletteId::kDarkSecondaryContainer
    );
    theme.on_secondary_container = pick(
        vars::PaletteId::kLightOnSecondaryContainer,
        vars::PaletteId::kDarkOnSecondaryContainer
    );
    theme.error =
        pick(vars::PaletteId::kLightError, vars::PaletteId::kDarkError);
    theme.on_error =
        pick(vars::PaletteId::kLightOnError, vars::PaletteId::kDarkOnError);
    theme.error_container = pick(
        vars::PaletteId::kLightErrorContainer,
        vars::PaletteId::kDarkErrorContainer
    );
    theme.on_error_container = pick(
        vars::PaletteId::kLightOnErrorContainer,
        vars::PaletteId::kDarkOnErrorContainer
    );
    theme.outline =
        pick(vars::PaletteId::kLightOutline, vars::PaletteId::kDarkOutline);
    theme.outline_variant = pick(
        vars::PaletteId::kLightOutlineVariant,
        vars::PaletteId::kDarkOutlineVariant
    );
    theme.on_surface_variant = pick(
        vars::PaletteId::kLightOnSurfaceVariant,
        vars::PaletteId::kDarkOnSurfaceVariant
    );
    theme.inverse_surface = pick(
        vars::PaletteId::kLightInverseSurface,
        vars::PaletteId::kDarkInverseSurface
    );
    theme.inverse_on_surface = pick(
        vars::PaletteId::kLightInverseOnSurface,
        vars::PaletteId::kDarkInverseOnSurface
    );
    return theme;
}

float relative_luminance(Color color) noexcept {
    auto to_linear = [](std::uint8_t value) noexcept {
        const double channel = static_cast<double>(value) / 255.0;
        return channel <= 0.04045 ? channel / 12.92
                                  : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    const double red   = to_linear(color.red);
    const double green = to_linear(color.green);
    const double blue  = to_linear(color.blue);
    return static_cast<float>(0.2126 * red + 0.7152 * green + 0.0722 * blue);
}

float contrast_ratio(Color lhs, Color rhs) noexcept {
    double lighter = relative_luminance(lhs);
    double darker  = relative_luminance(rhs);
    if (lighter < darker) {
        std::swap(lighter, darker);
    }
    return static_cast<float>((lighter + 0.05) / (darker + 0.05));
}

} // namespace aus::desktop::ui