#include <aus/desktop/ui/input.hpp>

#include <cstddef>

namespace aus::desktop::ui {

namespace {

/// Returns the topmost enabled interactive widget whose bounds contain `point`,
/// or nullptr. Containers are walked back-to-front so later (topmost) children
/// win, and disabled widgets are skipped so input passes through them.
Widget *hit_test(Widget *widget, Vec2 point) {
    if (widget == nullptr || !widget->bounds().contains(point)) {
        return nullptr;
    }
    const std::span<Widget *> children = widget->children_span();
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
        Widget *hit = hit_test(*it, point);
        if (hit != nullptr) {
            return hit;
        }
    }
    return (widget->is_interactive() && widget->enabled()) ? widget : nullptr;
}

/// Collects focusable interactive widgets in pre-order into `out`, up to `max`.
std::size_t collect_focusable(Widget *widget, Widget **out, std::size_t max) {
    if (widget == nullptr || max == 0) {
        return 0;
    }
    std::size_t count = 0;
    if (widget->is_interactive() && widget->enabled() &&
        widget->interaction_flags().has(InteractionFlag::Focusable)) {
        out[count++] = widget;
    }
    for (Widget *child : widget->children_span()) {
        if (count >= max) {
            break;
        }
        count += collect_focusable(child, out + count, max - count);
    }
    return count;
}

Widget *find_focusable(Widget *widget, WidgetId id) {
    if (widget == nullptr) {
        return nullptr;
    }
    if (widget->id() == id && widget->is_interactive() && widget->enabled() &&
        widget->interaction_flags().has(InteractionFlag::Focusable)) {
        return widget;
    }
    for (Widget *child : widget->children_span()) {
        if (Widget *found = find_focusable(child, id)) {
            return found;
        }
    }
    return nullptr;
}

UiAction make_action(UiActionKind kind, WidgetId widget) {
    UiAction action{};
    action.kind   = kind;
    action.widget = widget;
    return action;
}

} // namespace

Widget *InputRouter::hover_target_at(Vec2 point) const {
    Widget *hit = hit_test(root_, point);
    if (hit != nullptr &&
        hit->interaction_flags().has(InteractionFlag::Hoverable)) {
        return hit;
    }
    return nullptr;
}

void InputRouter::refresh_widget(Widget *widget) {
    if (widget == nullptr) {
        return;
    }
    if (widget->is_interactive()) {
        VisualState state;
        if (!widget->enabled()) {
            state = VisualState::Disabled;
        } else if (widget == capture_widget_ && dragging_) {
            state = VisualState::Dragging;
        } else if (widget == capture_widget_) {
            state = VisualState::Pressed;
        } else if (widget == hover_widget_) {
            state = VisualState::Hovered;
        } else {
            state = VisualState::Normal;
        }
        widget->apply_interaction_state(state);
    }
    for (Widget *child : widget->children_span()) {
        refresh_widget(child);
    }
}

void InputRouter::refresh_states() {
    refresh_widget(root_);
}

void InputRouter::on_pointer_move(const InputEvent &event) {
    if (capture_widget_ != nullptr) {
        if (capture_widget_->interaction_flags().has(
                InteractionFlag::Draggable
            )) {
            dragging_ = true;
            UiAction action =
                make_action(UiActionKind::Dragged, capture_widget_->id());
            action.position = event.position;
            commands_.emit(action);
        }
        return;
    }
    hover_widget_ = hover_target_at(event.position);
}

void InputRouter::on_pointer_down(const InputEvent &event) {
    Widget *hit = hit_test(root_, event.position);
    if (hit == nullptr) {
        focus_widget_ = nullptr;
        return;
    }
    const InteractionFlags flags = hit->interaction_flags();
    if (flags.has(InteractionFlag::Focusable)) {
        focus_widget_ = hit;
        commands_.emit(make_action(UiActionKind::FocusChanged, hit->id()));
    }
    if (flags.has(InteractionFlag::Pressable)) {
        capture_widget_ = hit;
        dragging_       = false;
        commands_.emit(make_action(UiActionKind::Pressed, hit->id()));
    }
}

void InputRouter::on_pointer_up(const InputEvent &event) {
    if (capture_widget_ == nullptr) {
        return;
    }
    const bool was_dragging = dragging_;
    Widget *hit             = hit_test(root_, event.position);
    if (hit == capture_widget_ && !was_dragging) {
        commands_.emit(
            make_action(UiActionKind::Activated, capture_widget_->id())
        );
    }
    capture_widget_ = nullptr;
    dragging_       = false;
    hover_widget_   = hover_target_at(event.position);
}

void InputRouter::on_key(const InputEvent &event) {
    if (event.kind == InputEvent::Kind::KeyDown && event.key == KeyCode::Tab) {
        move_focus(event.shift ? -1 : 1);
        return;
    }
    if (focus_widget_ == nullptr || !focus_widget_->enabled()) {
        return;
    }
    UiAction action{};
    action.kind   = event.kind == InputEvent::Kind::KeyDown
                        ? UiActionKind::KeyPressed
                        : UiActionKind::KeyReleased;
    action.widget = focus_widget_->id();
    action.key    = event.key;
    commands_.emit(action);
}

void InputRouter::on_text(const InputEvent &event) {
    if (focus_widget_ == nullptr || !focus_widget_->enabled()) {
        return;
    }
    UiAction action{};
    action.kind   = UiActionKind::TextInput;
    action.widget = focus_widget_->id();
    action.text   = event.text;
    commands_.emit(action);
}

void InputRouter::move_focus(int direction) {
    Widget *focusables[kMaxFocusables];
    const std::size_t count =
        collect_focusable(root_, focusables, kMaxFocusables);
    if (count == 0) {
        focus_widget_ = nullptr;
        return;
    }

    // `current == count` is the "focus not in the list" sentinel.
    std::size_t current = count;
    for (std::size_t index = 0; index < count; ++index) {
        if (focusables[index] == focus_widget_) {
            current = index;
            break;
        }
    }

    std::size_t next;
    if (current == count) {
        next = direction > 0 ? 0 : count - 1;
    } else if (direction > 0) {
        next = (current + 1) % count;
    } else {
        next = (current + count - 1) % count;
    }

    focus_widget_ = focusables[next];
    commands_.emit(
        make_action(UiActionKind::FocusChanged, focus_widget_->id())
    );
}

void InputRouter::handle(const InputEvent &event) {
    switch (event.kind) {
    case InputEvent::Kind::PointerMove: on_pointer_move(event); break;
    case InputEvent::Kind::PointerDown: on_pointer_down(event); break;
    case InputEvent::Kind::PointerUp:   on_pointer_up(event); break;
    case InputEvent::Kind::PointerCancel:
        capture_widget_ = nullptr;
        dragging_       = false;
        break;
    case InputEvent::Kind::KeyDown:
    case InputEvent::Kind::KeyUp:     on_key(event); break;
    case InputEvent::Kind::TextInput: on_text(event); break;
    case InputEvent::Kind::Scroll:
    case InputEvent::Kind::Tick:      break;
    }
    refresh_states();
}

void InputRouter::focus_next() {
    move_focus(1);
}

void InputRouter::focus_previous() {
    move_focus(-1);
}

bool InputRouter::focus(WidgetId id) {
    Widget *target = find_focusable(root_, id);
    if (target == nullptr) {
        return false;
    }
    if (focus_widget_ != target) {
        focus_widget_ = target;
        commands_.emit(make_action(UiActionKind::FocusChanged, id));
    }
    return true;
}

} // namespace aus::desktop::ui