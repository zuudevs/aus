#pragma once

#include <aus/desktop/ui/renderer.hpp>

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <vars/typography.hpp>

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace aus::desktop::ui {

/// SDL3 implementation of the renderer-independent `Renderer` interface.
///
/// Executes `DrawBatch`es: filled (optionally rounded) rectangles, atlas icons
/// tinted per command, and text rendered through SDL_ttf. The icon atlas is an
/// SVG sheet produced by the build, loaded once through SDL3_image's SVG
/// loader; each `MaterialId` maps to a source rectangle in `vars/atlas.hpp`.
/// Fonts are resolved from the generated text-style and font-asset tables and
/// cached per `TextStyleId`.
///
/// This is the only place in the UI layer that touches SDL for drawing; the
/// widget foundation stays renderer independent.
class SdlRenderer final : public Renderer {
public:
    SdlRenderer() = default;
    ~SdlRenderer() override;

    SdlRenderer(const SdlRenderer &)            = delete;
    SdlRenderer &operator=(const SdlRenderer &) = delete;

    /// Binds `renderer` and loads fonts/atlas from `asset_base` (the directory
    /// the asset relative paths resolve against, usually the executable
    /// directory). Returns false when a required resource cannot be loaded.
    bool init(SDL_Renderer *renderer, const std::string &asset_base);

    /// Width in pixels `text` would occupy in the font resolved for `style`;
    /// 0 when the font is unavailable or `text` is empty. Used by the app to
    /// position the text caret and selection highlight.
    [[nodiscard]] float
    measure_text(vars::TextStyleId style, std::string_view text);

    /// Releases SDL resources. Safe to call more than once.
    void shutdown();

    void render(std::span<const DrawBatch> batches) override;

private:
    TTF_Font *font_for(vars::TextStyleId style);
    bool load_atlas();
    void draw_solid_rect(const DrawCommand &command);
    void draw_icon(const DrawCommand &command);
    void draw_text(const DrawCommand &command);
    [[nodiscard]] std::string resolve(std::string_view relative) const;

    SDL_Renderer *renderer_ = nullptr;
    SDL_Texture *atlas_     = nullptr;
    std::string asset_base_;
    std::array<TTF_Font *, static_cast<std::size_t>(vars::TextStyleId::Size)>
        fonts_{};
};

} // namespace aus::desktop::ui