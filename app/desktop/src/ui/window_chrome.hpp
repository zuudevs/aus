#pragma once

#include <aus/desktop/ui/geometry.hpp>

#include <SDL3/SDL.h>

namespace aus::desktop::ui {

/// Query data the borderless-window hit-test callback reads. It must stay
/// valid — and be safe to read from the callback, which fires on the main
/// thread during window event processing — for as long as hit-testing is
/// enabled. The callback must stay allocation-free.
struct WindowChromeQuery {
    /// Height of the draggable top-bar strip, in window coordinates.
    float top_bar_height                                = 0.0F;
    /// Thickness of the resizable edge band, in window coordinates.
    float resize_border                                 = 8.0F;
    /// Returns true when `point` (window coordinates) lands on a top-bar
    /// control that must stay clickable rather than draggable.
    bool (*is_control_point)(void *context, Vec2 point) = nullptr;
    /// Opaque context handed to `is_control_point`.
    void *control_context                               = nullptr;
};

/// Classifies `point` for borderless hit-testing: top-bar controls stay normal
/// so they remain clickable, the resizable edge band takes precedence over the
/// drag strip, and the rest of the top bar drags the window. `point` and
/// `window_size` are both in window coordinates, the same space as the model
/// layout and pointer events. Pure and allocation-free so the SDL callback can
/// call it directly; exposed for tests.
[[nodiscard]] SDL_HitTestResult classify_window_hit(
    const WindowChromeQuery &query,
    Vec2 point,
    Vec2 window_size
) noexcept;

/// Enables borderless window chrome: the window drags from its top bar and
/// resizes from its edges while top-bar controls stay clickable, keeping the
/// OS's native snap and system shortcuts. `query` must outlive the window.
/// Returns false (changing nothing) when the platform lacks hit-test support.
bool enable_borderless_chrome(SDL_Window *window, WindowChromeQuery *query);

/// Disables hit-testing previously enabled by `enable_borderless_chrome`.
void disable_borderless_chrome(SDL_Window *window);

} // namespace aus::desktop::ui