#include <aus/desktop/ui/widgets.hpp>

#include <aus/desktop/ui/draw_list.hpp>

namespace aus::desktop::ui {

namespace {

/// UTF-8 for U+2022 (bullet), used to mask secret characters.
constexpr char kBullet[] = {'\xE2', '\x80', '\xA2'};

/// True for UTF-8 continuation bytes (10xxxxxx), which never start a code
/// point.
bool is_utf8_continuation(char byte) noexcept {
    return (static_cast<unsigned char>(byte) & 0xC0U) == 0x80U;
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

} // namespace aus::desktop::ui