#include <aus/desktop/ui/application.hpp>

#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/ui/app_model.hpp>
#include <aus/desktop/version.hpp>

#include "sdl_renderer.hpp"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <cstdio>
#include <filesystem>
#include <string>

#ifndef AUS_DESKTOP_APP_NAME
#define AUS_DESKTOP_APP_NAME "Aus"
#endif

namespace {

using aus::desktop::ui::AppModel;
using aus::desktop::ui::InputEvent;
using aus::desktop::ui::KeyCode;
using aus::desktop::ui::SdlRenderer;

constexpr int kWindowWidth             = 1024;
constexpr int kWindowHeight            = 720;
constexpr int kMinWidth                = 640;
constexpr int kMinHeight               = 480;
constexpr std::size_t kFrameArenaBytes = std::size_t{96} * 1024;

KeyCode map_scancode(SDL_Scancode scancode) {
    switch (scancode) {
    case SDL_SCANCODE_TAB:       return KeyCode::Tab;
    case SDL_SCANCODE_ESCAPE:    return KeyCode::Escape;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_RETURN2:
    case SDL_SCANCODE_KP_ENTER:  return KeyCode::Enter;
    case SDL_SCANCODE_BACKSPACE: return KeyCode::Backspace;
    case SDL_SCANCODE_LEFT:      return KeyCode::Left;
    case SDL_SCANCODE_RIGHT:     return KeyCode::Right;
    case SDL_SCANCODE_UP:        return KeyCode::Up;
    case SDL_SCANCODE_DOWN:      return KeyCode::Down;
    case SDL_SCANCODE_SPACE:     return KeyCode::Space;
    default:                     return KeyCode::Unknown;
    }
}

} // namespace

namespace aus::desktop::ui {

int run() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!TTF_Init()) {
        std::fprintf(stderr, "SDL_ttf init failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Window *window = nullptr;
    SDL_Renderer *sdl  = nullptr;
    if (!SDL_CreateWindowAndRenderer(
            AUS_DESKTOP_APP_NAME,
            kWindowWidth,
            kWindowHeight,
            SDL_WINDOW_RESIZABLE,
            &window,
            &sdl
        )) {
        std::fprintf(stderr, "Window creation failed: %s\n", SDL_GetError());
        TTF_Quit();
        SDL_Quit();
        return 1;
    }
    SDL_SetWindowMinimumSize(window, kMinWidth, kMinHeight);

    // SDL3 disables text input by default; without this the window never emits
    // SDL_EVENT_TEXT_INPUT and password fields cannot be filled. The router
    // ignores text input while no field is focused, so session-wide input is
    // safe.
    if (!SDL_StartTextInput(window)) {
        std::fprintf(
            stderr,
            "Warning: text input could not be enabled: %s\n",
            SDL_GetError()
        );
    }

    const char *base_path = SDL_GetBasePath();
    std::string asset_base(base_path != nullptr ? base_path : "");

    char *pref_path = SDL_GetPrefPath("aus", AUS_DESKTOP_APP_NAME);
    std::string vault_directory(pref_path != nullptr ? pref_path : "");
    if (pref_path != nullptr) {
        SDL_free(pref_path);
    }
    if (vault_directory.empty()) {
        std::fprintf(stderr, "Could not resolve a vault storage location.\n");
        SDL_DestroyRenderer(sdl);
        SDL_DestroyWindow(window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }
    const std::filesystem::path vault_path =
        std::filesystem::path(vault_directory) / "vault.aus";

    application::FileVaultStore store(vault_path);
    application::VaultService vault(store);
    AppModel model(vault, ThemeMode::Light, {}, {}, [](std::string_view text) {
        const std::string owned(text);
        SDL_SetClipboardText(owned.c_str());
    });

    SdlRenderer renderer;
    if (!renderer.init(sdl, asset_base)) {
        std::fprintf(
            stderr,
            "Renderer initialization failed: %s\n",
            SDL_GetError()
        );
        renderer.shutdown();
        SDL_DestroyRenderer(sdl);
        SDL_DestroyWindow(window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    FrameArena frame_arena(kFrameArenaBytes);
    DrawBatcher batcher(&frame_arena);

    bool running      = true;
    Uint64 last_ticks = SDL_GetTicks();
    while (running) {
        SDL_Event event{};
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
            case SDL_EVENT_MOUSE_MOTION:           {
                InputEvent input{};
                input.kind     = InputEvent::Kind::PointerMove;
                input.position = Vec2{event.motion.x, event.motion.y};
                model.handle_event(input);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                if (event.button.button != SDL_BUTTON_LEFT) {
                    break;
                }
                InputEvent input{};
                input.kind     = InputEvent::Kind::PointerDown;
                input.position = Vec2{event.button.x, event.button.y};
                model.handle_event(input);
                break;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                if (event.button.button != SDL_BUTTON_LEFT) {
                    break;
                }
                InputEvent input{};
                input.kind     = InputEvent::Kind::PointerUp;
                input.position = Vec2{event.button.x, event.button.y};
                model.handle_event(input);
                break;
            }
            case SDL_EVENT_KEY_DOWN: {
                if (event.key.repeat) {
                    break;
                }
                InputEvent input{};
                input.kind  = InputEvent::Kind::KeyDown;
                input.key   = map_scancode(event.key.scancode);
                input.shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
                model.handle_event(input);
                break;
            }
            case SDL_EVENT_KEY_UP: {
                InputEvent input{};
                input.kind = InputEvent::Kind::KeyUp;
                input.key  = map_scancode(event.key.scancode);
                model.handle_event(input);
                break;
            }
            case SDL_EVENT_TEXT_INPUT: {
                InputEvent input{};
                input.kind = InputEvent::Kind::TextInput;
                input.text = event.text.text;
                model.handle_event(input);
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL: {
                InputEvent input{};
                input.kind     = InputEvent::Kind::Scroll;
                input.scroll_y = event.wheel.y;
                model.handle_event(input);
                break;
            }
            default: break;
            }
        }

        const Uint64 now = SDL_GetTicks();
        const double delta_time =
            static_cast<double>(now - last_ticks) / 1000.0;
        last_ticks = now;

        model.check_auto_lock();

        int output_width  = kWindowWidth;
        int output_height = kWindowHeight;
        SDL_GetCurrentRenderOutputSize(sdl, &output_width, &output_height);
        model.arrange(
            static_cast<float>(output_width),
            static_cast<float>(output_height)
        );

        frame_arena.reset();
        DrawList draw_list(&frame_arena, AppModel::kDrawCommandCount);
        model.update(delta_time, &frame_arena);
        model.draw(&draw_list);

        const auto batches = batcher.batch(draw_list);
        SDL_RenderClear(sdl);
        renderer.render(batches);
        SDL_RenderPresent(sdl);

        SDL_Delay(16);
    }

    renderer.shutdown();
    SDL_DestroyRenderer(sdl);
    SDL_DestroyWindow(window);
    TTF_Quit();
    SDL_Quit();
    return 0;
}

} // namespace aus::desktop::ui