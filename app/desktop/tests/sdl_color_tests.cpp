// Tests for the Color -> SDL conversion specializations used at the renderer
// boundary. This target links SDL3 directly; the renderer-independent UI test
// targets stay SDL-free.

#include "sdl_color.hpp"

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
    return g_failures == 0 ? 0 : 1;
}
