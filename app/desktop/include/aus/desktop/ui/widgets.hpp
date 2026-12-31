#pragma once

#include <aus/desktop/ui/theme.hpp>
#include <aus/desktop/ui/widget.hpp>

#include <vars/atlas.hpp>
#include <vars/typography.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>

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

/// A pressable, focusable button with a centered label. The app maps the
/// button's `WidgetId` to an action; pressing it emits an `Activated` action
/// through the router's command queue.
class Button : public InteractiveWidget {
public:
    static constexpr std::size_t kMaxChars = 64;

    void draw(const DrawContext &context) const override;

    void set_label(std::string_view label) noexcept;
    [[nodiscard]] std::string_view label() const noexcept {
        return {label_, label_length_};
    }
    void set_text_style(vars::TextStyleId style) noexcept {
        text_style_ = style;
    }

private:
    char label_[kMaxChars]{};
    std::size_t label_length_ = 0;
    vars::TextStyleId text_style_{};
};

/// A single-line text field with optional masking (for passwords), a
/// placeholder, and a caret. The app routes `TextInput` / `Backspace` actions
/// to the focused field via `insert_text` / `backspace`, and reads the value
/// with `text()` on submit.
///
/// The field is `Focusable` so the router gives it keyboard focus on click or
/// Tab; the owner marks it focused with `set_focused` each frame so the caret
/// and focus styling render.
class TextField : public InteractiveWidget {
public:
    static constexpr std::size_t kMaxChars = 128;
    static constexpr float kPaddingX       = 12.0F;

    void draw(const DrawContext &context) const override;

    /// Inserts `text` at the caret, growing the value up to `kMaxChars`.
    void insert_text(std::string_view text);
    /// Deletes the character before the caret.
    void backspace();
    void clear() noexcept {
        length_ = 0;
        caret_  = 0;
    }

    [[nodiscard]] std::string_view text() const noexcept {
        return {text_, length_};
    }
    [[nodiscard]] std::size_t length() const noexcept { return length_; }
    [[nodiscard]] std::size_t caret() const noexcept { return caret_; }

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
    void set_text_color(Color color) noexcept { color_ = color; }
    void set_placeholder_color(Color color) noexcept {
        placeholder_color_ = color;
    }

private:
    char text_[kMaxChars]{};
    std::size_t length_ = 0;
    std::size_t caret_  = 0;
    bool masked_        = false;
    bool focused_       = false;
    std::string_view placeholder_;
    vars::TextStyleId text_style_{};
    Color color_{};
    Color placeholder_color_{};
    /// Built in `draw` (hence `mutable`) so the masked text view stays valid
    /// until the renderer consumes the frame; POD keeps the widget heap-free.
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

} // namespace aus::desktop::ui