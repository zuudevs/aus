#include <core/components/component.hpp>
#include <core/pools/texture_pool.hpp>
#include <SDL3/SDL_rect.h>
#include <SDL3/SDL_render.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {

struct Round {
    float rtl{};
    float rbl{};
    float rtr{};
    float rbr{};
};

struct Stroke {
    float l{};
    float t{};
    float r{};
    float b{};
};

static Round ClampRound(Round round, float w, float h) {
    float scale = 1.0f;
    if (round.rtl + round.rtr > w) scale = std::min(scale, w / (round.rtl + round.rtr));
    if (round.rbl + round.rbr > w) scale = std::min(scale, w / (round.rbl + round.rbr));
    if (round.rtl + round.rbl > h) scale = std::min(scale, h / (round.rtl + round.rbl));
    if (round.rtr + round.rbr > h) scale = std::min(scale, h / (round.rtr + round.rbr));

    return {
        std::max(0.0f, round.rtl * scale),
        std::max(0.0f, round.rbl * scale),
        std::max(0.0f, round.rtr * scale),
        std::max(0.0f, round.rbr * scale)
    };
}

static std::vector<SDL_FPoint> BuildRoundedContour(
    float x, float y, float w, float h,
    float r_tl_x, float r_tl_y,
    float r_tr_x, float r_tr_y,
    float r_br_x, float r_br_y,
    float r_bl_x, float r_bl_y,
    int segments)
{
    std::vector<SDL_FPoint> pts;
    if (w <= 0.0f || h <= 0.0f) return pts;

    pts.reserve(static_cast<size_t>(4 * (segments + 1)));

    struct Corner {
        float cx, cy, rx, ry, start_angle;
    };

    Corner corners[4] = {
        {x + w - r_br_x, y + h - r_br_y, r_br_x, r_br_y, 0.0f},
        {x + r_bl_x,     y + h - r_bl_y, r_bl_x, r_bl_y, SDL_PI_F * 0.5f},
        {x + r_tl_x,     y + r_tl_y,     r_tl_x, r_tl_y, SDL_PI_F},
        {x + w - r_tr_x, y + r_tr_y,     r_tr_x, r_tr_y, SDL_PI_F * 1.5f}
    };

    for (const auto& c : corners) {
        for (int i = 0; i <= segments; ++i) {
            float angle = c.start_angle + (SDL_PI_F * 0.5f) * (static_cast<float>(i) / segments);
            pts.push_back({
                c.cx + std::cos(angle) * c.rx,
                c.cy + std::sin(angle) * c.ry
            });
        }
    }
    return pts;
}

SDL_Texture* CreateFilledRoundedRect(
    SDL_Renderer* renderer,
    int width, int height,
    Round round,
    int segments = 12)
{
    if (width <= 0 || height <= 0) return nullptr;

    SDL_Texture* tex = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_TEXTUREACCESS_TARGET,
        width, height
    );
    if (!tex) return nullptr;

    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    const Round r = ClampRound(round, w, h);
    const SDL_FColor white{1.0f, 1.0f, 1.0f, 1.0f};

    auto contour = BuildRoundedContour(
        0.0f, 0.0f, w, h,
        r.rtl, r.rtl, r.rtr, r.rtr, r.rbr, r.rbr, r.rbl, r.rbl,
        segments
    );

    SDL_Texture* prev_target = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, tex);
    SDL_SetRenderDrawColorFloat(renderer, 0.0f, 0.0f, 0.0f, 0.0f);
    SDL_RenderClear(renderer);

    if (!contour.empty()) {
        std::vector<SDL_Vertex> verts;
        std::vector<int> idx;
        size_t n = contour.size();
        verts.reserve(n + 1);
        idx.reserve(n * 3);

        verts.push_back({{w * 0.5f, h * 0.5f}, white, {0.0f, 0.0f}});
        for (const auto& p : contour) {
            verts.push_back({p, white, {0.0f, 0.0f}});
        }

        for (size_t i = 1; i <= n; ++i) {
            int next = static_cast<int>((i % n) + 1);
            idx.push_back(0);
            idx.push_back(static_cast<int>(i));
            idx.push_back(next);
        }

        SDL_RenderGeometry(renderer, nullptr, verts.data(), static_cast<int>(verts.size()), idx.data(), static_cast<int>(idx.size()));
    }

    SDL_SetRenderTarget(renderer, prev_target);
    return tex;
}

SDL_Texture* CreateOutlineRoundedRect(
    SDL_Renderer* renderer,
    int width, int height,
    Round round,
    Stroke stroke,
    int segments = 12)
{
    if (width <= 0 || height <= 0) return nullptr;
    if (stroke.l <= 0.0f && stroke.t <= 0.0f && stroke.r <= 0.0f && stroke.b <= 0.0f) return nullptr;

    SDL_Texture* tex = SDL_CreateTexture(
        renderer,
        SDL_PIXELFORMAT_RGBA8888,
        SDL_TEXTUREACCESS_TARGET,
        width, height
    );
    if (!tex) return nullptr;

    const float w = static_cast<float>(width);
    const float h = static_cast<float>(height);
    const Round r = ClampRound(round, w, h);
    const SDL_FColor white{1.0f, 1.0f, 1.0f, 1.0f};

    auto outer = BuildRoundedContour(
        0.0f, 0.0f, w, h,
        r.rtl, r.rtl, r.rtr, r.rtr, r.rbr, r.rbr, r.rbl, r.rbl,
        segments
    );

    float in_x = std::max(0.0f, stroke.l);
    float in_y = std::max(0.0f, stroke.t);
    float in_w = std::max(0.0f, w - stroke.l - stroke.r);
    float in_h = std::max(0.0f, h - stroke.t - stroke.b);

    auto inner = BuildRoundedContour(
        in_x, in_y, in_w, in_h,
        std::max(0.0f, r.rtl - stroke.l), std::max(0.0f, r.rtl - stroke.t),
        std::max(0.0f, r.rtr - stroke.r), std::max(0.0f, r.rtr - stroke.t),
        std::max(0.0f, r.rbr - stroke.r), std::max(0.0f, r.rbr - stroke.b),
        std::max(0.0f, r.rbl - stroke.l), std::max(0.0f, r.rbl - stroke.b),
        segments
    );

    SDL_Texture* prev_target = SDL_GetRenderTarget(renderer);
    SDL_SetRenderTarget(renderer, tex);
    SDL_SetRenderDrawColorFloat(renderer, 0.0f, 0.0f, 0.0f, 0.0f);
    SDL_RenderClear(renderer);

    if (outer.size() == inner.size() && !outer.empty()) {
        std::vector<SDL_Vertex> verts;
        std::vector<int> idx;
        size_t n = outer.size();
        verts.reserve(n * 2);
        idx.reserve(n * 6);

        for (size_t i = 0; i < n; ++i) {
            verts.push_back({outer[i], white, {0.0f, 0.0f}});
            verts.push_back({inner[i], white, {0.0f, 0.0f}});
        }

        for (size_t i = 0; i < n; ++i) {
            int o0 = static_cast<int>(i * 2);
            int i0 = o0 + 1;
            int o1 = static_cast<int>(((i + 1) % n) * 2);
            int i1 = o1 + 1;

            idx.push_back(o0); idx.push_back(o1); idx.push_back(i0);
            idx.push_back(o1); idx.push_back(i1); idx.push_back(i0);
        }

        SDL_RenderGeometry(renderer, nullptr, verts.data(), static_cast<int>(verts.size()), idx.data(), static_cast<int>(idx.size()));
    }

    SDL_SetRenderTarget(renderer, prev_target);
    return tex;
}

} // namespace

namespace core::components {

void Component::install() noexcept {
	auto& txpool = pools::TexturePool::instance();

	
}

} // namespace core::components