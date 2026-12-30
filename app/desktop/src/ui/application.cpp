#include <aus/desktop/ui/application.hpp>

#include <aus/desktop/version.hpp>

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <iterator>
#include <print>

#include <vars/atlas.hpp>
#include <vars/font_assets.hpp>
#include <vars/palette.hpp>

#ifndef AUS_DESKTOP_APP_NAME
#define AUS_DESKTOP_APP_NAME "Aus"
#endif

namespace {

struct Rgb {
    Uint8 red;
    Uint8 green;
    Uint8 blue;
};

int hex_digit(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return -1;
}

Rgb parse_hex_color(const char *hex) {
    if (hex == nullptr || hex[0] != '#' || hex[1] == '\0') {
        return {0, 0, 0};
    }

    std::array<unsigned, 3> channels{0, 0, 0};
    for (std::size_t index = 0; index < channels.size(); ++index) {
        const int high = hex_digit(hex[1 + (index * 2)]);
        const int low  = hex_digit(hex[2 + (index * 2)]);
        if (high < 0 || low < 0) {
            return {0, 0, 0};
        }
        channels[index] =
            (static_cast<unsigned>(high) << 4U) | static_cast<unsigned>(low);
    }

    return {
        static_cast<Uint8>(channels[0]),
        static_cast<Uint8>(channels[1]),
        static_cast<Uint8>(channels[2]),
    };
}

} // namespace

namespace aus::desktop::ui {

int run() {
    static_assert(
        static_cast<unsigned char>(vars::MaterialId::Size) > 0,
        "icon atlas must not be empty"
    );
    static_assert(
        std::size(vars::kFontAssets) > 0,
        "font assets must not be empty"
    );

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::println(stderr, "SDL init failed: {}", SDL_GetError());
        return 1;
    }

    if (!TTF_Init()) {
        std::println(stderr, "SDL_ttf init failed: {}", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Window *window     = nullptr;
    SDL_Renderer *renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer(
            AUS_DESKTOP_APP_NAME,
            1280,
            1024,
            SDL_WINDOW_RESIZABLE,
            &window,
            &renderer
        )) {
        std::println(stderr, "Window creation failed: {}", SDL_GetError());
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    const auto &palette  = vars::kPalette;
    const Rgb background = parse_hex_color(
        palette[static_cast<unsigned char>(vars::PaletteId::kLightBackground)]
    );

    bool running = true;
    while (running) {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            }
        }

        if (!running) {
            break;
        }

        SDL_SetRenderDrawColor(
            renderer,
            background.red,
            background.green,
            background.blue,
            255
        );
        SDL_RenderClear(renderer);
        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    TTF_Quit();
    SDL_Quit();
    return 0;
}

} // namespace aus::desktop::ui
