#pragma once

#include <aus/desktop/ui/geometry.hpp>
#include <aus/desktop/ui/widget.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace aus::desktop::ui {

/// Platform-independent key codes. The platform adapter (SDL) maps native
/// scancodes onto these; the router only ever sees these values.
///
/// New codes are appended so existing values never shift.
enum class KeyCode : std::uint8_t {
    Unknown = 0,
    Tab,
    Escape,
    Enter,
    Backspace,
    Left,
    Right,
    Up,
    Down,
    Space,
    // Text-editing navigation and deletion keys.
    Delete,
    Home,
    End,
    // Letters bound to keyboard shortcuts (Ctrl+A/C/V/X). Only these letters
    // are mapped to key codes; every other character arrives as TextInput.
    A,
    C,
    V,
    X,
};

/// A raw input event before routing. Positions are in UI coordinates; `text`
/// points into caller-owned storage that must outlive the event.
struct InputEvent {
    enum class Kind : std::uint8_t {
        PointerMove,
        PointerDown,
        PointerUp,
        PointerCancel,
        KeyDown,
        KeyUp,
        TextInput,
        /// In-progress IME composition text; the committed text still arrives
        /// as TextInput. Routed like TextInput, tagged separately so the owner
        /// can replace the previous composition instead of appending.
        TextEditing,
        Scroll,
        Tick,
    };

    Kind kind = Kind::Tick;
    Vec2 position{};
    KeyCode key = KeyCode::Unknown;
    std::string_view text;
    // Modifier state for key events; `repeat` marks an OS auto-repeat of a
    // held key.
    bool shift        = false;
    bool ctrl         = false;
    bool alt          = false;
    bool repeat       = false;
    double delta_time = 0.0;
    /// Wheel delta in notches; positive scrolls up / toward earlier content.
    double scroll_y   = 0.0;
};

/// Kinds of action the router emits. Widgets never hold callbacks; the app
/// drains the command queue and reacts to these.
enum class UiActionKind : std::uint8_t {
    Activated,
    Pressed,
    Dragged,
    FocusChanged,
    KeyPressed,
    KeyReleased,
    TextInput,
    /// In-progress IME composition text; see `InputEvent::Kind::TextEditing`.
    TextEditing,
};

/// An action emitted by the `InputRouter` in response to an input event.
struct UiAction {
    UiActionKind kind = UiActionKind::Activated;
    WidgetId widget   = kNoWidget;
    std::string_view text;          // TextInput / TextEditing
    KeyCode key = KeyCode::Unknown; // Key events
    Vec2 position{};                // Pressed / Dragged
    bool shift  = false;            // Key events
    bool ctrl   = false;
    bool alt    = false;
    bool repeat = false;
};

/// A bounded, allocation-free queue of `UiAction`s. Emits are dropped once
/// full.
class CommandQueue {
public:
    static constexpr std::size_t kMaxPending = 64;

    void emit(UiAction action) noexcept {
        if (count_ >= kMaxPending) {
            return;
        }
        actions_[count_++] = action;
    }

    [[nodiscard]] std::span<const UiAction> pending() const noexcept {
        return {actions_, count_};
    }

    /// Removes and returns the oldest action; false when the queue is empty.
    bool pop(UiAction &out) noexcept {
        if (count_ == 0) {
            return false;
        }
        out = actions_[0];
        for (std::size_t index = 0; index + 1 < count_; ++index) {
            actions_[index] = actions_[index + 1];
        }
        --count_;
        return true;
    }

    void clear() noexcept { count_ = 0; }

    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0; }

private:
    UiAction actions_[kMaxPending]{};
    std::size_t count_ = 0;
};

/// Routes input events to widgets using stable ids, pointer capture, hover and
/// focus state, and emits actions through a `CommandQueue` instead of
/// per-widget callbacks.
///
/// The router borrows the widget tree rooted at `root`; it is rebuilt together
/// with the screen. Hit testing walks containers back-to-front so the topmost
/// interactive widget under the pointer wins.
class InputRouter {
public:
    explicit InputRouter(Widget *root) noexcept
        : root_(root) {}

    /// Routes one event and refreshes every interactive widget's visual state.
    void handle(const InputEvent &event);

    /// Moves focus to the next / previous focusable widget, wrapping around.
    void focus_next();
    void focus_previous();
    /// Moves focus to the enabled focusable widget with `id`, if present.
    /// Emits `FocusChanged` when focus moved; returns whether it was found.
    bool focus(WidgetId id);

    /// Clears hover, focus, and capture (for example when the screen rebuilds).
    void reset() noexcept {
        hover_widget_   = nullptr;
        focus_widget_   = nullptr;
        capture_widget_ = nullptr;
        dragging_       = false;
    }

    [[nodiscard]] WidgetId hovered() const noexcept {
        return hover_widget_ != nullptr ? hover_widget_->id() : kNoWidget;
    }
    [[nodiscard]] WidgetId focused() const noexcept {
        return focus_widget_ != nullptr ? focus_widget_->id() : kNoWidget;
    }
    [[nodiscard]] WidgetId captured() const noexcept {
        return capture_widget_ != nullptr ? capture_widget_->id() : kNoWidget;
    }

    [[nodiscard]] CommandQueue &commands() noexcept { return commands_; }
    [[nodiscard]] const CommandQueue &commands() const noexcept {
        return commands_;
    }

private:
    void on_pointer_move(const InputEvent &event);
    void on_pointer_down(const InputEvent &event);
    void on_pointer_up(const InputEvent &event);
    void on_key(const InputEvent &event);
    void on_text(const InputEvent &event, UiActionKind action_kind);
    void move_focus(int direction);
    void refresh_states();

    /// The widget that should be hovered at `point`, or nullptr.
    Widget *hover_target_at(Vec2 point) const;
    /// Recursively resolves the visual state of every interactive widget.
    void refresh_widget(Widget *widget);

    static constexpr std::size_t kMaxFocusables = 128;

    Widget *root_           = nullptr;
    Widget *hover_widget_   = nullptr;
    Widget *focus_widget_   = nullptr;
    Widget *capture_widget_ = nullptr;
    bool dragging_          = false;
    CommandQueue commands_;
};

} // namespace aus::desktop::ui