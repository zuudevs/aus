#include <aus/desktop/ui/theme.hpp>

#include <vars/palette.hpp>

#include <cmath>
#include <cstddef>
#include <utility>

namespace aus::desktop::ui {

namespace {

int hex_value(char character) noexcept {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

Color parse_hex(const char *hex) noexcept {
    Color color{};
    if (hex == nullptr || hex[0] != '#') {
        return color;
    }
    unsigned channels[3] = {0, 0, 0};
    for (std::size_t index = 0; index < 3; ++index) {
        const int high = hex_value(hex[1 + index * 2]);
        const int low  = hex_value(hex[2 + index * 2]);
        if (high < 0 || low < 0) {
            return Color{};
        }
        channels[index] =
            (static_cast<unsigned>(high) << 4U) | static_cast<unsigned>(low);
    }
    color.red   = static_cast<std::uint8_t>(channels[0]);
    color.green = static_cast<std::uint8_t>(channels[1]);
    color.blue  = static_cast<std::uint8_t>(channels[2]);
    color.alpha = 255;
    return color;
}

Color palette_color(vars::PaletteId id) noexcept {
    return parse_hex(vars::kPalette[static_cast<unsigned char>(id)]);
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
    theme.error =
        pick(vars::PaletteId::kLightError, vars::PaletteId::kDarkError);
    theme.on_error =
        pick(vars::PaletteId::kLightOnError, vars::PaletteId::kDarkOnError);
    theme.outline =
        pick(vars::PaletteId::kLightOutline, vars::PaletteId::kDarkOutline);
    theme.on_surface_variant = pick(
        vars::PaletteId::kLightOnSurfaceVariant,
        vars::PaletteId::kDarkOnSurfaceVariant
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