#include <aus/desktop/ui/application.hpp>

#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/ui/app_model.hpp>
#include <aus/desktop/ui/event_loop_measurement.hpp>
#include <aus/desktop/ui/loop_scheduler.hpp>
#include <aus/desktop/version.hpp>

#include "sdl_renderer.hpp"
#include "window_chrome.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_dialog.h>
#include <SDL3_ttf/SDL_ttf.h>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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

/// The current process id. Measurement runs name their temporary vault after
/// it so concurrent runs never share — or delete — each other's file.
std::uint64_t current_process_id() {
#if defined(_WIN32)
    return static_cast<std::uint64_t>(::_getpid());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

KeyCode map_scancode(SDL_Scancode scancode) {
    switch (scancode) {
    case SDL_SCANCODE_TAB:       return KeyCode::Tab;
    case SDL_SCANCODE_ESCAPE:    return KeyCode::Escape;
    case SDL_SCANCODE_RETURN:
    case SDL_SCANCODE_RETURN2:
    case SDL_SCANCODE_KP_ENTER:  return KeyCode::Enter;
    case SDL_SCANCODE_BACKSPACE: return KeyCode::Backspace;
    case SDL_SCANCODE_DELETE:    return KeyCode::Delete;
    case SDL_SCANCODE_HOME:      return KeyCode::Home;
    case SDL_SCANCODE_END:       return KeyCode::End;
    case SDL_SCANCODE_LEFT:      return KeyCode::Left;
    case SDL_SCANCODE_RIGHT:     return KeyCode::Right;
    case SDL_SCANCODE_UP:        return KeyCode::Up;
    case SDL_SCANCODE_DOWN:      return KeyCode::Down;
    case SDL_SCANCODE_SPACE:     return KeyCode::Space;
    // Letters bound to keyboard shortcuts (Ctrl+A/C/V/X); other characters
    // reach the app as text input events.
    case SDL_SCANCODE_A: return KeyCode::A;
    case SDL_SCANCODE_C: return KeyCode::C;
    case SDL_SCANCODE_V: return KeyCode::V;
    case SDL_SCANCODE_X: return KeyCode::X;
    default:             return KeyCode::Unknown;
    }
}

/// Fills the modifier and repeat state of a key event from an SDL key event.
void fill_key_modifiers(
    aus::desktop::ui::InputEvent &input,
    const SDL_KeyboardEvent &key
) {
    input.shift  = (key.mod & SDL_KMOD_SHIFT) != 0;
    input.ctrl   = (key.mod & SDL_KMOD_CTRL) != 0;
    input.alt    = (key.mod & SDL_KMOD_ALT) != 0;
    input.repeat = key.repeat != 0;
}

/// One backup file-dialog filter. SDL requires the filter array to stay valid
/// until the dialog callback fires (possibly on another thread), so this is a
/// namespace-scope object with static storage rather than a stack temporary.
const SDL_DialogFileFilter kBackupFilters[] = {
    {"Aus backup (*.ausb)", "ausb"},
};
constexpr int kBackupFilterCount =
    static_cast<int>(sizeof(kBackupFilters) / sizeof(kBackupFilters[0]));

/// A dialog result waiting to be drained on the main thread.
struct QueuedDialogResult {
    std::uint64_t request_id;
    aus::desktop::ui::FileDialogResult result;
};

/// SDL invokes the dialog callback possibly from a non-main thread, so results
/// are parked here under a mutex and drained by the main loop, which is the
/// only thread allowed to touch the AppModel.
std::mutex g_dialog_mutex;
std::vector<QueuedDialogResult> g_dialog_results;

/// The request id of the dialog currently in flight. The model permits only one
/// pending file dialog at a time and launches the next only after the previous
/// result has been processed, so this single value is always the id the next
/// callback should report. It is atomic because SDL may run the callback on a
/// different thread than the one that opened the dialog.
std::atomic<std::uint64_t> g_current_dialog_request_id{0};

/// The application event type that wakes the event loop when a file dialog
/// finishes. The dialog callback is a C function pointer (no capture) running
/// on a native thread, so it reads the type from here; run() stores it from
/// SDL_RegisterEvents before any dialog is shown. Zero means "not set yet".
std::atomic<Uint32> g_dialog_wake_event{0};

void SDLCALL backup_dialog_callback(
    void *userdata,
    const char *const *filelist,
    int filter
) {
    (void)userdata;
    (void)filter;
    const std::uint64_t request_id = g_current_dialog_request_id.load();
    aus::desktop::ui::FileDialogResult result;
    if (filelist == nullptr) {
        result.kind       = aus::desktop::ui::FileDialogResultKind::Failed;
        const char *error = SDL_GetError();
        result.error      = error != nullptr ? error : "File dialog failed.";
    } else if (filelist[0] == nullptr) {
        result.kind = aus::desktop::ui::FileDialogResultKind::Cancelled;
    } else {
        result.kind = aus::desktop::ui::FileDialogResultKind::Selected;
        result.path = filelist[0];
    }
    {
        std::lock_guard<std::mutex> lock(g_dialog_mutex);
        g_dialog_results.push_back({request_id, std::move(result)});
    }
    // The event loop may be blocked in SDL_WaitEventTimeout; post a wake event
    // so it drains the queued result promptly instead of waiting out its
    // timeout. SDL_PushEvent is safe to call from this native thread.
    const Uint32 wake = g_dialog_wake_event.load(std::memory_order_relaxed);
    if (wake != 0) {
        SDL_Event wake_event{};
        wake_event.type = static_cast<SDL_EventType>(wake);
        SDL_PushEvent(&wake_event);
    }
}

/// Bridges the borderless-window hit-test callback to the model's top-bar
/// control query, so the window's controls stay clickable while the rest of
/// the top bar drags. Runs on the main thread; reads only.
bool model_is_top_bar_control(void *context, aus::desktop::ui::Vec2 point) {
    auto *model = static_cast<aus::desktop::ui::AppModel *>(context);
    return model != nullptr && model->is_top_bar_control(point);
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
            // Borderless: the app paints its own top bar; drag / resize / snap
            // come from the SDL hit-test chrome installed below.
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_BORDERLESS,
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
    // Measurement mode (AUS_MEASURE set) drives a fixed sampling sequence and
    // exits. It runs against a fresh temporary vault so the creation screen is
    // shown deterministically: nothing is scheduled, so the only wakeups are
    // the loop's own and the injected latency probes.
    const char *measure_env = SDL_getenv("AUS_MEASURE");
    const bool measuring    = measure_env != nullptr && measure_env[0] != '\0';

    std::filesystem::path vault_path =
        std::filesystem::path(vault_directory) / "vault.aus";
    if (measuring) {
        std::error_code ec;
        const std::filesystem::path temp_dir =
            std::filesystem::temp_directory_path(ec);
        if (ec || temp_dir.empty()) {
            // Without a temp directory the vault path would fall back to the
            // working directory, where removing or opening this file could hit
            // something unrelated; abort instead.
            std::fprintf(
                stderr,
                "Measurement mode could not resolve a temporary directory.\n"
            );
            SDL_DestroyRenderer(sdl);
            SDL_DestroyWindow(window);
            TTF_Quit();
            SDL_Quit();
            return 1;
        }
        // An isolated, per-process path: concurrent measurement runs never
        // share or remove each other's vault, and the stale file removed here
        // (if any) belongs to this process, not to another run.
        vault_path = temp_dir / ("aus-event-loop-measure-" +
                                 std::to_string(current_process_id()) + ".aus");
        std::error_code ignored;
        std::filesystem::remove(vault_path, ignored);
    }

    application::FileVaultStore store(vault_path);
    application::VaultService vault(store);
    AppModel model(vault, ThemeMode::Light, {}, {}, [](std::string_view text) {
        const std::string owned(text);
        return SDL_SetClipboardText(owned.c_str());
    });

    // Bridge the model's backup flows to SDL's native file dialogs. The
    // in-flight request id is recorded in an atomic the callback reads (the
    // model never has two dialogs pending at once); results land on the
    // mutex-protected queue and are drained on the main thread below.
    model.set_file_dialog_launcher(
        [window](std::uint64_t request_id, FileDialogKind kind) {
            g_current_dialog_request_id.store(request_id);
            if (kind == FileDialogKind::SaveBackup) {
                SDL_ShowSaveFileDialog(
                    backup_dialog_callback,
                    nullptr,
                    window,
                    kBackupFilters,
                    kBackupFilterCount,
                    "aus-backup.ausb"
                );
            } else {
                SDL_ShowOpenFileDialog(
                    backup_dialog_callback,
                    nullptr,
                    window,
                    kBackupFilters,
                    kBackupFilterCount,
                    nullptr,
                    false
                );
            }
        }
    );

    // Window controls are executed by the host, which owns the native window:
    // minimize calls SDL directly; close posts a quit event that stops the
    // loop on its next drain.
    model.set_window_control_handler([window](WindowControlCommand command) {
        switch (command) {
        case WindowControlCommand::Minimize: SDL_MinimizeWindow(window); break;
        case WindowControlCommand::Close:    {
            SDL_Event quit{};
            quit.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&quit);
            break;
        }
        }
    });

    // Borderless chrome: the top bar drags the window, the edges resize it,
    // and the top bar's controls stay clickable. Hit-testing geometry is in
    // window coordinates, the same space the model lays out in. The query and
    // the model both outlive the window, so the callback's reads stay valid.
    WindowChromeQuery chrome_query{};
    chrome_query.top_bar_height   = AppModel::top_bar_height();
    chrome_query.resize_border    = 8.0F;
    chrome_query.is_control_point = &model_is_top_bar_control;
    chrome_query.control_context  = &model;
    if (!enable_borderless_chrome(window, &chrome_query)) {
        // Without hit-test support the borderless window could not be dragged
        // or resized, so restore the native frame and keep it usable.
        std::fprintf(
            stderr,
            "Warning: window hit-testing is unavailable; keeping the native "
            "window frame.\n"
        );
        SDL_SetWindowBordered(window, true);
    }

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

    // Paste reads the system clipboard; SDL hands back an owned UTF-8 string
    // that must be freed with SDL_free.
    model.set_clipboard_reader([]() -> std::optional<std::string> {
        char *text = SDL_GetClipboardText();
        if (text == nullptr) {
            return std::nullopt;
        }
        std::string result(text);
        SDL_free(text);
        return result;
    });
    // Caret and selection geometry need the renderer's font metrics.
    model.set_text_measurer(
        [&renderer](vars::TextStyleId style, std::string_view text) {
            return renderer.measure_text(style, text);
        }
    );

    // Two application-defined event types: a latency probe for the measurement
    // harness, and a wake the file-dialog thread posts so the loop drains its
    // result instead of staying blocked in SDL_WaitEventTimeout.
    const Uint32 user_event_base = SDL_RegisterEvents(2);
    if (user_event_base == 0 && measuring) {
        // Measurement mode cannot deliver latency probes without a valid probe
        // event; fail instead of exiting successfully with missing samples.
        std::fprintf(stderr, "SDL could not allocate event types.\n");
        renderer.shutdown();
        SDL_DestroyRenderer(sdl);
        SDL_DestroyWindow(window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }
    const SDL_EventType measure_event =
        static_cast<SDL_EventType>(user_event_base);
    const SDL_EventType dialog_wake_event =
        static_cast<SDL_EventType>(user_event_base + 1);
    // A zero base means allocation failed (only possible outside measurement
    // mode here): leave the wake event unset so the dialog callback posts no
    // wake and results drain on the next loop wake instead.
    g_dialog_wake_event.store(
        user_event_base == 0 ? 0 : user_event_base + 1,
        std::memory_order_relaxed
    );

    // Measurement mode: a synthetic user event carries the latency probe so
    // the loop can correlate an injection with the frame that follows it.
    std::optional<EventLoopMeasurement> measurement;
    std::ofstream measure_out;
    if (measuring) {
        const SDL_EventType probe_event = measure_event;
        measurement.emplace(
            EventLoopMeasurement::Config{},
            [] { return static_cast<std::int64_t>(SDL_GetTicks()); },
            [probe_event] {
                SDL_Event event{};
                event.type = probe_event;
                SDL_PushEvent(&event);
            },
            [] { return process_cpu_seconds(); }
        );
        const char *out_path = SDL_getenv("AUS_MEASURE_OUT");
        const std::string resolved =
            out_path != nullptr && out_path[0] != '\0'
                ? std::string(out_path)
                : std::string("aus-event-loop-measurements.jsonl");
        measure_out.open(resolved, std::ios::out | std::ios::trunc);
        if (!measure_out) {
            // Without a writable output the run would collect no samples yet
            // still report success; fail loudly so automation cannot mistake
            // it for a completed experiment.
            std::fprintf(stderr, "Could not open measurement output.\n");
            renderer.shutdown();
            SDL_DestroyRenderer(sdl);
            SDL_DestroyWindow(window);
            TTF_Quit();
            SDL_Quit();
            return 1;
        }
    }

    FrameArena frame_arena(kFrameArenaBytes);
    DrawBatcher batcher(&frame_arena);

    bool running = true;

    // Wakes the loop on input/window events or on the scheduler's 1 Hz
    // boundary; a wake that finds neither an event nor scheduled work renders
    // nothing, so an idle UI does no periodic drawing.
    LoopScheduler scheduler([] {
        return static_cast<std::int64_t>(SDL_GetTicks());
    });

    // Routes one SDL event. The measurement probe and the dialog wake are
    // handled here; real input goes to the model; window events (resize,
    // expose, focus, DPI) fall through to the render decision, which redraws
    // on any event. Quit stops the loop.
    auto handle_sdl_event = [&](const SDL_Event &event) {
        if (measurement && event.type == measure_event) {
            // A latency probe was dequeued; mark it so the frame that follows
            // closes the sample.
            measurement->note_input(static_cast<std::int64_t>(SDL_GetTicks()));
            return;
        }
        if (event.type == dialog_wake_event) {
            // The dialog thread queued a result; the drain below applies it.
            return;
        }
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
            InputEvent input{};
            input.kind = InputEvent::Kind::KeyDown;
            input.key  = map_scancode(event.key.scancode);
            fill_key_modifiers(input, event.key);
            model.handle_event(input);
            break;
        }
        case SDL_EVENT_KEY_UP: {
            InputEvent input{};
            input.kind = InputEvent::Kind::KeyUp;
            input.key  = map_scancode(event.key.scancode);
            fill_key_modifiers(input, event.key);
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
        case SDL_EVENT_TEXT_EDITING: {
            InputEvent input{};
            input.kind = InputEvent::Kind::TextEditing;
            input.text = event.edit.text;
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
    };

    // Arranges, updates, draws, and presents one frame, then tells the
    // measurement harness the frame was presented (it ignores this unless a
    // latency probe is pending).
    auto render_frame = [&](double delta_time) {
        int window_width  = kWindowWidth;
        int window_height = kWindowHeight;
        SDL_GetWindowSize(window, &window_width, &window_height);
        if (window_width <= 0 || window_height <= 0) {
            window_width  = kWindowWidth;
            window_height = kWindowHeight;
        }
        int output_width  = window_width;
        int output_height = window_height;
        SDL_GetRenderOutputSize(sdl, &output_width, &output_height);
        if (output_width <= 0 || output_height <= 0) {
            output_width  = window_width;
            output_height = window_height;
        }
        // The model lays out in window coordinates, matching pointer events
        // and window hit-testing; scale drawing to the renderer's output
        // pixels, which differ on high-pixel-density displays.
        SDL_SetRenderScale(
            sdl,
            static_cast<float>(output_width) / static_cast<float>(window_width),
            static_cast<float>(output_height) /
                static_cast<float>(window_height)
        );
        model.arrange(
            static_cast<float>(window_width),
            static_cast<float>(window_height)
        );

        frame_arena.reset();
        DrawList draw_list(&frame_arena, AppModel::kDrawCommandCount);
        model.update(delta_time, &frame_arena);
        model.draw(&draw_list);

        const auto batches = batcher.batch(draw_list);
        SDL_RenderClear(sdl);
        renderer.render(batches);
        SDL_RenderPresent(sdl);

        if (measurement && !measurement->complete()) {
            measurement->note_frame(static_cast<std::int64_t>(SDL_GetTicks()));
        }
    };

    // Draw the first frame immediately so the window is not blank while the
    // loop waits for events.
    render_frame(0.0);

    Uint64 last_ticks             = SDL_GetTicks();
    bool measurement_write_failed = false;
    while (running) {
        const std::int64_t timeout_ms = scheduler.next_timeout_ms();
        SDL_Event event{};
        const bool got_event =
            SDL_WaitEventTimeout(&event, static_cast<Sint32>(timeout_ms));
        if (got_event) {
            handle_sdl_event(event);
            while (SDL_PollEvent(&event)) {
                handle_sdl_event(event);
            }
        }

        // Drain any file-dialog results the native dialog thread queued. This
        // is the only place the model is touched off the event handlers, and
        // it runs on the main thread, so it is safe to mutate the model here.
        std::vector<QueuedDialogResult> drained;
        {
            std::lock_guard<std::mutex> lock(g_dialog_mutex);
            drained.swap(g_dialog_results);
        }
        const bool dialogs_drained = !drained.empty();
        for (QueuedDialogResult &queued : drained) {
            model.complete_file_dialog(queued.request_id, queued.result);
        }

        const Uint64 now = SDL_GetTicks();
        const double delta_time =
            static_cast<double>(now - last_ticks) / 1000.0;
        last_ticks = now;

        const bool auto_lock_locked = model.check_auto_lock();

        if (measurement && measurement->tick(static_cast<std::int64_t>(now))) {
            measurement->write(measure_out);
            measure_out.close();
            if (!measure_out) {
                // The destination became unwritable after open (disk full,
                // network error); the samples are incomplete, so the run must
                // not report success.
                std::fprintf(stderr, "Failed to write measurement output.\n");
                measurement_write_failed = true;
            }
            running = false;
        }

        // Render on an event (input, resize, expose, focus, dialog), on the
        // 1 Hz boundary while something is scheduled to refresh, or after the
        // auto-lock rebuilt the screen. An idle wake while nothing is
        // scheduled renders nothing.
        if (running && (got_event || model.has_scheduled_work() ||
                        dialogs_drained || auto_lock_locked)) {
            render_frame(delta_time);
        }
    }

    if (measuring) {
        // Clean up this run's isolated vault file; it belongs to this process.
        std::error_code ignored;
        std::filesystem::remove(vault_path, ignored);
    }

    renderer.shutdown();
    SDL_DestroyRenderer(sdl);
    disable_borderless_chrome(window);
    SDL_DestroyWindow(window);
    TTF_Quit();
    SDL_Quit();
    return measurement_write_failed ? 1 : 0;
}

} // namespace aus::desktop::ui