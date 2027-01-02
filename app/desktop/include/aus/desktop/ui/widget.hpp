#pragma once

#include <aus/desktop/ui/arenas.hpp>
#include <aus/desktop/ui/draw_list.hpp>
#include <aus/desktop/ui/geometry.hpp>
#include <aus/desktop/ui/skins.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace aus::desktop::ui {

/// Stable identifier for a widget within a screen. Assigned by the owner that
/// builds the widget tree; the input router and emitted actions refer to
/// widgets by this id rather than by pointer.
using WidgetId = std::uint32_t;

/// Sentinel for "no widget".
inline constexpr WidgetId kNoWidget = 0;

/// The visual state an interactive widget can be in. `Count` sizes the skin
/// lookup table and must stay last. Index 0 (`Normal`) is the default state.
enum class VisualState : std::uint8_t {
    Normal,
    Hovered,
    Pressed,
    Dragging,
    Disabled,
    Count,
};

/// Capabilities an interactive widget advertises. Used as a bitmask so a widget
/// can combine several with a single value.
enum class InteractionFlag : std::uint8_t {
    Hoverable,
    Pressable,
    Draggable,
    Focusable,
    Count,
};

/// A type-safe bitmask of `InteractionFlag` values.
class InteractionFlags {
public:
    constexpr InteractionFlags() = default;
    constexpr explicit InteractionFlags(std::uint8_t bits) noexcept
        : bits_(bits) {}
    /// Implicitly builds a single-flag set, so a bare `InteractionFlag` can be
    /// passed where an `InteractionFlags` is expected.
    constexpr InteractionFlags(InteractionFlag flag) noexcept
        : bits_(mask(flag)) {}

    [[nodiscard]] constexpr bool has(InteractionFlag flag) const noexcept {
        return (bits_ & mask(flag)) != 0;
    }

    constexpr void set(InteractionFlag flag, bool value = true) noexcept {
        if (value) {
            bits_ |= mask(flag);
        } else {
            bits_ &= static_cast<std::uint8_t>(~mask(flag));
        }
    }

    [[nodiscard]] constexpr InteractionFlags
    operator|(InteractionFlag flag) const noexcept {
        return InteractionFlags(bits_ | mask(flag));
    }
    [[nodiscard]] constexpr InteractionFlags
    operator|(InteractionFlags other) const noexcept {
        return InteractionFlags(bits_ | other.bits_);
    }
    [[nodiscard]] constexpr InteractionFlags
    operator&(InteractionFlags other) const noexcept {
        return InteractionFlags(bits_ & other.bits_);
    }

    [[nodiscard]] constexpr std::uint8_t bits() const noexcept { return bits_; }

    friend constexpr bool
    operator==(InteractionFlags lhs, InteractionFlags rhs) noexcept {
        return lhs.bits_ == rhs.bits_;
    }

private:
    static constexpr std::uint8_t mask(InteractionFlag flag) noexcept {
        return static_cast<std::uint8_t>(1U << static_cast<unsigned>(flag));
    }

    std::uint8_t bits_ = 0;
};

/// Combines two individual interaction flags into a flag set, so call sites can
/// write `Flag::A | Flag::B` instead of building an `InteractionFlags` first.
[[nodiscard]] constexpr InteractionFlags
operator|(InteractionFlag lhs, InteractionFlag rhs) noexcept {
    return InteractionFlags{} | lhs | rhs;
}

/// Maximum size a widget is allowed to occupy, passed into `measure`. A
/// negative value means that axis is unconstrained.
struct LayoutConstraints {
    float max_width  = -1.0F;
    float max_height = -1.0F;
};

/// Per-frame context handed to `Widget::update`.
struct UpdateContext {
    FrameArena *scratch = nullptr;
    double delta_time   = 0.0;
};

/// Context handed to `Widget::draw` for emitting draw commands.
struct DrawContext {
    DrawList *draw_list            = nullptr;
    const ResourceArena *resources = nullptr;
};

/// Clamp a measured size to the available constraints.
inline Vec2 clamp_size(const Vec2 &size, const LayoutConstraints &constraints) {
    Vec2 result = size;
    if (constraints.max_width >= 0.0F && result.x > constraints.max_width) {
        result.x = constraints.max_width;
    }
    if (constraints.max_height >= 0.0F && result.y > constraints.max_height) {
        result.y = constraints.max_height;
    }
    return result;
}

/// The abstract widget contract.
///
/// Widgets are allocated from a `ScreenArena` and must therefore be trivially
/// destructible and must not own heap resources: they hold ids, handles, views,
/// and pointers, never SDL resources or owning strings. The lifecycle is
/// `measure` (preferred size) -> `arrange` (final bounds and child layout) ->
/// `update` (per-frame logic) -> `draw` (emit commands).
class Widget {
public:
    Widget(const Widget &)            = delete;
    Widget &operator=(const Widget &) = delete;
    Widget &operator=(Widget &&)      = delete;
    Widget(Widget &&)                 = delete;

    virtual ~Widget() = default;

    [[nodiscard]] WidgetId id() const noexcept { return id_; }
    void set_id(WidgetId id) noexcept { id_ = id; }

    [[nodiscard]] Rect bounds() const noexcept { return bounds_; }
    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    void set_enabled(bool enabled) noexcept { enabled_ = enabled; }

    /// Returns the preferred size for this widget under `constraints`.
    virtual Vec2 measure(const LayoutConstraints &constraints) = 0;
    /// Sets the final bounds and lays out children.
    virtual void arrange(Rect bounds)                          = 0;
    /// Runs per-frame logic.
    virtual void update(const UpdateContext &context)          = 0;
    /// Emits draw commands.
    virtual void draw(const DrawContext &context) const        = 0;

    /// True when the widget accepts pointer/keyboard interaction.
    virtual bool is_interactive() const noexcept { return false; }
    /// The interaction flags, or an empty set for non-interactive widgets.
    virtual InteractionFlags interaction_flags() const noexcept {
        return InteractionFlags{};
    }
    /// Applies a resolved visual state; a no-op for non-interactive widgets.
    virtual void apply_interaction_state(VisualState state) noexcept {
        (void)state;
    }
    /// Child widgets in paint order; empty for leaf widgets.
    virtual std::span<Widget *> children_span() noexcept { return {}; }

protected:
    Widget() = default;

    WidgetId id_ = kNoWidget;
    Rect bounds_{};
    bool enabled_ = true;
};

/// A non-interactive leaf widget (spacer, static swatch, or simple surface).
class StaticWidget : public Widget {
public:
    Vec2 measure(const LayoutConstraints &constraints) override {
        return clamp_size(preferred_size_, constraints);
    }
    void arrange(Rect bounds) override { bounds_ = bounds; }
    void update(const UpdateContext &context) override { (void)context; }
    void draw(const DrawContext &context) const override {
        if (enabled_ && context.draw_list != nullptr &&
            background_.alpha != 0) {
            context.draw_list
                ->add_solid_rect(bounds_, background_, corner_radius_);
        }
    }

    void set_preferred_size(Vec2 size) noexcept { preferred_size_ = size; }
    void set_background(Color color) noexcept { background_ = color; }
    void set_corner_radius(float radius) noexcept { corner_radius_ = radius; }

protected:
    Vec2 preferred_size_{};
    Color background_{0, 0, 0, 0};
    float corner_radius_ = 0.0F;
};

/// An interactive leaf or composite widget. Owns an `InteractionFlags` bitmask,
/// a resolved `VisualState`, and a `StateSkins<VisualState>` lookup table. The
/// focus ring is drawn separately as an overlay (see `FocusRing`), not here.
class InteractiveWidget : public Widget {
public:
    Vec2 measure(const LayoutConstraints &constraints) override {
        return clamp_size(preferred_size_, constraints);
    }
    void arrange(Rect bounds) override { bounds_ = bounds; }
    void update(const UpdateContext &context) override { (void)context; }
    void draw(const DrawContext &context) const override {
        if (context.draw_list == nullptr) {
            return;
        }
        const VisualState effective = enabled_ ? state_ : VisualState::Disabled;
        const Skin &skin            = skins_.resolve(effective);
        if (skin.background.alpha != 0) {
            context.draw_list
                ->add_solid_rect(bounds_, skin.background, skin.corner_radius);
        }
    }

    bool is_interactive() const noexcept override { return true; }
    InteractionFlags interaction_flags() const noexcept override {
        return flags_;
    }
    void apply_interaction_state(VisualState state) noexcept override {
        state_ = state;
    }

    [[nodiscard]] VisualState state() const noexcept { return state_; }
    void set_state(VisualState state) noexcept { state_ = state; }

    [[nodiscard]] InteractionFlags flags() const noexcept { return flags_; }
    void set_flags(InteractionFlags flags) noexcept { flags_ = flags; }
    void set_flag(InteractionFlag flag, bool value = true) noexcept {
        flags_.set(flag, value);
    }
    [[nodiscard]] bool has_flag(InteractionFlag flag) const noexcept {
        return flags_.has(flag);
    }

    [[nodiscard]] const StateSkins<VisualState> &skins() const noexcept {
        return skins_;
    }
    [[nodiscard]] StateSkins<VisualState> &skins() noexcept { return skins_; }

    void set_preferred_size(Vec2 size) noexcept { preferred_size_ = size; }

protected:
    Vec2 preferred_size_{};
    InteractionFlags flags_{};
    VisualState state_ = VisualState::Normal;
    StateSkins<VisualState> skins_{};
};

/// A widget that owns and lays out child widgets in a vertical stack.
/// Containers are structural; interactivity comes from their children.
class Container : public Widget {
public:
    static constexpr std::size_t kMaxChildren = 64;

    Vec2 measure(const LayoutConstraints &constraints) override {
        float max_width    = 0.0F;
        float total_height = 0.0F;
        const float available_width =
            constraints.max_width >= 0.0F
                ? constraints.max_width - 2.0F * padding_
                : -1.0F;
        const float available_height =
            constraints.max_height >= 0.0F
                ? constraints.max_height - 2.0F * padding_
                : -1.0F;
        std::size_t visible_count = 0;
        for (std::size_t index = 0; index < child_count_; ++index) {
            const Vec2 child_size = children_[index]->measure(
                LayoutConstraints{available_width, available_height}
            );
            max_width = std::max(max_width, child_size.x);
            // A zero-height child (for example an empty inline message) is
            // not visible, so it must not reserve space or a gap.
            if (child_size.y > 0.0F) {
                total_height += child_size.y;
                ++visible_count;
            }
        }
        if (visible_count > 1) {
            total_height += gap_ * static_cast<float>(visible_count - 1);
        }
        return clamp_size(
            Vec2{max_width + 2.0F * padding_, total_height + 2.0F * padding_},
            constraints
        );
    }

    void arrange(Rect bounds) override {
        bounds_                    = bounds;
        const float content_x      = bounds.x + padding_;
        const float content_width  = bounds.width - 2.0F * padding_;
        const float content_height = bounds.height - 2.0F * padding_;
        float cursor_y             = bounds.y + padding_;
        bool has_visible_child     = false;
        for (std::size_t index = 0; index < child_count_; ++index) {
            Widget *child         = children_[index];
            const Vec2 child_size = child->measure(
                LayoutConstraints{content_width, content_height}
            );
            if (child_size.y > 0.0F) {
                if (has_visible_child) {
                    cursor_y += gap_;
                }
                has_visible_child = true;
            }
            child->arrange(
                Rect{content_x, cursor_y, content_width, child_size.y}
            );
            cursor_y += child_size.y;
        }
    }

    void update(const UpdateContext &context) override {
        for (std::size_t index = 0; index < child_count_; ++index) {
            children_[index]->update(context);
        }
    }

    void draw(const DrawContext &context) const override {
        for (std::size_t index = 0; index < child_count_; ++index) {
            children_[index]->draw(context);
        }
    }

    std::span<Widget *> children_span() noexcept override {
        return {children_, child_count_};
    }

    bool add_child(Widget *child) noexcept {
        if (child == nullptr || child_count_ >= kMaxChildren) {
            return false;
        }
        children_[child_count_++] = child;
        return true;
    }

    /// Removes every child without touching the arena; used by screens that
    /// re-populate a bounded slot list on search or paging changes.
    void clear_children() noexcept { child_count_ = 0; }

    [[nodiscard]] std::size_t child_count() const noexcept {
        return child_count_;
    }

    /// Vertical space inserted between consecutive children.
    void set_gap(float gap) noexcept { gap_ = gap; }
    [[nodiscard]] float gap() const noexcept { return gap_; }

    /// Uniform inset between the container edge and its children.
    void set_padding(float padding) noexcept { padding_ = padding; }
    [[nodiscard]] float padding() const noexcept { return padding_; }

private:
    Widget *children_[kMaxChildren]{};
    std::size_t child_count_ = 0;
    float gap_               = 0.0F;
    float padding_           = 0.0F;
};

/// Lays children out side by side. Non-stretch children keep their measured
/// width; stretch children share the remaining width equally. All children are
/// arranged to the row's height so labels, fields, and buttons align.
class HorizontalContainer : public Widget {
public:
    static constexpr std::size_t kMaxChildren = 16;

    Vec2 measure(const LayoutConstraints &constraints) override {
        float fixed_width = 0.0F;
        float max_height  = 0.0F;
        for (std::size_t index = 0; index < child_count_; ++index) {
            const Vec2 child_size =
                children_[index]->measure(LayoutConstraints{-1.0F, -1.0F});
            max_height = std::max(max_height, child_size.y);
            if (!stretch_[index]) {
                fixed_width += child_size.x;
            }
        }
        float total_width = fixed_width + 2.0F * padding_;
        if (child_count_ > 1) {
            total_width += gap_ * static_cast<float>(child_count_ - 1);
        }
        return clamp_size(
            Vec2{total_width, max_height + 2.0F * padding_},
            constraints
        );
    }

    void arrange(Rect bounds) override {
        bounds_                    = bounds;
        const float content_x      = bounds.x + padding_;
        const float content_width  = bounds.width - 2.0F * padding_;
        const float content_y      = bounds.y + padding_;
        const float content_height = bounds.height - 2.0F * padding_;

        float fixed_width         = 0.0F;
        std::size_t stretch_count = 0;
        float widths[kMaxChildren]{};
        for (std::size_t index = 0; index < child_count_; ++index) {
            if (stretch_[index]) {
                ++stretch_count;
            } else {
                widths[index]  = children_[index]
                                     ->measure(LayoutConstraints{-1.0F, -1.0F})
                                     .x;
                fixed_width   += widths[index];
            }
        }

        const float gaps = child_count_ > 1
                               ? gap_ * static_cast<float>(child_count_ - 1)
                               : 0.0F;
        float remaining  = content_width - fixed_width - gaps;
        if (remaining < 0.0F) {
            remaining = 0.0F;
        }
        if (stretch_count > 0) {
            const float share = remaining / static_cast<float>(stretch_count);
            std::size_t last  = child_count_;
            for (std::size_t index = 0; index < child_count_; ++index) {
                if (stretch_[index]) {
                    widths[index] = share;
                    last          = index;
                }
            }
            widths[last] +=
                remaining - share * static_cast<float>(stretch_count);
        }

        float cursor_x = content_x;
        for (std::size_t index = 0; index < child_count_; ++index) {
            children_[index]->arrange(
                Rect{cursor_x, content_y, widths[index], content_height}
            );
            cursor_x += widths[index] + gap_;
        }
    }

    void update(const UpdateContext &context) override {
        for (std::size_t index = 0; index < child_count_; ++index) {
            children_[index]->update(context);
        }
    }

    void draw(const DrawContext &context) const override {
        for (std::size_t index = 0; index < child_count_; ++index) {
            children_[index]->draw(context);
        }
    }

    std::span<Widget *> children_span() noexcept override {
        return {children_, child_count_};
    }

    bool add_child(Widget *child, bool stretch = false) noexcept {
        if (child == nullptr || child_count_ >= kMaxChildren) {
            return false;
        }
        children_[child_count_] = child;
        stretch_[child_count_]  = stretch;
        ++child_count_;
        return true;
    }

    [[nodiscard]] std::size_t child_count() const noexcept {
        return child_count_;
    }
    void set_gap(float gap) noexcept { gap_ = gap; }
    [[nodiscard]] float gap() const noexcept { return gap_; }
    void set_padding(float padding) noexcept { padding_ = padding; }
    [[nodiscard]] float padding() const noexcept { return padding_; }

private:
    Widget *children_[kMaxChildren]{};
    bool stretch_[kMaxChildren]{};
    std::size_t child_count_ = 0;
    float gap_               = 0.0F;
    float padding_           = 0.0F;
};

} // namespace aus::desktop::ui