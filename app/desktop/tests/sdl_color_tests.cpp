// Tests for the SDL boundary helpers: Color -> SDL conversion specializations
// and borderless window hit-test classification. This target links SDL3
// directly; the renderer-independent UI test targets stay SDL-free.

#include "sdl_color.hpp"
#include "window_chrome.hpp"

#include <cstdio>
#include <string_view>

namespace ui = aus::desktop::ui;

namespace {

int g_failures = 0;

void expect(bool condition, std::string_view message) {
    if (!condition) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s\n",
            static_cast<int>(message.size()),
            message.data()
        );
    }
}

constexpr ui::Color kSample{0x12, 0x34, 0x56, 0x78};

bool control_rect_hit(void *context, ui::Vec2 point) {
    const auto *rect = static_cast<const ui::Rect *>(context);
    return rect != nullptr && rect->contains(point);
}

void test_window_hit_classification() {
    constexpr ui::Vec2 kWindow{1024.0F, 720.0F};
    ui::Rect control{972.0F, 10.0F, 36.0F, 36.0F};

    ui::WindowChromeQuery query{};
    query.top_bar_height   = 56.0F;
    query.resize_border    = 8.0F;
    query.is_control_point = &control_rect_hit;
    query.control_context  = &control;

    auto classify = [&query, kWindow](float x, float y) {
        return ui::classify_window_hit(query, ui::Vec2{x, y}, kWindow);
    };

    // Top bar: controls stay clickable, everything else drags.
    expect(
        classify(990.0F, 28.0F) == SDL_HITTEST_NORMAL,
        "top bar control stays clickable"
    );
    expect(
        classify(500.0F, 28.0F) == SDL_HITTEST_DRAGGABLE,
        "top bar strip drags"
    );
    expect(
        classify(500.0F, 56.0F) == SDL_HITTEST_NORMAL,
        "below the top bar is client area"
    );
    expect(
        classify(500.0F, 9.0F) == SDL_HITTEST_DRAGGABLE,
        "drag strip starts past the top resize band"
    );

    // Edge band wins over the drag strip.
    expect(
        classify(500.0F, 8.0F) == SDL_HITTEST_RESIZE_TOP,
        "top edge band wins over drag strip"
    );
    expect(
        classify(2.0F, 300.0F) == SDL_HITTEST_RESIZE_LEFT,
        "left edge resizes"
    );
    expect(
        classify(1022.0F, 300.0F) == SDL_HITTEST_RESIZE_RIGHT,
        "right edge resizes"
    );
    expect(
        classify(500.0F, 715.0F) == SDL_HITTEST_RESIZE_BOTTOM,
        "bottom edge resizes"
    );
    expect(
        classify(2.0F, 2.0F) == SDL_HITTEST_RESIZE_TOPLEFT,
        "top-left corner resizes"
    );
    expect(
        classify(1022.0F, 2.0F) == SDL_HITTEST_RESIZE_TOPRIGHT,
        "top-right corner resizes"
    );
    expect(
        classify(2.0F, 718.0F) == SDL_HITTEST_RESIZE_BOTTOMLEFT,
        "bottom-left corner resizes"
    );
    expect(
        classify(1022.0F, 718.0F) == SDL_HITTEST_RESIZE_BOTTOMRIGHT,
        "bottom-right corner resizes"
    );

    // A control overlapping an edge still wins so it remains clickable.
    ui::Rect corner_control{0.0F, 0.0F, 10.0F, 10.0F};
    query.control_context = &corner_control;
    expect(
        classify(5.0F, 5.0F) == SDL_HITTEST_NORMAL,
        "control wins over resize edge"
    );

    // Missing control query still classifies by geometry.
    query.is_control_point = nullptr;
    query.control_context  = nullptr;
    expect(
        classify(500.0F, 28.0F) == SDL_HITTEST_DRAGGABLE,
        "classification works without a control query"
    );
}

void test_window_hit_window_coordinates() {
    // A 512x360 window on a 2x display has a 1024x720 drawable, but SDL's
    // hit-test area, pointer events, and the model layout are all in window
    // coordinates. Classifying against the pixel size would put the right and
    // bottom resize bands outside the reachable point range.
    constexpr ui::Vec2 kWindowSize{512.0F, 360.0F};
    ui::Rect control{476.0F, 10.0F, 36.0F, 36.0F};

    ui::WindowChromeQuery query{};
    query.top_bar_height   = 56.0F;
    query.resize_border    = 8.0F;
    query.is_control_point = &control_rect_hit;
    query.control_context  = &control;

    auto classify = [&query, kWindowSize](float x, float y) {
        return ui::classify_window_hit(query, ui::Vec2{x, y}, kWindowSize);
    };

    expect(
        classify(490.0F, 28.0F) == SDL_HITTEST_NORMAL,
        "window-coordinate control stays clickable at 2x density"
    );
    expect(
        classify(250.0F, 28.0F) == SDL_HITTEST_DRAGGABLE,
        "window-coordinate top bar drags at 2x density"
    );
    expect(
        classify(511.0F, 200.0F) == SDL_HITTEST_RESIZE_RIGHT,
        "right resize band uses the window-coordinate width"
    );
    expect(
        classify(250.0F, 359.0F) == SDL_HITTEST_RESIZE_BOTTOM,
        "bottom resize band uses the window-coordinate height"
    );
    expect(
        classify(511.0F, 359.0F) == SDL_HITTEST_RESIZE_BOTTOMRIGHT,
        "bottom-right corner uses window coordinates"
    );
    expect(
        classify(250.0F, 56.0F) == SDL_HITTEST_NORMAL,
        "below the top bar stays client area at 2x density"
    );
}

} // namespace

int main() {
    constexpr SDL_Color kSdl = ui::convert_into<SDL_Color>(kSample);
    static_assert(kSdl.r == 0x12);
    static_assert(kSdl.g == 0x34);
    static_assert(kSdl.b == 0x56);
    static_assert(kSdl.a == 0x78);

    expect(kSdl.r == 0x12, "SDL_Color red");
    expect(kSdl.g == 0x34, "SDL_Color green");
    expect(kSdl.b == 0x56, "SDL_Color blue");
    expect(kSdl.a == 0x78, "SDL_Color alpha");

    constexpr SDL_FColor kFloat = ui::convert_into<SDL_FColor>(kSample);
    expect(kFloat.r == static_cast<float>(0x12) / 255.0F, "SDL_FColor red");
    expect(kFloat.g == static_cast<float>(0x34) / 255.0F, "SDL_FColor green");
    expect(kFloat.b == static_cast<float>(0x56) / 255.0F, "SDL_FColor blue");
    expect(kFloat.a == static_cast<float>(0x78) / 255.0F, "SDL_FColor alpha");

    constexpr SDL_FColor kWhite =
        ui::convert_into<SDL_FColor>(ui::Color{255, 255, 255, 255});
    expect(
        kWhite.r == 1.0F && kWhite.g == 1.0F && kWhite.b == 1.0F &&
            kWhite.a == 1.0F,
        "white maps to 1.0"
    );
    constexpr SDL_FColor kClear =
        ui::convert_into<SDL_FColor>(ui::Color{0, 0, 0, 0});
    expect(
        kClear.r == 0.0F && kClear.g == 0.0F && kClear.b == 0.0F &&
            kClear.a == 0.0F,
        "zero maps to 0.0"
    );

    test_window_hit_classification();
    test_window_hit_window_coordinates();
    return g_failures == 0 ? 0 : 1;
}
