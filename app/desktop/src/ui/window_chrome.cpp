#include "window_chrome.hpp"

namespace aus::desktop::ui {

namespace {

/// SDL hit-test callback: forwards the window-coordinate point and size to the
/// pure classifier. Runs on the main thread during window event processing and
/// must not allocate.
SDL_HitTestResult SDLCALL
chrome_hit_test(SDL_Window *window, const SDL_Point *point, void *data) {
    const auto *query = static_cast<const WindowChromeQuery *>(data);
    if (query == nullptr || point == nullptr) {
        return SDL_HITTEST_NORMAL;
    }
    // The hit-test area is in window coordinates, the same space as the model's
    // layout and pointer events; pixel dimensions would mismatch on displays
    // where the window-coordinate and pixel sizes differ.
    int window_width  = 0;
    int window_height = 0;
    if (!SDL_GetWindowSize(window, &window_width, &window_height) ||
        window_width <= 0 || window_height <= 0) {
        return SDL_HITTEST_NORMAL;
    }
    return classify_window_hit(
        *query,
        Vec2{static_cast<float>(point->x), static_cast<float>(point->y)},
        Vec2{
            static_cast<float>(window_width),
            static_cast<float>(window_height)
        }
    );
}

} // namespace

SDL_HitTestResult classify_window_hit(
    const WindowChromeQuery &query,
    Vec2 point,
    Vec2 window_size
) noexcept {
    // Top-bar controls stay clickable; the OS must not treat them as caption.
    if (query.is_control_point != nullptr &&
        query.is_control_point(query.control_context, point)) {
        return SDL_HITTEST_NORMAL;
    }

    // Resizable edge band around the window.
    const float b          = query.resize_border;
    const bool near_left   = point.x <= b;
    const bool near_right  = point.x >= window_size.x - b;
    const bool near_top    = point.y <= b;
    const bool near_bottom = point.y >= window_size.y - b;
    if (near_top && near_left) {
        return SDL_HITTEST_RESIZE_TOPLEFT;
    }
    if (near_top && near_right) {
        return SDL_HITTEST_RESIZE_TOPRIGHT;
    }
    if (near_bottom && near_left) {
        return SDL_HITTEST_RESIZE_BOTTOMLEFT;
    }
    if (near_bottom && near_right) {
        return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
    }
    if (near_left) {
        return SDL_HITTEST_RESIZE_LEFT;
    }
    if (near_right) {
        return SDL_HITTEST_RESIZE_RIGHT;
    }
    if (near_top) {
        return SDL_HITTEST_RESIZE_TOP;
    }
    if (near_bottom) {
        return SDL_HITTEST_RESIZE_BOTTOM;
    }

    // The rest of the top bar drags the window (native caption behaviour,
    // which keeps double-click maximize and Win+arrow snap working).
    if (point.y < query.top_bar_height) {
        return SDL_HITTEST_DRAGGABLE;
    }
    return SDL_HITTEST_NORMAL;
}

bool enable_borderless_chrome(SDL_Window *window, WindowChromeQuery *query) {
    if (window == nullptr || query == nullptr) {
        return false;
    }
    return SDL_SetWindowHitTest(window, chrome_hit_test, query);
}

void disable_borderless_chrome(SDL_Window *window) {
    if (window != nullptr) {
        SDL_SetWindowHitTest(window, nullptr, nullptr);
    }
}

} // namespace aus::desktop::ui
