#include "sdl_renderer.hpp"

#include "sdl_color.hpp"

#include <SDL3_image/SDL_image.h>

#include <vars/atlas.hpp>
#include <vars/font_assets.hpp>

#include <cmath>
#include <string>
#include <string_view>

namespace aus::desktop::ui {

namespace {

vars::FontFamily family_from_name(std::string_view name) {
    if (name == "Alata") {
        return vars::FontFamily::kAlata;
    }
    if (name == "Instrument Sans Condensed") {
        return vars::FontFamily::kInstrumentSansCondensed;
    }
    if (name == "Instrument Sans SemiCondensed") {
        return vars::FontFamily::kInstrumentSansSemiCondensed;
    }
    if (name == "Instrument Sans") {
        return vars::FontFamily::kInstrumentSans;
    }
    if (name == "Spline Sans Mono") {
        return vars::FontFamily::kSplineSansMono;
    }
    return vars::FontFamily::kInstrumentSans;
}

vars::FontStyle style_from_weight(int weight) {
    if (weight >= 700) {
        return vars::FontStyle::kBold;
    }
    if (weight >= 600) {
        return vars::FontStyle::kSemiBold;
    }
    if (weight >= 500) {
        return vars::FontStyle::kMedium;
    }
    if (weight <= 300) {
        return vars::FontStyle::kLight;
    }
    return vars::FontStyle::kRegular;
}

const vars::FontFileAsset *
find_font(vars::FontFamily family, vars::FontStyle style) {
    for (const vars::FontFileAsset &asset : vars::kFontAssets) {
        if (asset.family == family && asset.style == style) {
            return &asset;
        }
    }
    return nullptr;
}

/// A filled rounded-rectangle swatch baked into the icon atlas, paired with the
/// corner radius it represents. Rendered through `SDL_RenderTexture9Grid` so
/// the corners keep their radius while the middle stretches to any size.
struct SolidRoundedMaterial {
    vars::MaterialId material;
    float radius;
};

constexpr SolidRoundedMaterial kSolidRounded[] = {
    {vars::MaterialId::kRectSolidSmall0, 4.0F},
    {vars::MaterialId::kRectSolidDefault1, 8.0F},
    {vars::MaterialId::kRectSolidMedium2, 12.0F},
    {vars::MaterialId::kRectSolidLarge3, 16.0F},
    {vars::MaterialId::kRectSolidExtraLarge4, 24.0F},
};

const SolidRoundedMaterial &nearest_solid_rounded(float radius) {
    const SolidRoundedMaterial *best = &kSolidRounded[0];
    float best_difference            = std::abs(best->radius - radius);
    for (const SolidRoundedMaterial &entry : kSolidRounded) {
        const float difference = std::abs(entry.radius - radius);
        if (difference < best_difference) {
            best            = &entry;
            best_difference = difference;
        }
    }
    return *best;
}

} // namespace

SdlRenderer::~SdlRenderer() {
    shutdown();
}

bool SdlRenderer::init(SDL_Renderer *renderer, const std::string &asset_base) {
    renderer_   = renderer;
    asset_base_ = asset_base;
    if (renderer_ == nullptr) {
        return false;
    }
    if (!asset_base_.empty() && asset_base_.back() != '/' &&
        asset_base_.back() != '\\') {
        asset_base_ += '/';
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    return load_atlas();
}

void SdlRenderer::shutdown() {
    for (TTF_Font *&font : fonts_) {
        if (font != nullptr) {
            TTF_CloseFont(font);
            font = nullptr;
        }
    }
    if (atlas_ != nullptr) {
        SDL_DestroyTexture(atlas_);
        atlas_ = nullptr;
    }
    renderer_ = nullptr;
}

std::string SdlRenderer::resolve(std::string_view relative) const {
    std::string result = asset_base_;
    result.append(relative);
    return result;
}

bool SdlRenderer::load_atlas() {
    const std::string path = resolve("assets/images/atlas.svg");
    SDL_IOStream *io       = SDL_IOFromFile(path.c_str(), "rb");
    if (io == nullptr) {
        return false;
    }
    SDL_Surface *svg = IMG_LoadSVG_IO(io);
    SDL_CloseIO(io);
    if (svg == nullptr) {
        return false;
    }
    atlas_ = SDL_CreateTextureFromSurface(renderer_, svg);
    SDL_DestroySurface(svg);
    if (atlas_ == nullptr) {
        return false;
    }
    SDL_SetTextureBlendMode(atlas_, SDL_BLENDMODE_BLEND);
    return true;
}

float SdlRenderer::measure_text(
    vars::TextStyleId style,
    std::string_view text
) {
    TTF_Font *font = font_for(style);
    if (font == nullptr || text.empty()) {
        return 0.0F;
    }
    int width  = 0;
    int height = 0;
    if (!TTF_GetStringSize(font, text.data(), text.size(), &width, &height)) {
        return 0.0F;
    }
    return static_cast<float>(width);
}

TTF_Font *SdlRenderer::font_for(vars::TextStyleId style) {
    const std::size_t index = static_cast<std::size_t>(style);
    if (index >= fonts_.size()) {
        return nullptr;
    }
    TTF_Font *&slot = fonts_[index];
    if (slot != nullptr) {
        return slot;
    }
    const vars::TextStyleToken &token   = vars::kTextStyles[index];
    const vars::FontFamily family       = family_from_name(token.family);
    const vars::FontStyle style_variant = style_from_weight(token.font_weight);
    const vars::FontFileAsset *asset    = find_font(family, style_variant);
    if (asset == nullptr) {
        asset = find_font(family, vars::FontStyle::kRegular);
    }
    if (asset == nullptr) {
        asset = &vars::kFontAssets[0];
    }
    const std::string path = resolve(asset->relative_path);
    slot                   = TTF_OpenFont(path.c_str(), token.font_size);
    return slot;
}

void SdlRenderer::render(std::span<const DrawBatch> batches) {
    if (renderer_ == nullptr) {
        return;
    }
    for (const DrawBatch &batch : batches) {
        for (const DrawCommand &command : batch.commands) {
            switch (command.kind) {
            case DrawCommandKind::SolidRect: draw_solid_rect(command); break;
            case DrawCommandKind::Icon:      draw_icon(command); break;
            case DrawCommandKind::Text:      draw_text(command); break;
            }
        }
    }
}

void SdlRenderer::draw_solid_rect(const DrawCommand &command) {
    const SDL_FRect dst{
        command.dest.x,
        command.dest.y,
        command.dest.width,
        command.dest.height
    };
    const Color &color = command.color;
    if (command.corner_radius <= 0.0F || atlas_ == nullptr) {
        const SDL_Color sdl_color = convert_into<SDL_Color>(color);
        SDL_SetRenderDrawColor(
            renderer_,
            sdl_color.r,
            sdl_color.g,
            sdl_color.b,
            sdl_color.a
        );
        SDL_RenderFillRect(renderer_, &dst);
        return;
    }

    // Rounded corners come from an atlas swatch drawn as a 9-grid: the corner
    // cells keep their radius while the edges and centre stretch to `dst`.
    const SolidRoundedMaterial &swatch =
        nearest_solid_rounded(command.corner_radius);
    const auto material         = static_cast<unsigned char>(swatch.material);
    const vars::SrcRect &source = vars::kMaterialSrcRect[material];
    const SDL_FRect src{source.x, source.y, source.w, source.h};
    SDL_SetTextureColorMod(atlas_, color.red, color.green, color.blue);
    SDL_SetTextureAlphaMod(atlas_, color.alpha);
    const float corner = swatch.radius;
    SDL_RenderTexture9Grid(
        renderer_,
        atlas_,
        &src,
        corner,
        corner,
        corner,
        corner,
        1.0F,
        &dst
    );
}

void SdlRenderer::draw_icon(const DrawCommand &command) {
    if (atlas_ == nullptr) {
        return;
    }
    const auto material = static_cast<unsigned char>(command.material);
    if (material >= static_cast<unsigned char>(vars::MaterialId::Size)) {
        return;
    }
    const vars::SrcRect &source = vars::kMaterialSrcRect[material];
    const SDL_FRect src{source.x, source.y, source.w, source.h};
    const SDL_FRect dst{
        command.dest.x,
        command.dest.y,
        command.dest.width,
        command.dest.height
    };
    const Color &color = command.color;
    SDL_SetTextureColorMod(atlas_, color.red, color.green, color.blue);
    SDL_SetTextureAlphaMod(atlas_, color.alpha);
    SDL_RenderTexture(renderer_, atlas_, &src, &dst);
}

void SdlRenderer::draw_text(const DrawCommand &command) {
    TTF_Font *font = font_for(command.text_style);
    if (font == nullptr || command.text.empty()) {
        return;
    }
    const SDL_Color sdl_color = convert_into<SDL_Color>(command.color);
    SDL_Surface *surface      = TTF_RenderText_Blended(
        font,
        command.text.data(),
        static_cast<int>(command.text.size()),
        sdl_color
    );
    if (surface == nullptr) {
        return;
    }
    const float text_width  = static_cast<float>(surface->w);
    const float text_height = static_cast<float>(surface->h);
    SDL_Texture *texture    = SDL_CreateTextureFromSurface(renderer_, surface);
    SDL_DestroySurface(surface);
    if (texture == nullptr) {
        return;
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);

    // Left keeps the initialized origin; Center/Right shift within the dest.
    float x = command.dest.x;
    switch (command.text_align) {
    case TextAlign::Left: break;
    case TextAlign::Center:
        x = command.dest.x + (command.dest.width - text_width) / 2.0F;
        break;
    case TextAlign::Right:
        x = command.dest.x + command.dest.width - text_width;
        break;
    }
    const float y = command.dest.y + (command.dest.height - text_height) / 2.0F;

    const SDL_FRect dst{x, y, text_width, text_height};
    SDL_RenderTexture(renderer_, texture, nullptr, &dst);
    SDL_DestroyTexture(texture);
}

} // namespace aus::desktop::ui