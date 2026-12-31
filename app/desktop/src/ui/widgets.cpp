#include <aus/desktop/ui/widgets.hpp>

#include <aus/desktop/ui/draw_list.hpp>

#include <cstring>

namespace aus::desktop::ui {

namespace {

/// UTF-8 for U+2022 (bullet), used to mask secret characters.
constexpr char kBullet[] = {'\xE2', '\x80', '\xA2'};

/// UTF-8 for U+2026 (horizontal ellipsis), appended to truncated labels.
constexpr char kEllipsis[] = {'\xE2', '\x80', '\xA6'};

/// True for UTF-8 continuation bytes (10xxxxxx), which never start a code
/// point.
bool is_utf8_continuation(char byte) noexcept {
    return (static_cast<unsigned char>(byte) & 0xC0U) == 0x80U;
}

std::size_t utf8_sequence_length(unsigned char lead) noexcept {
    if (lead < 0x80U) {
        return 1;
    }
    if ((lead & 0xE0U) == 0xC0U) {
        return 2;
    }
    if ((lead & 0xF0U) == 0xE0U) {
        return 3;
    }
    if ((lead & 0xF8U) == 0xF0U) {
        return 4;
    }
    return 1;
}

/// Copies up to `max_code_points` code points into `dest`, appending an
/// ellipsis when the text does not fit. Never splits a UTF-8 sequence.
std::size_t copy_display_text(
    char *dest,
    std::size_t capacity,
    std::string_view text,
    std::size_t max_code_points
) noexcept {
    std::size_t out         = 0;
    std::size_t code_points = 0;
    std::size_t index       = 0;
    bool truncated          = false;
    while (index < text.size()) {
        std::size_t sequence =
            utf8_sequence_length(static_cast<unsigned char>(text[index]));
        if (sequence > text.size() - index) {
            sequence = text.size() - index;
        }
        if (code_points >= max_code_points || out + sequence > capacity) {
            truncated = true;
            break;
        }
        std::memcpy(dest + out, text.data() + index, sequence);
        out   += sequence;
        index += sequence;
        ++code_points;
    }
    if (truncated && out + sizeof(kEllipsis) <= capacity) {
        std::memcpy(dest + out, kEllipsis, sizeof(kEllipsis));
        out += sizeof(kEllipsis);
    }
    return out;
}

} // namespace

// --- Label ----------------------------------------------------------------

void Label::draw(const DrawContext &context) const {
    StaticWidget::draw(context);
    if (context.draw_list != nullptr && length_ > 0) {
        context.draw_list->add_text(
            bounds_,
            text_style_,
            std::string_view(text_, length_),
            color_,
            align_
        );
    }
}

void Label::set_text(std::string_view text) noexcept {
    const std::size_t count = text.size() < kMaxChars ? text.size() : kMaxChars;
    for (std::size_t index = 0; index < count; ++index) {
        text_[index] = text[index];
    }
    length_ = count;
}

// --- Button ---------------------------------------------------------------

void Button::draw(const DrawContext &context) const {
    InteractiveWidget::draw(context);
    if (context.draw_list != nullptr && label_length_ > 0) {
        const VisualState effective = enabled_ ? state_ : VisualState::Disabled;
        const Skin &skin            = skins_.resolve(effective);
        context.draw_list->add_text(
            bounds_,
            text_style_,
            std::string_view(label_, label_length_),
            skin.foreground,
            TextAlign::Center
        );
    }
}

void Button::set_label(std::string_view label) noexcept {
    const std::size_t count =
        label.size() < kMaxChars ? label.size() : kMaxChars;
    for (std::size_t index = 0; index < count; ++index) {
        label_[index] = label[index];
    }
    label_length_ = count;
}

// --- TextField ------------------------------------------------------------

void TextField::draw(const DrawContext &context) const {
    InteractiveWidget::draw(context);
    if (context.draw_list == nullptr || !enabled_) {
        return;
    }

    const Rect text_rect{
        bounds_.x + kPaddingX,
        bounds_.y,
        bounds_.width - 2.0F * kPaddingX,
        bounds_.height
    };

    if (length_ > 0) {
        if (masked_) {
            // The command's text view must outlive this call, so the mask is
            // built into a member buffer rather than a stack temporary.
            std::size_t position = 0;
            for (std::size_t index = 0; index < length_; ++index) {
                if (is_utf8_continuation(text_[index])) {
                    continue;
                }
                mask_buffer_[position++] = kBullet[0];
                mask_buffer_[position++] = kBullet[1];
                mask_buffer_[position++] = kBullet[2];
            }
            context.draw_list->add_text(
                text_rect,
                text_style_,
                std::string_view(mask_buffer_, position),
                color_,
                TextAlign::Left
            );
        } else {
            context.draw_list->add_text(
                text_rect,
                text_style_,
                std::string_view(text_, length_),
                color_,
                TextAlign::Left
            );
        }
    } else if (!placeholder_.empty()) {
        context.draw_list->add_text(
            text_rect,
            text_style_,
            placeholder_,
            placeholder_color_,
            TextAlign::Left
        );
    }
}

void TextField::insert_text(std::string_view text) {
    const std::size_t available = kMaxChars - length_;
    if (available == 0) {
        return;
    }
    std::size_t count = text.size() < available ? text.size() : available;
    if (count < text.size()) {
        // Never store a partial code point when the buffer fills up: back off
        // from the cut until it sits on a code point boundary.
        while (count > 0 && is_utf8_continuation(text[count])) {
            --count;
        }
    }
    const std::size_t insert_at = caret_ < length_ ? caret_ : length_;

    for (std::size_t index = length_; index > insert_at; --index) {
        text_[index] = text_[index - 1];
    }
    for (std::size_t index = 0; index < count; ++index) {
        text_[insert_at + index] = text[index];
    }
    length_ += count;
    caret_   = insert_at + count;
}

void TextField::backspace() {
    if (caret_ == 0 || length_ == 0) {
        return;
    }
    // Walk back over continuation bytes to the lead byte so a multibyte code
    // point is removed as a whole and the stored value stays valid UTF-8.
    std::size_t at = caret_ - 1;
    while (at > 0 && is_utf8_continuation(text_[at])) {
        --at;
    }
    const std::size_t removed = caret_ - at;
    for (std::size_t index = at; index + removed < length_; ++index) {
        text_[index] = text_[index + removed];
    }
    length_ -= removed;
    caret_   = at;
}

// --- AccountRow -----------------------------------------------------------

vars::MaterialId countdown_material(std::uint32_t progress_permille) noexcept {
    static_assert(
        static_cast<unsigned char>(vars::MaterialId::kTimerFrame60) -
                static_cast<unsigned char>(vars::MaterialId::kTimerFrame01) ==
            59U,
        "timer frames must be contiguous in the generated atlas"
    );
    if (progress_permille > 999U) {
        progress_permille = 999U;
    }
    const std::uint32_t remaining = 1000U - progress_permille;
    std::uint32_t frame           = (remaining * 60U + 999U) / 1000U;
    if (frame < 1U) {
        frame = 1U;
    } else if (frame > 60U) {
        frame = 60U;
    }
    return static_cast<vars::MaterialId>(
        static_cast<unsigned char>(vars::MaterialId::kTimerFrame01) +
        static_cast<unsigned char>(frame - 1U)
    );
}

AccountRow::AccountRow() {
    action_views_[0] = &buttons_[0];
    action_views_[1] = &buttons_[1];
    action_views_[2] = &buttons_[2];

    constexpr const char *kLabels[3] = {"Copy", "Edit", "Delete"};
    constexpr float kWidths[3]       = {58.0F, 50.0F, 62.0F};
    for (std::size_t index = 0; index < 3; ++index) {
        buttons_[index].set_flag(InteractionFlag::Hoverable);
        buttons_[index].set_flag(InteractionFlag::Pressable);
        buttons_[index].set_flag(InteractionFlag::Focusable);
        buttons_[index].set_label(kLabels[index]);
        buttons_[index].set_enabled(false);
        buttons_[index].set_text_style(vars::TextStyleId::kLabelSm);
        buttons_[index].set_preferred_size({kWidths[index], 24.0F});
    }
    set_enabled(false);
}

void AccountRow::set_theme(const Theme &theme) noexcept {
    theme_ = theme;
    Skin normal;
    normal.background    = theme.surface_container_high;
    normal.foreground    = theme.on_surface;
    normal.corner_radius = 6.0F;
    Skin hovered;
    hovered.background    = theme.primary_container;
    hovered.foreground    = theme.on_primary_container;
    hovered.corner_radius = 6.0F;
    Skin pressed;
    pressed.background    = theme.primary;
    pressed.foreground    = theme.on_primary;
    pressed.corner_radius = 6.0F;
    Skin disabled;
    disabled.background    = theme.surface_container;
    disabled.foreground    = theme.on_surface_variant;
    disabled.corner_radius = 6.0F;
    for (Button &button : buttons_) {
        button.skins().set(VisualState::Normal, normal);
        button.skins().set(VisualState::Hovered, hovered);
        button.skins().set(VisualState::Pressed, pressed);
        button.skins().set(VisualState::Dragging, pressed);
        button.skins().set(VisualState::Disabled, disabled);
    }
}

Vec2 AccountRow::measure(const LayoutConstraints &constraints) {
    if (!active_) {
        return Vec2{};
    }
    return clamp_size(Vec2{0.0F, kPreferredHeight}, constraints);
}

void AccountRow::arrange(Rect bounds) {
    bounds_ = bounds;
    if (!active_) {
        for (Button &button : buttons_) {
            button.arrange(Rect{});
        }
        return;
    }
    constexpr float kPadding   = 10.0F;
    constexpr float kButtonGap = 6.0F;
    constexpr float kButtonH   = 24.0F;
    float cursor_right         = bounds.right() - kPadding;
    const float button_y       = bounds.bottom() - kPadding - kButtonH;
    for (std::size_t reverse = 3; reverse > 0; --reverse) {
        const std::size_t index = reverse - 1;
        const float width =
            buttons_[index].measure(LayoutConstraints{-1.0F, -1.0F}).x;
        cursor_right -= width;
        buttons_[index].arrange(Rect{cursor_right, button_y, width, kButtonH});
        cursor_right -= kButtonGap;
    }
}

void AccountRow::update(const UpdateContext &context) {
    if (!active_) {
        return;
    }
    for (Button &button : buttons_) {
        button.update(context);
    }
}

void AccountRow::draw(const DrawContext &context) const {
    if (!active_ || context.draw_list == nullptr) {
        return;
    }
    DrawList &list = *context.draw_list;
    list.add_solid_rect(bounds_, theme_.surface, 10.0F);

    constexpr float kPadding   = 10.0F;
    constexpr float kTimerSize = 28.0F;
    constexpr float kCodeWidth = 172.0F;
    const float right          = bounds_.right() - kPadding;
    const Rect timer_rect{
        right - kTimerSize,
        bounds_.y + 12.0F,
        kTimerSize,
        kTimerSize
    };
    const Rect code_rect{
        timer_rect.x - 8.0F - kCodeWidth,
        bounds_.y + 6.0F,
        kCodeWidth,
        36.0F,
    };
    const float text_width =
        std::max(0.0F, code_rect.x - 12.0F - (bounds_.x + kPadding));
    const Rect issuer_rect{
        bounds_.x + kPadding,
        bounds_.y + 8.0F,
        text_width,
        22.0F,
    };
    const Rect label_rect{
        bounds_.x + kPadding,
        bounds_.y + 30.0F,
        text_width,
        16.0F,
    };

    if (issuer_length_ > 0) {
        list.add_text(
            issuer_rect,
            vars::TextStyleId::kTitleMd,
            std::string_view(issuer_, issuer_length_),
            theme_.on_surface,
            TextAlign::Left
        );
    }
    if (label_length_ > 0) {
        list.add_text(
            label_rect,
            vars::TextStyleId::kBodySm,
            std::string_view(label_, label_length_),
            theme_.on_surface_variant,
            TextAlign::Left
        );
    }
    if (code_display_length_ > 0) {
        list.add_text(
            code_rect,
            vars::TextStyleId::kMonoLg,
            std::string_view(code_display_, code_display_length_),
            theme_.on_surface,
            TextAlign::Right
        );
    }
    list.add_icon(
        timer_rect,
        countdown_material(progress_permille_),
        theme_.primary
    );
    for (const Button &button : buttons_) {
        button.draw(context);
    }
}

std::span<Widget *> AccountRow::children_span() noexcept {
    if (!active_) {
        return {};
    }
    return {action_views_, 3};
}

void AccountRow::set_active(bool active) noexcept {
    active_ = active;
    set_enabled(active);
    for (Button &button : buttons_) {
        button.set_enabled(active);
    }
}

// Issuer is taken first and label second; both are display strings and the
// order mirrors the account fields.
void AccountRow::set_account(
    std::string_view issuer, // NOLINT(bugprone-easily-swappable-parameters)
    std::string_view label
) noexcept {
    issuer_length_ = copy_display_text(issuer_, sizeof(issuer_), issuer, 28);
    label_length_  = copy_display_text(label_, sizeof(label_), label, 40);
}

void AccountRow::set_code(std::string_view code) noexcept {
    const std::size_t raw_count =
        code.size() < kCodeCapacity ? code.size() : kCodeCapacity;
    for (std::size_t index = 0; index < raw_count; ++index) {
        code_[index] = code[index];
    }
    code_length_ = raw_count;

    code_display_length_ = 0;
    if (raw_count == 6 || raw_count == 8) {
        const std::size_t half = raw_count / 2;
        std::size_t out        = 0;
        for (std::size_t index = 0; index < raw_count; ++index) {
            if (index == half) {
                code_display_[out++] = ' ';
            }
            code_display_[out++] = code_[index];
        }
        code_display_length_ = out;
    } else {
        for (std::size_t index = 0; index < raw_count; ++index) {
            code_display_[index] = code_[index];
        }
        code_display_length_ = raw_count;
    }
}

void AccountRow::set_progress_permille(
    std::uint32_t progress_permille
) noexcept {
    progress_permille_ = progress_permille > 999U ? 999U : progress_permille;
}

} // namespace aus::desktop::ui