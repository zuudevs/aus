#include <aus/desktop/ui/widgets.hpp>

#include <aus/desktop/ui/draw_list.hpp>

#include <algorithm>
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

/// True for the byte values a "word" movement treats as separators. The field
/// is single-line and filters control characters on input, so only spaces and
/// tabs can appear; multibyte lead bytes are never separators.
bool is_space_byte(char character) noexcept {
    return character == ' ' || character == '\t';
}

/// Start of the code point before `index` (which must be a boundary).
std::size_t
previous_code_point(std::string_view text, std::size_t index) noexcept {
    if (index == 0) {
        return 0;
    }
    std::size_t at = index - 1;
    while (at > 0 && is_utf8_continuation(text[at])) {
        --at;
    }
    return at;
}

/// End of the code point at `index`; clamped to the text end.
std::size_t next_code_point(std::string_view text, std::size_t index) noexcept {
    if (index >= text.size()) {
        return text.size();
    }
    std::size_t sequence =
        utf8_sequence_length(static_cast<unsigned char>(text[index]));
    if (index + sequence > text.size()) {
        sequence = text.size() - index;
    }
    return index + sequence;
}

/// Move to the start of the previous word: skip separators backwards, then
/// skip the word backwards. `index` must be a boundary.
std::size_t previous_word(std::string_view text, std::size_t index) noexcept {
    std::size_t at = index;
    while (at > 0 && is_space_byte(text[at - 1])) {
        --at;
    }
    while (at > 0) {
        const std::size_t previous = previous_code_point(text, at);
        if (is_space_byte(text[previous])) {
            return at;
        }
        at = previous;
    }
    return 0;
}

/// Rebases `offset` past a deleted `[start, end)` range: offsets before the
/// range stay, offsets inside clamp to its start, offsets past shift left.
std::size_t
rebase_offset(std::size_t offset, std::size_t start, std::size_t end) noexcept {
    if (offset < start) {
        return offset;
    }
    if (offset >= end) {
        return offset - (end - start);
    }
    return start;
}

/// Move to the end of the next word: skip separators, then skip the word.
/// `index` must be a boundary.
std::size_t next_word(std::string_view text, std::size_t index) noexcept {
    std::size_t at = index;
    while (at < text.size() && is_space_byte(text[at])) {
        at = next_code_point(text, at);
    }
    while (at < text.size() && !is_space_byte(text[at])) {
        at = next_code_point(text, at);
    }
    return at;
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
    if (context.draw_list == nullptr) {
        return;
    }
    const VisualState effective = enabled_ ? state_ : VisualState::Disabled;
    const Skin &skin            = skins_.resolve(effective);
    if (has_icon_) {
        const float size =
            std::min(bounds_.width, bounds_.height) * kIconSizeRatio;
        const Rect icon_rect{
            bounds_.x + (bounds_.width - size) / 2.0F,
            bounds_.y + (bounds_.height - size) / 2.0F,
            size,
            size
        };
        context.draw_list->add_icon(icon_rect, icon_, skin.foreground);
    } else if (label_length_ > 0) {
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

std::size_t TextField::snap(std::size_t index) const noexcept {
    if (index >= length_) {
        return length_;
    }
    // Walk back over continuation bytes to the lead byte so offsets handed to
    // the caret or selection always sit on code point boundaries.
    std::size_t at = index;
    while (at > 0 && is_utf8_continuation(text_[at])) {
        --at;
    }
    return at;
}

void TextField::delete_range(std::size_t start, std::size_t end) {
    if (start >= end || end > length_) {
        return;
    }
    const std::size_t removed = end - start;
    for (std::size_t index = end; index < length_; ++index) {
        text_[index - removed] = text_[index];
    }
    length_ -= removed;
    caret_   = start;
    anchor_  = start;
}

void TextField::delete_range_preserving_caret(
    std::size_t start,
    std::size_t end
) {
    if (start >= end || end > length_) {
        return;
    }
    const std::size_t removed = end - start;
    for (std::size_t index = end; index < length_; ++index) {
        text_[index - removed] = text_[index];
    }
    length_ -= removed;
    caret_   = rebase_offset(caret_, start, end);
    anchor_  = rebase_offset(anchor_, start, end);
}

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
        // display_text() builds the mask into a member buffer for masked
        // fields, so the command's text view outlives this call.
        context.draw_list->add_text(
            text_rect,
            text_style_,
            display_text(),
            color_,
            TextAlign::Left
        );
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

std::string_view TextField::display_text() const {
    if (!masked_) {
        return {text_, length_};
    }
    std::size_t position = 0;
    for (std::size_t index = 0; index < length_; ++index) {
        if (is_utf8_continuation(text_[index])) {
            continue;
        }
        mask_buffer_[position++] = kBullet[0];
        mask_buffer_[position++] = kBullet[1];
        mask_buffer_[position++] = kBullet[2];
    }
    return {mask_buffer_, position};
}

void TextField::insert_text(std::string_view text) {
    // Filter control characters: the field is single-line, so newlines and
    // other non-printable input (including stray Ctrl+key characters) never
    // belong in the value. At most `kMaxChars + 1` printable characters can
    // ever matter (the value size plus the look-ahead the code point cut-back
    // inspects), so arbitrarily long input cannot overflow the buffer.
    char filtered[kMaxChars + 1];
    std::size_t filtered_length = 0;
    for (const char character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 0x20U || byte == 0x7FU) {
            continue;
        }
        if (filtered_length >= kMaxChars + 1) {
            break;
        }
        filtered[filtered_length++] = character;
    }
    if (filtered_length == 0) {
        return;
    }

    // An insertion replaces the current selection, which may free room.
    delete_selection();

    const std::size_t available = kMaxChars - length_;
    std::size_t count =
        filtered_length < available ? filtered_length : available;
    if (count < filtered_length) {
        // Never store a partial code point when the buffer fills up: back off
        // from the cut until it sits on a code point boundary.
        while (count > 0 && is_utf8_continuation(filtered[count])) {
            --count;
        }
    }
    if (count == 0) {
        // Nothing fits (the field is full or the cut removed every byte).
        // Inserting nothing must not shift the value; a replaced selection
        // always frees room, so this only happens without one.
        return;
    }
    const std::size_t insert_at = caret_;

    // Shift the tail right by the full inserted length to make room; shifting
    // by one would drop characters for multi-byte inserts.
    for (std::size_t index = length_; index > insert_at; --index) {
        text_[index + count - 1] = text_[index - 1];
    }
    for (std::size_t index = 0; index < count; ++index) {
        text_[insert_at + index] = filtered[index];
    }
    length_ += count;
    caret_   = insert_at + count;
    anchor_  = caret_;
}

void TextField::delete_selection() {
    if (anchor_ == caret_) {
        return;
    }
    const std::pair<std::size_t, std::size_t> range = selection_range();
    delete_range(range.first, range.second);
}

void TextField::backspace() {
    if (anchor_ != caret_) {
        delete_selection();
        return;
    }
    if (caret_ == 0 || length_ == 0) {
        return;
    }
    // Remove the whole code point before the caret so multibyte characters go
    // as a unit and the stored value stays valid UTF-8.
    delete_range(previous_code_point(text(), caret_), caret_);
}

void TextField::delete_forward() {
    if (anchor_ != caret_) {
        delete_selection();
        return;
    }
    if (caret_ >= length_) {
        return;
    }
    delete_range(caret_, next_code_point(text(), caret_));
}

void TextField::delete_word_backwards() {
    if (anchor_ != caret_) {
        delete_selection();
        return;
    }
    const std::size_t target = previous_word(text(), caret_);
    if (target < caret_) {
        delete_range(target, caret_);
    }
}

void TextField::delete_word_forward() {
    if (anchor_ != caret_) {
        delete_selection();
        return;
    }
    std::size_t target = next_word(text(), caret_);
    // Consume trailing separators too, so deleting a word never leaves a
    // double space behind.
    while (target < length_ && is_space_byte(text_[target])) {
        ++target;
    }
    if (target > caret_) {
        delete_range(caret_, target);
    }
}

void TextField::move_caret(int direction, bool extend, bool word) {
    std::size_t target;
    if (anchor_ != caret_ && !extend) {
        // With a selection, a plain arrow move collapses it to the edge the
        // move points at; extending moves the caret from its current end
        // (shrinking the selection when moving toward the anchor).
        const std::pair<std::size_t, std::size_t> range = selection_range();
        target = direction < 0 ? range.first : range.second;
    } else if (word) {
        target = direction < 0 ? previous_word(text(), caret_)
                               : next_word(text(), caret_);
    } else if (direction < 0) {
        target = previous_code_point(text(), caret_);
    } else {
        target = next_code_point(text(), caret_);
    }
    caret_ = snap(target);
    if (!extend) {
        anchor_ = caret_;
    }
}

void TextField::move_home(bool extend) {
    caret_ = 0;
    if (!extend) {
        anchor_ = 0;
    }
}

void TextField::move_end(bool extend) {
    caret_ = length_;
    if (!extend) {
        anchor_ = length_;
    }
}

void TextField::select_all() {
    anchor_ = 0;
    caret_  = length_;
}

void TextField::set_selection(std::size_t anchor, std::size_t caret) {
    anchor_ = snap(anchor);
    caret_  = snap(caret);
}

void TextField::begin_pointer_selection(std::size_t offset) {
    caret_  = snap(offset);
    anchor_ = caret_;
}

void TextField::extend_pointer_selection(std::size_t offset) {
    caret_ = snap(offset);
}

std::pair<std::size_t, std::size_t>
TextField::selection_range() const noexcept {
    if (anchor_ <= caret_) {
        return {anchor_, caret_};
    }
    return {caret_, anchor_};
}

std::string_view TextField::selection() const noexcept {
    const std::pair<std::size_t, std::size_t> range = selection_range();
    return {text_ + range.first, range.second - range.first};
}

std::size_t TextField::code_point_boundaries(
    std::size_t *out,
    std::size_t max
) const noexcept {
    if (out == nullptr || max == 0) {
        return 0;
    }
    std::size_t count = 0;
    out[count++]      = 0;
    std::size_t index = 0;
    while (index < length_ && count < max) {
        index += utf8_sequence_length(static_cast<unsigned char>(text_[index]));
        if (index > length_) {
            index = length_;
        }
        out[count++] = index;
    }
    return count;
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

// --- TopBar -----------------------------------------------------------------

namespace {

/// Top-bar chrome geometry, in UI pixels, mirroring the desktop prototype's
/// `h-14` header. Kept as file-local constants so `arrange` and `draw` agree.
constexpr float kTopBarLeftPad       = 16.0F;
constexpr float kTopBarRightPad      = 16.0F;
constexpr float kTopBarLogoSize      = 28.0F;
constexpr float kTopBarLogoRadius    = 8.0F;
constexpr float kTopBarLogoIcon      = 16.0F;
constexpr float kTopBarLogoGap       = 8.0F;
constexpr float kTopBarTitleWidth    = 44.0F;
constexpr float kTopBarTitleHeight   = 28.0F;
constexpr float kTopBarTitleGap      = 16.0F;
constexpr float kTopBarChipWidth     = 128.0F;
constexpr float kTopBarChipHeight    = 24.0F;
constexpr float kTopBarChipRadius    = 12.0F;
constexpr float kTopBarChipPadX      = 10.0F;
constexpr float kTopBarChipIcon      = 14.0F;
constexpr float kTopBarChipGap       = 6.0F;
constexpr float kTopBarButtonSize    = 36.0F;
constexpr float kTopBarButtonGap     = 4.0F;
constexpr float kTopBarButtonRadius  = 8.0F;
constexpr float kTopBarDividerWidth  = 1.0F;
constexpr float kTopBarDividerHeight = 16.0F;
constexpr float kTopBarDividerGap    = 4.0F;

/// Copies up to `capacity - 1` bytes of `text` into `dest`, NUL-terminating.
std::size_t copy_top_bar_text(
    char *dest,
    std::size_t capacity,
    std::string_view text
) noexcept {
    const std::size_t count =
        text.size() < capacity - 1 ? text.size() : capacity - 1;
    for (std::size_t index = 0; index < count; ++index) {
        dest[index] = text[index];
    }
    dest[count] = '\0';
    return count;
}

} // namespace

Vec2 TopBar::measure(const LayoutConstraints &constraints) {
    const float width =
        constraints.max_width >= 0.0F ? constraints.max_width : 0.0F;
    return clamp_size(Vec2{width, kHeight}, constraints);
}

void TopBar::arrange(Rect bounds) {
    bounds_              = bounds;
    const float center_y = bounds.y + (kHeight - kTopBarLogoSize) / 2.0F;

    // Left group: logo tile, app title, status chip.
    logo_rect_ = Rect{
        bounds.x + kTopBarLeftPad,
        center_y,
        kTopBarLogoSize,
        kTopBarLogoSize
    };
    title_rect_ = Rect{
        logo_rect_.right() + kTopBarLogoGap,
        bounds.y + (kHeight - kTopBarTitleHeight) / 2.0F,
        kTopBarTitleWidth,
        kTopBarTitleHeight
    };
    chip_rect_ = Rect{
        title_rect_.right() + kTopBarTitleGap,
        bounds.y + (kHeight - kTopBarChipHeight) / 2.0F,
        kTopBarChipWidth,
        kTopBarChipHeight
    };
    chip_icon_rect_ = Rect{
        chip_rect_.x + kTopBarChipPadX,
        chip_rect_.y + (kTopBarChipHeight - kTopBarChipIcon) / 2.0F,
        kTopBarChipIcon,
        kTopBarChipIcon
    };
    chip_text_rect_ = Rect{
        chip_icon_rect_.right() + kTopBarChipGap,
        chip_rect_.y,
        chip_rect_.right() - kTopBarChipPadX - chip_icon_rect_.right() -
            kTopBarChipGap,
        kTopBarChipHeight
    };

    // Right group, laid out right-to-left: close, minimize, divider, lock,
    // theme. The controls stay clear of the window's resize edges.
    const float button_y = bounds.y + (kHeight - kTopBarButtonSize) / 2.0F;
    const float close_x  = bounds.right() - kTopBarRightPad - kTopBarButtonSize;
    const Rect
        close_rect{close_x, button_y, kTopBarButtonSize, kTopBarButtonSize};
    const float minimize_x = close_x - kTopBarButtonGap - kTopBarButtonSize;
    const Rect minimize_rect{
        minimize_x,
        button_y,
        kTopBarButtonSize,
        kTopBarButtonSize
    };
    divider_rect_ = Rect{
        minimize_x - kTopBarDividerGap - kTopBarDividerWidth,
        bounds.y + (kHeight - kTopBarDividerHeight) / 2.0F,
        kTopBarDividerWidth,
        kTopBarDividerHeight
    };
    const float lock_x =
        divider_rect_.x - kTopBarDividerGap - kTopBarButtonSize;
    const Rect
        lock_rect{lock_x, button_y, kTopBarButtonSize, kTopBarButtonSize};
    const float theme_x = lock_x - kTopBarButtonGap - kTopBarButtonSize;
    const Rect
        theme_rect{theme_x, button_y, kTopBarButtonSize, kTopBarButtonSize};

    control_rects_[0] = theme_rect;
    control_rects_[1] = lock_rect;
    control_rects_[2] = minimize_rect;
    control_rects_[3] = close_rect;
    if (theme_button_ != nullptr) {
        theme_button_->arrange(theme_rect);
    }
    if (lock_button_ != nullptr) {
        lock_button_->arrange(lock_rect);
    }
    if (minimize_button_ != nullptr) {
        minimize_button_->arrange(minimize_rect);
    }
    if (close_button_ != nullptr) {
        close_button_->arrange(close_rect);
    }
}

void TopBar::draw(const DrawContext &context) const {
    if (context.draw_list == nullptr) {
        return;
    }
    DrawList &list = *context.draw_list;

    // Strip surface and bottom hairline.
    list.add_solid_rect(bounds_, theme_.surface);
    list.add_solid_rect(
        Rect{bounds_.x, bounds_.bottom() - 1.0F, bounds_.width, 1.0F},
        theme_.outline_variant
    );

    // Logo tile and glyph.
    list.add_solid_rect(logo_rect_, theme_.primary, kTopBarLogoRadius);
    const float logo_icon = (kTopBarLogoSize - kTopBarLogoIcon) / 2.0F;
    list.add_icon(
        Rect{
            logo_rect_.x + logo_icon,
            logo_rect_.y + logo_icon,
            kTopBarLogoIcon,
            kTopBarLogoIcon
        },
        vars::MaterialId::kIconShieldLock,
        theme_.on_primary
    );

    // App title.
    if (title_length_ > 0) {
        list.add_text(
            title_rect_,
            vars::TextStyleId::kHeadlineMd,
            std::string_view(title_, title_length_),
            theme_.on_surface,
            TextAlign::Left
        );
    }

    // Status chip: a hairline border faked by layering an outline-variant pill
    // under the inset container-low fill (the renderer has no stroke
    // primitive).
    list.add_solid_rect(chip_rect_, theme_.outline_variant, kTopBarChipRadius);
    list.add_solid_rect(
        Rect{
            chip_rect_.x + 1.0F,
            chip_rect_.y + 1.0F,
            chip_rect_.width - 2.0F,
            chip_rect_.height - 2.0F
        },
        theme_.surface_container_low,
        kTopBarChipRadius - 1.0F
    );
    list.add_icon(
        chip_icon_rect_,
        vars::MaterialId::kIconLock,
        theme_.on_surface_variant
    );
    if (status_length_ > 0) {
        list.add_text(
            chip_text_rect_,
            vars::TextStyleId::kLabelSm,
            std::string_view(status_, status_length_),
            theme_.on_surface_variant,
            TextAlign::Left
        );
    }

    // Divider before the window controls.
    list.add_solid_rect(divider_rect_, theme_.outline_variant);

    // Controls.
    if (theme_button_ != nullptr) {
        theme_button_->draw(context);
    }
    if (lock_button_ != nullptr) {
        lock_button_->draw(context);
    }
    if (minimize_button_ != nullptr) {
        minimize_button_->draw(context);
    }
    if (close_button_ != nullptr) {
        close_button_->draw(context);
    }
}

std::span<Widget *> TopBar::children_span() noexcept {
    return {control_views_, 4};
}

void TopBar::set_app_title(std::string_view title) noexcept {
    title_length_ = copy_top_bar_text(title_, sizeof(title_), title);
}

void TopBar::set_status_text(std::string_view text) noexcept {
    status_length_ = copy_top_bar_text(status_, sizeof(status_), text);
}

void TopBar::configure_controls() {
    theme_button_     = &controls_[0];
    lock_button_      = &controls_[1];
    minimize_button_  = &controls_[2];
    close_button_     = &controls_[3];
    control_views_[0] = theme_button_;
    control_views_[1] = lock_button_;
    control_views_[2] = minimize_button_;
    control_views_[3] = close_button_;

    // Icon buttons: transparent until hovered; the close control turns
    // error-tinted on hover (prototype parity). Theme and lock join the tab
    // order; the window controls stay pointer-only.
    auto configure = [this](
                         Button &button,
                         vars::MaterialId icon,
                         bool focusable,
                         bool danger
                     ) {
        button.set_flag(InteractionFlag::Hoverable);
        button.set_flag(InteractionFlag::Pressable);
        button.set_flag(InteractionFlag::Focusable, focusable);
        button.set_icon(icon);
        button.set_preferred_size({kTopBarButtonSize, kTopBarButtonSize});

        Skin normal;
        normal.background    = Color{0, 0, 0, 0};
        normal.foreground    = theme_.on_surface_variant;
        normal.corner_radius = kTopBarButtonRadius;
        button.skins().set(VisualState::Normal, normal);

        Skin hovered;
        if (danger) {
            hovered.background = theme_.error_container;
            hovered.foreground = theme_.on_error_container;
        } else {
            hovered.background = theme_.surface_container;
            hovered.foreground = theme_.on_surface;
        }
        hovered.corner_radius = kTopBarButtonRadius;
        button.skins().set(VisualState::Hovered, hovered);

        Skin pressed = hovered;
        if (!danger) {
            pressed.background = theme_.surface_container_high;
        }
        button.skins().set(VisualState::Pressed, pressed);
        button.skins().set(VisualState::Dragging, pressed);

        Skin disabled;
        disabled.background    = Color{0, 0, 0, 0};
        // Keep the transparent icon-button shape but dim the glyph to the
        // muted outline role so a disabled control (the lock while the vault
        // is locked) reads as unavailable instead of matching its enabled skin.
        disabled.foreground    = theme_.outline;
        disabled.corner_radius = kTopBarButtonRadius;
        button.skins().set(VisualState::Disabled, disabled);
    };
    configure(*theme_button_, theme_icon_, true, false);
    configure(*lock_button_, vars::MaterialId::kIconLock, true, false);
    configure(*minimize_button_, vars::MaterialId::kIconMinimize, false, false);
    configure(*close_button_, vars::MaterialId::kIconClose, false, true);
}

bool TopBar::is_control(Vec2 point) const noexcept {
    for (const Rect &rect : control_rects_) {
        if (rect.contains(point)) {
            return true;
        }
    }
    return false;
}

} // namespace aus::desktop::ui