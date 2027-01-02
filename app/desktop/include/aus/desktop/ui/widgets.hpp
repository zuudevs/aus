#pragma once

#include <aus/desktop/ui/theme.hpp>
#include <aus/desktop/ui/widget.hpp>

#include <vars/atlas.hpp>
#include <vars/typography.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>

namespace aus::desktop::ui {

/// A non-interactive text display (titles, hints, inline error messages).
///
/// Text lives in a fixed internal buffer so the widget stays heap-free and
/// trivially destructible like every other arena-allocated widget.
class Label : public StaticWidget {
public:
    static constexpr std::size_t kMaxChars = 256;

    void draw(const DrawContext &context) const override;

    void set_text(std::string_view text) noexcept;
    [[nodiscard]] std::string_view text() const noexcept {
        return {text_, length_};
    }
    void set_text_style(vars::TextStyleId style) noexcept {
        text_style_ = style;
    }
    void set_text_color(Color color) noexcept { color_ = color; }
    void set_text_align(TextAlign align) noexcept { align_ = align; }

private:
    char text_[kMaxChars]{};
    std::size_t length_ = 0;
    vars::TextStyleId text_style_{};
    Color color_{};
    TextAlign align_ = TextAlign::Left;
};

/// A pressable, focusable button with a centered label or icon. The app maps
/// the button's `WidgetId` to an action; pressing it emits an `Activated`
/// action through the router's command queue.
///
/// A button shows either a text label or, when an icon is set, a centered
/// atlas glyph tinted with the resolved skin's foreground. Icon buttons back
/// the borderless window's top-bar controls (theme, lock, minimize, close).
class Button : public InteractiveWidget {
public:
    static constexpr std::size_t kMaxChars = 64;
    /// Icon side as a fraction of the button's shorter side.
    static constexpr float kIconSizeRatio  = 0.5F;

    void draw(const DrawContext &context) const override;

    void set_label(std::string_view label) noexcept;
    [[nodiscard]] std::string_view label() const noexcept {
        return {label_, label_length_};
    }
    void set_text_style(vars::TextStyleId style) noexcept {
        text_style_ = style;
    }
    /// Draws `icon` centered instead of the label, tinted with the resolved
    /// skin's foreground. Takes precedence over the label while set.
    void set_icon(vars::MaterialId icon) noexcept {
        icon_     = icon;
        has_icon_ = true;
    }
    /// Returns the button to label rendering.
    void clear_icon() noexcept { has_icon_ = false; }
    [[nodiscard]] bool has_icon() const noexcept { return has_icon_; }
    [[nodiscard]] vars::MaterialId icon() const noexcept { return icon_; }

private:
    char label_[kMaxChars]{};
    std::size_t label_length_ = 0;
    vars::TextStyleId text_style_{};
    vars::MaterialId icon_{};
    bool has_icon_ = false;
};

/// A single-line text field with optional masking (for passwords), a
/// placeholder, a caret, and a selection. The app routes `TextInput`,
/// `TextEditing`, and key actions to the focused field (`insert_text`,
/// `backspace`, `delete_forward`, caret moves) and reads the value with
/// `text()` on submit.
///
/// The caret (`caret_`) and the selection anchor (`anchor_`) are byte offsets
/// into the UTF-8 value and always sit on code point boundaries; when they
/// differ there is a selection, which the next edit replaces or deletes.
///
/// The field is `Focusable | Draggable` so the router gives it keyboard focus
/// and pointer capture on click (for caret placement and drag selection); the
/// owner marks it focused with `set_focused` each frame so the focus styling
/// renders. The owner draws the caret and selection highlight as an overlay,
/// since positioning them needs font metrics the widget does not have.
class TextField : public InteractiveWidget {
public:
    static constexpr std::size_t kMaxChars = 128;
    static constexpr float kPaddingX       = 12.0F;

    void draw(const DrawContext &context) const override;

    /// Inserts `text` at the caret, replacing any selection, growing the value
    /// up to `kMaxChars`. Control characters are filtered out so the single
    /// line never receives newlines or other non-printable input.
    void insert_text(std::string_view text);
    /// Deletes the selection, or the code point before the caret.
    void backspace();
    /// Deletes the selection, or the code point after the caret.
    void delete_forward();
    /// Deletes the selection, or the word before / after the caret.
    void delete_word_backwards();
    void delete_word_forward();

    /// Moves the caret one code point (or one word when `word` is set); with
    /// `extend` the move extends the selection instead of collapsing it.
    void move_caret(int direction, bool extend, bool word = false);
    /// Moves the caret to the start / end of the value; `extend` selects.
    void move_home(bool extend);
    void move_end(bool extend);
    /// Selects the whole value.
    void select_all();
    /// Sets the selection from `anchor` to `caret`; both offsets clamp to the
    /// value and snap to code point boundaries.
    void set_selection(std::size_t anchor, std::size_t caret);
    /// Deletes the selected range (a no-op without a selection).
    void delete_selection();
    /// Deletes the half-open byte range `[start, end)` while shifting the
    /// caret and selection anchor that pointed past the range, keeping the
    /// user's editing position intact; offsets inside the range clamp to its
    /// start. Used when erasing an IME draft must not move the caret.
    void delete_range_preserving_caret(std::size_t start, std::size_t end);

    /// Pointer caret placement: `offset` is a byte offset into the value.
    /// `begin` collapses the selection at the offset; `extend` moves only the
    /// caret, keeping the anchor (drag selection).
    void begin_pointer_selection(std::size_t offset);
    void extend_pointer_selection(std::size_t offset);

    void clear() noexcept {
        length_ = 0;
        caret_  = 0;
        anchor_ = 0;
    }

    [[nodiscard]] std::string_view text() const noexcept {
        return {text_, length_};
    }
    /// The text as displayed: bullets for masked fields, the value otherwise.
    /// The view points into a member buffer and stays valid until the next
    /// call or the next edit; masked owners use it for caret geometry.
    [[nodiscard]] std::string_view display_text() const;
    [[nodiscard]] std::size_t length() const noexcept { return length_; }
    [[nodiscard]] std::size_t caret() const noexcept { return caret_; }
    [[nodiscard]] std::size_t anchor() const noexcept { return anchor_; }
    [[nodiscard]] bool has_selection() const noexcept {
        return anchor_ != caret_;
    }
    /// The selected range normalized so the start comes first.
    [[nodiscard]] std::pair<std::size_t, std::size_t>
    selection_range() const noexcept;
    /// The selected text (a view into the value; empty without a selection).
    [[nodiscard]] std::string_view selection() const noexcept;
    /// Writes the byte offsets of every code point boundary in `text()`
    /// (ascending, `0` first, `length()` last) into `out`, at most `max`
    /// entries; returns how many were written. Used for pointer hit-testing.
    [[nodiscard]] std::size_t
    code_point_boundaries(std::size_t *out, std::size_t max) const noexcept;

    void set_masked(bool masked) noexcept { masked_ = masked; }
    [[nodiscard]] bool masked() const noexcept { return masked_; }
    void set_focused(bool focused) noexcept { focused_ = focused; }
    [[nodiscard]] bool focused() const noexcept { return focused_; }

    void set_placeholder(std::string_view placeholder) noexcept {
        placeholder_ = placeholder;
    }
    void set_text_style(vars::TextStyleId style) noexcept {
        text_style_ = style;
    }
    [[nodiscard]] vars::TextStyleId text_style() const noexcept {
        return text_style_;
    }
    void set_text_color(Color color) noexcept { color_ = color; }
    void set_placeholder_color(Color color) noexcept {
        placeholder_color_ = color;
    }

private:
    /// Clamps `index` into the value and snaps it to a code point boundary.
    [[nodiscard]] std::size_t snap(std::size_t index) const noexcept;
    /// Deletes the half-open byte range `[start, end)`; both are boundaries.
    void delete_range(std::size_t start, std::size_t end);

    char text_[kMaxChars]{};
    std::size_t length_ = 0;
    std::size_t caret_  = 0;
    std::size_t anchor_ = 0;
    bool masked_        = false;
    bool focused_       = false;
    std::string_view placeholder_;
    vars::TextStyleId text_style_{};
    Color color_{};
    Color placeholder_color_{};
    /// Built in `draw` / `display_text` (hence `mutable`) so the masked text
    /// view stays valid until the renderer consumes the frame; POD keeps the
    /// widget heap-free.
    mutable char mask_buffer_[kMaxChars * 3]{};
};

/// Maps elapsed step progress (0..999 permille) to the atlas countdown frame:
/// 60 when a step starts and 1 just before rollover.
[[nodiscard]] vars::MaterialId
countdown_material(std::uint32_t progress_permille) noexcept;

/// One account row on the account list: issuer, label, formatted TOTP code,
/// monotonic countdown ring, and Copy / Edit / Delete action buttons.
///
/// The row is a composite widget. Its action buttons are exposed through
/// `children_span` so the input router focus and hit-test them, while the row
/// itself paints the card and text. All strings live in fixed buffers, so the
/// row stays heap-free and safe to place in `ScreenArena`.
class AccountRow : public Widget {
public:
    static constexpr std::size_t kIssuerCapacity = 96;
    static constexpr std::size_t kLabelCapacity  = 96;
    static constexpr std::size_t kCodeCapacity   = 16;
    static constexpr float kPreferredHeight      = 76.0F;

    AccountRow();

    Vec2 measure(const LayoutConstraints &constraints) override;
    void arrange(Rect bounds) override;
    void update(const UpdateContext &context) override;
    void draw(const DrawContext &context) const override;
    std::span<Widget *> children_span() noexcept override;

    void set_theme(const Theme &theme) noexcept;
    void set_active(bool active) noexcept;
    [[nodiscard]] bool active() const noexcept { return active_; }

    void set_account(std::string_view issuer, std::string_view label) noexcept;
    void set_code(std::string_view code) noexcept;
    void set_progress_permille(std::uint32_t progress_permille) noexcept;
    [[nodiscard]] std::string_view code() const noexcept {
        return {code_, code_length_};
    }
    [[nodiscard]] std::uint32_t progress_permille() const noexcept {
        return progress_permille_;
    }

    [[nodiscard]] Button *copy_button() noexcept { return &buttons_[0]; }
    [[nodiscard]] Button *edit_button() noexcept { return &buttons_[1]; }
    [[nodiscard]] Button *delete_button() noexcept { return &buttons_[2]; }

private:
    char issuer_[kIssuerCapacity]{};
    std::size_t issuer_length_ = 0;
    char label_[kLabelCapacity]{};
    std::size_t label_length_ = 0;
    char code_[kCodeCapacity]{};
    std::size_t code_length_ = 0;
    char code_display_[kCodeCapacity + 2]{};
    std::size_t code_display_length_ = 0;
    std::uint32_t progress_permille_ = 0;
    bool active_                     = false;
    Theme theme_{};
    Button buttons_[3]{};
    Widget *action_views_[3]{};
};

/// The borderless window's title bar: the app logo and name, a local-only
/// status chip, and the theme, lock, minimize, and close controls.
///
/// It paints a fixed-height strip (logo tile, title, chip, dividers, and a
/// bottom hairline) and hosts the four controls as real `Button`s exposed
/// through `children_span`, so the input router hit-tests, focuses, and
/// activates them like any other widget. The owner assigns the control widget
/// ids and maps their activation to window commands.
class TopBar : public Widget {
public:
    /// Strip height in window coordinates (the prototype's `h-14` header).
    static constexpr float kHeight = 56.0F;

    TopBar() = default;

    Vec2 measure(const LayoutConstraints &constraints) override;
    void arrange(Rect bounds) override;
    void update(const UpdateContext &context) override { (void)context; }
    void draw(const DrawContext &context) const override;
    std::span<Widget *> children_span() noexcept override;

    void set_theme(const Theme &theme) noexcept { theme_ = theme; }
    /// Glyph for the theme toggle: the mode a press switches to (dark_mode in
    /// light mode, light_mode in dark mode).
    void set_theme_icon(vars::MaterialId icon) noexcept { theme_icon_ = icon; }
    void set_app_title(std::string_view title) noexcept;
    void set_status_text(std::string_view text) noexcept;
    /// Applies theme-derived skins, icons, flags, and sizes to the four
    /// controls; call after the setters and before assigning widget ids.
    void configure_controls();
    void set_lock_enabled(bool enabled) noexcept {
        if (lock_button_ != nullptr) {
            lock_button_->set_enabled(enabled);
        }
    }

    [[nodiscard]] Button *theme_button() const noexcept {
        return theme_button_;
    }
    [[nodiscard]] Button *lock_button() const noexcept { return lock_button_; }
    [[nodiscard]] Button *minimize_button() const noexcept {
        return minimize_button_;
    }
    [[nodiscard]] Button *close_button() const noexcept {
        return close_button_;
    }
    /// True when `point` lands on one of the four controls, so window drag
    /// hit-testing can keep them clickable instead of draggable.
    [[nodiscard]] bool is_control(Vec2 point) const noexcept;

private:
    static constexpr std::size_t kMaxTitleChars  = 32;
    static constexpr std::size_t kMaxStatusChars = 48;

    Theme theme_{};
    vars::MaterialId theme_icon_{};
    char title_[kMaxTitleChars]{};
    std::size_t title_length_ = 0;
    char status_[kMaxStatusChars]{};
    std::size_t status_length_ = 0;
    Button *theme_button_      = nullptr;
    Button *lock_button_       = nullptr;
    Button *minimize_button_   = nullptr;
    Button *close_button_      = nullptr;
    Button controls_[4]{};
    /// Stable `Widget*` views of the controls for `children_span`.
    Widget *control_views_[4]{};
    /// Control bounds cached at arrange time for `is_control`.
    Rect control_rects_[4]{};
    /// Chrome geometry cached at arrange time and reused by `draw`.
    Rect logo_rect_{};
    Rect title_rect_{};
    Rect chip_rect_{};
    Rect chip_icon_rect_{};
    Rect chip_text_rect_{};
    Rect divider_rect_{};
};

/// Structural wrapper owning the window chrome layout: a fixed-height top bar
/// strip above a centered content card. The input router is rooted here so the
/// top bar controls and the screen content are hit-tested together.
///
/// `AppModel` drives the child layout (the card centering needs the model's
/// width and margin policy), so the shell only tracks its own bounds — the
/// full window — and delegates per-frame updates. It paints nothing itself;
/// `AppModel::draw` paints the window, top bar, and card backgrounds.
class WindowShell : public Widget {
public:
    void set_top_bar(Widget *widget) noexcept {
        top_bar_ = widget;
        refresh_children();
    }
    void set_content(Widget *widget) noexcept {
        content_ = widget;
        refresh_children();
    }

    Vec2 measure(const LayoutConstraints &constraints) override {
        return clamp_size(
            Vec2{constraints.max_width, constraints.max_height},
            constraints
        );
    }
    /// Records the full-window bounds (the router hit-tests against them) but
    /// leaves child layout to the owner.
    void arrange(Rect bounds) override { bounds_ = bounds; }
    void update(const UpdateContext &context) override {
        if (top_bar_ != nullptr) {
            top_bar_->update(context);
        }
        if (content_ != nullptr) {
            content_->update(context);
        }
    }
    void draw(const DrawContext &context) const override { (void)context; }
    std::span<Widget *> children_span() noexcept override {
        return {children_, child_count_};
    }

private:
    void refresh_children() noexcept {
        std::size_t count = 0;
        if (top_bar_ != nullptr) {
            children_[count++] = top_bar_;
        }
        if (content_ != nullptr) {
            children_[count++] = content_;
        }
        child_count_ = count;
    }

    Widget *top_bar_ = nullptr;
    Widget *content_ = nullptr;
    Widget *children_[2]{};
    std::size_t child_count_ = 0;
};

} // namespace aus::desktop::ui