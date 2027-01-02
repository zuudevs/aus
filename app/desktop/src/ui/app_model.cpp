#include <aus/desktop/ui/app_model.hpp>

#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <vars/rounded.hpp>
#include <vars/spacing.hpp>
#include <vars/typography.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace aus::desktop::ui {

namespace {

/// Spacing and corner-radius tokens from `design/tokens`, so layout constants
/// that match a design token stay pinned to it instead of drifting.
constexpr float spacing_px(vars::Spacing spacing) noexcept {
    return static_cast<float>(
        vars::kSpacingInPx[static_cast<unsigned>(spacing)]
    );
}

constexpr float radius_px(vars::Rounded radius) noexcept {
    return static_cast<float>(
        vars::kRoundedInPx[static_cast<unsigned>(radius)]
    );
}

constexpr float kCardWidth           = 400.0F;
constexpr float kListCardWidth       = 720.0F;
constexpr float kFormCardWidth       = 480.0F;
constexpr float kDeleteCardWidth     = 440.0F;
constexpr float kWindowMargin        = spacing_px(vars::Spacing::kGutterLarge);
constexpr float kWideWindowMargin    = spacing_px(vars::Spacing::kGutterMedium);
constexpr float kCardPadding         = spacing_px(vars::Spacing::kGutterLarge);
constexpr float kListPadding         = spacing_px(vars::Spacing::kGutterMedium);
constexpr float kCardGap             = 12.0F;
constexpr float kListGap             = spacing_px(vars::Spacing::kGutterSmall);
constexpr float kCardCornerRadius    = radius_px(vars::Rounded::kMedium);
constexpr float kFieldHeight         = 44.0F;
constexpr float kCompactFieldHeight  = 40.0F;
constexpr float kButtonHeight        = 44.0F;
constexpr float kCompactButtonHeight = 40.0F;
constexpr float kSmallButtonHeight   = 28.0F;
constexpr float kListTitleHeight     = 32.0F;
constexpr float kErrorHeight         = 20.0F;
constexpr float kControlRadius       = radius_px(vars::Rounded::kDefault);
constexpr float kRowGap              = 6.0F;

bool is_ascii_space(char character) noexcept {
    return character == ' ' || character == '\t' || character == '\r' ||
           character == '\n' || character == '\v' || character == '\f';
}

bool has_non_whitespace(std::string_view text) noexcept {
    for (const char character : text) {
        if (!is_ascii_space(character)) {
            return true;
        }
    }
    return false;
}

std::optional<std::uint32_t> parse_uint32(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end   = text.size();
    while (begin < end && is_ascii_space(text[begin])) {
        ++begin;
    }
    while (end > begin && is_ascii_space(text[end - 1])) {
        --end;
    }
    if (begin == end) {
        return std::nullopt;
    }
    std::uint64_t value = 0;
    for (std::size_t index = begin; index < end; ++index) {
        const char character = text[index];
        if (character < '0' || character > '9') {
            return std::nullopt;
        }
        value = value * 10U + static_cast<std::uint64_t>(character - '0');
        if (value > std::numeric_limits<std::uint32_t>::max()) {
            return std::nullopt;
        }
    }
    return static_cast<std::uint32_t>(value);
}

const char *algorithm_label(domain::TotpAlgorithm algorithm) noexcept {
    switch (algorithm) {
    case domain::TotpAlgorithm::Sha1:   return "SHA-1";
    case domain::TotpAlgorithm::Sha256: return "SHA-256";
    case domain::TotpAlgorithm::Sha512: return "SHA-512";
    }
    return "SHA-1";
}

/// The auto-lock preset table in display order; the model maps these to the
/// fixed widget ids and the settings screen renders one button per entry.
struct AutoLockPreset {
    WidgetId id;
    std::uint32_t seconds;
    const char *label;
};

constexpr AutoLockPreset kAutoLockPresets[] = {
    {AppModel::kAutoLock1MinId, 60, "1 min"},
    {AppModel::kAutoLock5MinId, 300, "5 min"},
    {AppModel::kAutoLock15MinId, 900, "15 min"},
    {AppModel::kAutoLock30MinId, 1800, "30 min"},
    {AppModel::kAutoLockNeverId, 0, "Never"},
};

/// Human label for the current auto-lock setting, e.g. "Auto-lock: 5 min" or
/// "Auto-lock: Never" for the disabled state.
std::string format_auto_lock_label(std::uint32_t seconds) {
    if (seconds == 0) {
        return "Auto-lock: Never";
    }
    if (seconds % 60U == 0U && seconds >= 60U) {
        const std::uint32_t minutes = seconds / 60U;
        return "Auto-lock: " + std::to_string(minutes) + " min";
    }
    return "Auto-lock: " + std::to_string(seconds) + " s";
}

/// Trailing path component for the backup file label.
std::string file_name_of(const std::filesystem::path &path) {
    std::string text = path.filename().string();
    if (text.empty()) {
        return "backup file";
    }
    return text;
}

/// Shortened filename for inline labels; truncates with an ellipsis when the
/// name is long so the single-line label stays inside the card.
std::string short_file_name(const std::filesystem::path &path) {
    std::string name                    = file_name_of(path);
    constexpr std::size_t kMaxNameChars = 32;
    if (name.size() <= kMaxNameChars) {
        return name;
    }
    // UTF-8 for U+2026 (horizontal ellipsis), the truncation marker.
    constexpr std::string_view kEllipsis = "\xE2\x80\xA6";
    const std::size_t cut                = kMaxNameChars - kEllipsis.size();
    // Do not split a UTF-8 code point at the cut.
    std::size_t adjusted                 = cut;
    while (adjusted > 0 &&
           (static_cast<unsigned char>(name[adjusted]) & 0xC0U) == 0x80U) {
        --adjusted;
    }
    std::string result = name.substr(0, adjusted);
    result.append(kEllipsis);
    return result;
}

domain::TotpAlgorithm next_algorithm(domain::TotpAlgorithm algorithm) noexcept {
    switch (algorithm) {
    case domain::TotpAlgorithm::Sha1:   return domain::TotpAlgorithm::Sha256;
    case domain::TotpAlgorithm::Sha256: return domain::TotpAlgorithm::Sha512;
    case domain::TotpAlgorithm::Sha512: return domain::TotpAlgorithm::Sha1;
    }
    return domain::TotpAlgorithm::Sha1;
}

/// Keeps inline validation readable in the fixed-width card. Detailed Base32
/// messages remain available from the application layer and its tests.
std::string ui_error_message(const application::VaultError &error) {
    switch (error.code) {
    case application::VaultErrorCode::InvalidBase32:
        return "Invalid Base32 secret. Use letters A-Z, digits 2-7, spaces, "
               "and '=' padding.";
    case application::VaultErrorCode::Locked: return "Vault is locked.";
    case application::VaultErrorCode::AccountNotFound:
        return "Account was not found.";
    default:
        return error.message.empty() ? std::string("Operation failed.")
                                     : error.message;
    }
}

Widget *find_widget(Widget *widget, WidgetId id) {
    if (widget == nullptr) {
        return nullptr;
    }
    if (widget->id() == id) {
        return widget;
    }
    for (Widget *child : widget->children_span()) {
        if (Widget *found = find_widget(child, id)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

// Dependencies are passed in documented order: vault, theme, wall clock,
// monotonic clock, then clipboard writer.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
AppModel::AppModel(
    application::VaultService &vault,
    ThemeMode mode,
    application::TotpRuntime::WallClock wall_clock,
    application::TotpRuntime::MonotonicClock monotonic_clock,
    ClipboardWriter clipboard
)
    : vault_(vault)
    , accounts_(vault)
    , backup_(vault)
    , theme_(theme_for(mode))
    , mode_(mode)
    , wall_clock_(std::move(wall_clock))
    , monotonic_clock_(std::move(monotonic_clock))
    , clipboard_(std::move(clipboard)) {
    focus_ring_.color   = theme_.primary;
    focus_ring_.width   = 2.0F;
    focus_ring_.padding = 3.0F;
    rebuild_screen();
}

void AppModel::set_theme_mode(ThemeMode mode) {
    mode_             = mode;
    theme_            = theme_for(mode);
    focus_ring_.color = theme_.primary;
    rebuild_screen();
}

void AppModel::toggle_theme() {
    set_theme_mode(
        mode_ == ThemeMode::Light ? ThemeMode::Dark : ThemeMode::Light
    );
}

void AppModel::set_file_dialog_launcher(FileDialogLauncher launcher) {
    file_dialog_launcher_ = std::move(launcher);
}

void AppModel::set_window_control_handler(WindowControlHandler handler) {
    window_control_handler_ = std::move(handler);
}

bool AppModel::is_top_bar_control(Vec2 point) const noexcept {
    return top_bar_ != nullptr && top_bar_->is_control(point);
}

void AppModel::set_clipboard_reader(ClipboardReader reader) {
    clipboard_reader_ = std::move(reader);
}

void AppModel::set_text_measurer(TextMeasurer measurer) {
    text_measurer_ = std::move(measurer);
}

void AppModel::clear_pending_dialog() noexcept {
    pending_dialog_id_ = 0;
}

void AppModel::complete_file_dialog(
    std::uint64_t request_id,
    const FileDialogResult &result
) {
    // Only the most recent request for the active flow is honoured; results
    // for an id the model never issued, or one already consumed, are ignored.
    if (request_id == 0 || request_id != pending_dialog_id_) {
        return;
    }
    pending_dialog_id_ = 0;

    if (!vault_.unlocked()) {
        rebuild_screen();
        return;
    }

    if (result.kind == FileDialogResultKind::Failed) {
        set_error(result.error.empty() ? "File dialog failed." : result.error);
        refresh_backup_controls();
        return;
    }
    if (result.kind == FileDialogResultKind::Cancelled) {
        // Cancelling a file dialog is not an error; stay on the current screen.
        refresh_backup_controls();
        return;
    }

    // Selected.
    if (result.path.empty()) {
        set_error("The file dialog returned an empty path.");
        refresh_backup_controls();
        return;
    }

    backup_path_ = result.path;
    backup_password_.clear();
    view_ = pending_dialog_kind_ == FileDialogKind::SaveBackup
                ? AccountView::BackupExport
                : AccountView::BackupImport;
    clear_error();
    rebuild_screen();
}

float AppModel::card_max_width() const noexcept {
    if (!vault_.unlocked()) {
        return kCardWidth;
    }
    switch (view_) {
    case AccountView::List:                return kListCardWidth;
    case AccountView::AddAccount:
    case AccountView::EditAccount:
    case AccountView::Backup:
    case AccountView::BackupExport:
    case AccountView::BackupImport:
    case AccountView::BackupImportConfirm:
    case AccountView::AutoLockSettings:    return kFormCardWidth;
    case AccountView::DeleteConfirm:       return kDeleteCardWidth;
    }
    return kListCardWidth;
}

float AppModel::window_margin() const noexcept {
    return vault_.unlocked() ? kWideWindowMargin : kWindowMargin;
}

// --- Per-frame pipeline ---------------------------------------------------

// Width is taken first and height second; both are plain floats by design and
// the order is part of the documented API.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void AppModel::arrange(float window_width, float window_height) {
    window_width_  = window_width;
    window_height_ = window_height;
    if (root_ == nullptr) {
        return;
    }
    // The shell spans the whole window so the router hit-tests the top bar and
    // the card together; AppModel owns the child layout.
    if (shell_ != nullptr) {
        shell_->arrange(Rect{0.0F, 0.0F, window_width, window_height});
    }
    if (top_bar_ != nullptr) {
        top_bar_->arrange(Rect{0.0F, 0.0F, window_width, TopBar::kHeight});
    }
    const float margin     = window_margin();
    const float card_width = std::min(
        card_max_width(),
        std::max(0.0F, window_width - 2.0F * margin)
    );
    const Vec2 measured = root_->measure(LayoutConstraints{card_width, -1.0F});
    const float card_x  = std::max(margin, (window_width - card_width) / 2.0F);
    // Center the card in the area below the top bar (or the whole window when
    // the chrome is unavailable). When the card nearly fills that area, split
    // the remaining space evenly instead of forcing a margin that would push
    // the bottom edge past the window.
    const float top     = top_bar_ != nullptr ? TopBar::kHeight : 0.0F;
    const float available = std::max(0.0F, window_height - top);
    const float free      = available - measured.y;
    const float card_y    = top + (free > 0.0F ? free / 2.0F : 0.0F);
    root_->arrange(Rect{card_x, card_y, card_width, measured.y});
    sync_focus_state();
}

void AppModel::update(double delta_time, FrameArena *scratch) {
    if (vault_.unlocked() && view_ == AccountView::List) {
        refresh_list_codes();
    }
    if (root_ != nullptr && scratch != nullptr) {
        root_->update(UpdateContext{scratch, delta_time});
    }
    sync_focus_state();
}

void AppModel::draw(DrawList *draw_list) {
    if (draw_list == nullptr) {
        return;
    }
    draw_list->add_solid_rect(
        Rect{0.0F, 0.0F, window_width_, window_height_},
        theme_.background
    );
    const DrawContext context{draw_list, &resources_};
    // The top bar paints its own surface, hairline, logo, chip, and controls.
    if (top_bar_ != nullptr) {
        top_bar_->draw(context);
    }
    if (root_ == nullptr) {
        return;
    }
    draw_list->add_solid_rect(
        root_->bounds(),
        theme_.surface_container,
        kCardCornerRadius
    );
    root_->draw(context);
    draw_text_overlay(draw_list);
    draw_focus_ring(draw_list);
}

void AppModel::draw_focus_ring(DrawList *draw_list) {
    if (router_ == nullptr || focus_ring_.width <= 0.0F) {
        return;
    }
    const WidgetId focused = router_->focused();
    if (focused == kNoWidget) {
        return;
    }
    // Search from the router's root (the shell) so top-bar controls receive a
    // focus ring just like screen widgets.
    Widget *search_root = shell_ != nullptr ? static_cast<Widget *>(shell_)
                                            : static_cast<Widget *>(root_);
    const Widget *focused_widget = find_widget(search_root, focused);
    if (focused_widget == nullptr) {
        return;
    }
    const Rect focused_bounds = focused_widget->bounds();
    const Rect ring           = focus_ring_.overlay_rect(focused_bounds);
    const float thickness     = focus_ring_.width;
    draw_list->add_solid_rect(
        Rect{ring.x, ring.y, ring.width, thickness},
        focus_ring_.color
    );
    draw_list->add_solid_rect(
        Rect{ring.x, ring.bottom() - thickness, ring.width, thickness},
        focus_ring_.color
    );
    draw_list->add_solid_rect(
        Rect{ring.x, ring.y, thickness, ring.height},
        focus_ring_.color
    );
    draw_list->add_solid_rect(
        Rect{ring.right() - thickness, ring.y, thickness, ring.height},
        focus_ring_.color
    );
}

// --- Caret and selection overlay -------------------------------------------

// UTF-8 length of the bullet (U+2022) a masked field renders per code point.
constexpr std::size_t kBulletBytes = 3;

float AppModel::caret_x(const TextField &field, std::size_t offset) const {
    if (!text_measurer_) {
        return -1.0F;
    }
    std::size_t boundaries[TextField::kMaxChars + 1];
    const std::size_t count = field.code_point_boundaries(
        boundaries,
        sizeof(boundaries) / sizeof(boundaries[0])
    );
    // Count the code points starting before `offset`. Masked fields render
    // one bullet per code point, so their display offsets are three bytes per
    // code point; plain fields share the stored offsets.
    std::size_t code_points = 0;
    while (code_points < count && boundaries[code_points] < offset) {
        ++code_points;
    }
    const std::string_view display = field.display_text();
    const std::size_t display_offset =
        field.masked() ? code_points * kBulletBytes : offset;
    return field.bounds().x + TextField::kPaddingX +
           text_measurer_(
               field.text_style(),
               display.substr(0, display_offset)
           );
}

std::size_t
AppModel::pointer_offset_for(const TextField &field, Vec2 position) const {
    if (!text_measurer_) {
        return field.caret();
    }
    const float relative_x =
        position.x - field.bounds().x - TextField::kPaddingX;
    std::size_t boundaries[TextField::kMaxChars + 1];
    const std::size_t count = field.code_point_boundaries(
        boundaries,
        sizeof(boundaries) / sizeof(boundaries[0])
    );
    const std::string_view display = field.display_text();
    // The caret lands on the code point boundary nearest the click.
    std::size_t best               = 0;
    float best_distance            = std::numeric_limits<float>::max();
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t display_offset =
            field.masked() ? index * kBulletBytes : boundaries[index];
        const float x = text_measurer_(
            field.text_style(),
            display.substr(0, display_offset)
        );
        const float distance = std::abs(x - relative_x);
        if (distance < best_distance) {
            best_distance = distance;
            best          = boundaries[index];
        }
    }
    return best;
}

void AppModel::draw_text_overlay(DrawList *draw_list) {
    if (draw_list == nullptr || !text_measurer_ || router_ == nullptr) {
        return;
    }
    TextField *field = focused_text_field(router_->focused());
    if (field == nullptr || !field->focused() || !field->enabled()) {
        return;
    }
    const Rect bounds = field->bounds();

    // Selection highlight, drawn over the text with low alpha so the value
    // stays readable underneath.
    if (field->has_selection()) {
        const std::pair<std::size_t, std::size_t> range =
            field->selection_range();
        const float start_x = caret_x(*field, range.first);
        const float end_x   = caret_x(*field, range.second);
        if (start_x >= 0.0F && end_x > start_x) {
            Color selection = theme_.primary;
            selection.alpha = 90;
            draw_list->add_solid_rect(
                Rect{
                    start_x,
                    bounds.y + 4.0F,
                    end_x - start_x,
                    bounds.height - 8.0F
                },
                selection
            );
        }
    }

    // Caret.
    const float caret = caret_x(*field, field->caret());
    if (caret >= 0.0F) {
        draw_list->add_solid_rect(
            Rect{caret, bounds.y + 6.0F, 2.0F, bounds.height - 12.0F},
            theme_.on_surface
        );
    }
}

// --- Input ----------------------------------------------------------------

void AppModel::handle_event(const InputEvent &event) {
    if (event.kind != InputEvent::Kind::Tick) {
        vault_.record_activity();
    }
    if (event.kind == InputEvent::Kind::Scroll) {
        if (vault_.unlocked() && view_ == AccountView::List) {
            if (event.scroll_y > 0.0) {
                change_page(-1);
            } else if (event.scroll_y < 0.0) {
                change_page(1);
            }
        }
        return;
    }
    if (router_ != nullptr) {
        router_->handle(event);
    }
    process_actions();
    sync_focus_state();
}

void AppModel::process_actions() {
    UiAction action{};
    while (router_ != nullptr && router_->commands().pop(action)) {
        process_action(action);
    }
}

void AppModel::process_action(const UiAction &action) {
    switch (action.kind) {
    case UiActionKind::Activated: activate_widget(action.widget); break;
    case UiActionKind::TextInput: {
        TextField *field = focused_text_field(action.widget);
        if (field == nullptr) {
            break;
        }
        // The committed text ends any in-progress IME composition first, so
        // the composition draft is never duplicated by the commit.
        erase_composition(field);
        field->insert_text(action.text);
        after_field_edit(field);
        break;
    }
    case UiActionKind::TextEditing: {
        TextField *field = focused_text_field(action.widget);
        if (field == nullptr) {
            break;
        }
        // Each composition update replaces the previous draft; empty text
        // ends the composition without committing.
        erase_composition(field);
        if (!action.text.empty()) {
            // Track the bytes actually inserted: near capacity insert_text
            // may truncate the draft (or insert none of it), and the next
            // update or commit erases exactly this range — never existing
            // text. The insertion starts where the replaced selection ended.
            const std::size_t insert_at = field->has_selection()
                                              ? field->selection_range().first
                                              : field->caret();
            field->insert_text(action.text);
            if (field->has_selection()) {
                // A selection survives only when every character was
                // filtered, so there is no draft to track.
                composing_.clear();
            } else {
                composing_.assign(
                    field->text().substr(insert_at, field->caret() - insert_at)
                );
            }
            composing_field_ = action.widget;
            composing_end_   = field->caret();
        }
        after_field_edit(field);
        break;
    }
    case UiActionKind::KeyPressed:
        if (handle_field_key(action)) {
            break;
        }
        // Auto-repeat applies to text editing (handled above); activation keys
        // act on the initial press alone.
        if (action.repeat) {
            break;
        }
        if (action.key == KeyCode::Escape) {
            if (vault_.unlocked() && view_ != AccountView::List) {
                cancel_form();
            }
        } else if (
            action.key == KeyCode::Enter || action.key == KeyCode::Space
        ) {
            if (is_button_id(action.widget)) {
                activate_widget(action.widget);
            } else if (action.key == KeyCode::Enter) {
                if (vault_.state() == application::VaultState::Empty ||
                    vault_.state() == application::VaultState::Locked) {
                    submit_primary();
                } else if (
                    view_ == AccountView::AddAccount ||
                    view_ == AccountView::EditAccount
                ) {
                    submit_account_form();
                } else if (view_ == AccountView::BackupExport) {
                    submit_backup_export();
                } else if (view_ == AccountView::BackupImport) {
                    submit_backup_import();
                } else if (view_ == AccountView::BackupImportConfirm) {
                    confirm_backup_import();
                }
            }
        }
        break;
    case UiActionKind::Pressed: {
        // Pointer down on a text field places the caret.
        TextField *field = focused_text_field(action.widget);
        if (field != nullptr) {
            field->begin_pointer_selection(
                pointer_offset_for(*field, action.position)
            );
        }
        break;
    }
    case UiActionKind::Dragged: {
        // Pointer move with the field captured extends the selection.
        TextField *field = focused_text_field(action.widget);
        if (field != nullptr) {
            field->extend_pointer_selection(
                pointer_offset_for(*field, action.position)
            );
        }
        break;
    }
    case UiActionKind::FocusChanged:
        // A composition belongs to one field; moving focus away abandons the
        // draft (its bytes stay in the field as ordinary text).
        if (!composing_.empty() && action.widget != composing_field_) {
            composing_.clear();
            composing_field_ = kNoWidget;
        }
        break;
    case UiActionKind::KeyReleased: break;
    }
}

bool AppModel::handle_field_key(const UiAction &action) {
    TextField *field = focused_text_field(action.widget);
    if (field == nullptr) {
        return false;
    }
    switch (action.key) {
    case KeyCode::Backspace:
        // A non-IME edit ends an active composition: the draft is erased at
        // its recorded position when intact, so a late commit cannot
        // duplicate or corrupt it.
        erase_composition(field);
        if (action.ctrl) {
            field->delete_word_backwards();
        } else {
            field->backspace();
        }
        after_field_edit(field);
        return true;
    case KeyCode::Delete:
        erase_composition(field);
        if (action.ctrl) {
            field->delete_word_forward();
        } else {
            field->delete_forward();
        }
        after_field_edit(field);
        return true;
    case KeyCode::Left:
        field->move_caret(-1, action.shift, action.ctrl);
        return true;
    case KeyCode::Right:
        field->move_caret(1, action.shift, action.ctrl);
        return true;
    case KeyCode::Home: field->move_home(action.shift); return true;
    case KeyCode::End:  field->move_end(action.shift); return true;
    case KeyCode::A:
        if (action.ctrl) {
            if (!action.repeat) {
                field->select_all();
            }
            return true;
        }
        break;
    case KeyCode::C:
        if (action.ctrl) {
            if (!action.repeat) {
                copy_field_selection(field, false);
            }
            return true;
        }
        break;
    case KeyCode::X:
        if (action.ctrl) {
            if (!action.repeat) {
                copy_field_selection(field, true);
            }
            return true;
        }
        break;
    case KeyCode::V:
        if (action.ctrl) {
            if (!action.repeat) {
                paste_into_field(field);
            }
            return true;
        }
        break;
    default: break;
    }
    return false;
}

void AppModel::after_field_edit(TextField *field) {
    if (field == nullptr) {
        return;
    }
    if (field == search_field_) {
        search_query_ = std::string(field->text());
        page_index_   = 0;
        clear_feedback();
        refresh_account_rows();
    } else {
        clear_error();
    }
}

void AppModel::copy_field_selection(TextField *field, bool cut) {
    if (field == nullptr) {
        return;
    }
    // Masked fields never put their value on the clipboard, and copying
    // without a selection is a no-op.
    if (field->masked() || !field->has_selection()) {
        return;
    }
    if (!clipboard_) {
        set_feedback("Clipboard is unavailable.", true);
        return;
    }
    const std::string copied(field->selection());
    if (!clipboard_(copied)) {
        // A failed write must not lose the selection: keep it and report.
        set_feedback("Clipboard is unavailable.", true);
        return;
    }
    if (cut) {
        // A cut is a non-IME edit: end an active composition first so the
        // deletion can never shift a tracked draft range.
        erase_composition(field);
        field->delete_selection();
        after_field_edit(field);
    }
    set_feedback(cut ? "Cut to clipboard." : "Copied to clipboard.", false);
}

void AppModel::paste_into_field(TextField *field) {
    if (field == nullptr) {
        return;
    }
    if (!clipboard_reader_) {
        set_feedback("Clipboard is unavailable.", true);
        return;
    }
    const std::optional<std::string> text = clipboard_reader_();
    if (!text.has_value()) {
        set_feedback("Clipboard is unavailable.", true);
        return;
    }
    // Paste is a non-IME edit: end an active composition first so the paste
    // can never shift a tracked draft range (a late commit would then
    // duplicate it).
    erase_composition(field);
    // Paste works on masked fields too; insert_text filters control
    // characters, so clipboard content can never break the single line.
    field->insert_text(*text);
    after_field_edit(field);
}

void AppModel::erase_composition(TextField *field) {
    composing_field_ = kNoWidget;
    if (composing_.empty()) {
        composing_end_ = 0;
        return;
    }
    const std::size_t count = composing_.size();
    const std::size_t end   = composing_end_;
    const std::string draft(composing_);
    composing_.clear();
    composing_end_ = 0;
    if (field == nullptr) {
        return;
    }
    // The draft is erased while it is still intact at its recorded position;
    // an update or commit then replaces it even when the caret moved away in
    // the meantime. The caret and selection survive the erase (rebased past
    // the deleted range) so a later Backspace, Delete, or paste acts where
    // the user is, not where the draft was. If the bytes changed (an edit
    // elsewhere), the draft stays as ordinary text rather than risk deleting
    // unrelated bytes.
    if (end < count || field->length() < end) {
        return;
    }
    const std::size_t start = end - count;
    if (field->text().substr(start, count) != draft) {
        return;
    }
    field->delete_range_preserving_caret(start, end);
}

bool AppModel::is_button_id(WidgetId id) const noexcept {
    switch (id) {
    case kPrimaryId:
    case kLockId:
    case kAddAccountId:
    case kPrevPageId:
    case kNextPageId:
    case kRevealSecretId:
    case kAlgorithmId:
    case kSaveId:
    case kFormCancelId:
    case kDeleteConfirmId:
    case kDeleteCancelId:
    case kBackupId:
    case kThemeId:
    case kMinimizeId:
    case kCloseId:
    case kAutoLockId:
    case kBackupExportId:
    case kBackupImportId:
    case kBackupBackId:
    case kBackupExportSubmitId:
    case kBackupExportCancelId:
    case kBackupImportSubmitId:
    case kBackupImportCancelId:
    case kImportConfirmId:
    case kImportCancelId:
    case kAutoLockBackId:
    case kAutoLock1MinId:
    case kAutoLock5MinId:
    case kAutoLock15MinId:
    case kAutoLock30MinId:
    case kAutoLockNeverId:      return true;
    default:                    break;
    }
    if (id >= kRowActionBase &&
        id < kRowActionBase +
                 static_cast<WidgetId>(kRowsPerPage) * kRowActionsPerRow) {
        const WidgetId action = (id - kRowActionBase) % kRowActionsPerRow;
        return action <= kRowActionDelete;
    }
    return false;
}

void AppModel::activate_widget(WidgetId id) {
    switch (id) {
    case kPrimaryId:       submit_primary(); break;
    case kLockId:          lock_vault(); break;
    case kAddAccountId:    open_add_account(); break;
    case kPrevPageId:      change_page(-1); break;
    case kNextPageId:      change_page(1); break;
    case kRevealSecretId:  toggle_secret_reveal(); break;
    case kAlgorithmId:     cycle_algorithm(); break;
    case kSaveId:          submit_account_form(); break;
    case kFormCancelId:    cancel_form(); break;
    case kDeleteConfirmId: confirm_delete(); break;
    case kDeleteCancelId:  cancel_form(); break;
    case kBackupId:        open_backup(); break;
    case kThemeId:         toggle_theme(); break;
    case kMinimizeId:
    case kCloseId:         {
        // Window controls are executed by the host, which owns the native
        // window; the model only requests them.
        const WindowControlCommand command =
            id == kMinimizeId ? WindowControlCommand::Minimize
                              : WindowControlCommand::Close;
        if (window_control_handler_) {
            window_control_handler_(command);
        }
        break;
    }
    case kAutoLockId:           open_auto_lock_settings(); break;
    case kBackupExportId:       request_backup_export(); break;
    case kBackupImportId:       request_backup_import(); break;
    case kBackupBackId:         cancel_form(); break;
    case kBackupExportSubmitId: submit_backup_export(); break;
    case kBackupExportCancelId: cancel_form(); break;
    case kBackupImportSubmitId: submit_backup_import(); break;
    case kBackupImportCancelId: cancel_form(); break;
    case kImportConfirmId:      confirm_backup_import(); break;
    case kImportCancelId:
    case kAutoLockBackId:       cancel_form(); break;
    case kAutoLock1MinId:       apply_auto_lock_preset(60); break;
    case kAutoLock5MinId:       apply_auto_lock_preset(300); break;
    case kAutoLock15MinId:      apply_auto_lock_preset(900); break;
    case kAutoLock30MinId:      apply_auto_lock_preset(1800); break;
    case kAutoLockNeverId:      apply_auto_lock_preset(0); break;
    default:                    handle_row_action(id); break;
    }
}

void AppModel::handle_row_action(WidgetId id) {
    if (view_ != AccountView::List || id < kRowActionBase) {
        return;
    }
    const WidgetId offset = id - kRowActionBase;
    const std::size_t slot =
        static_cast<std::size_t>(offset / kRowActionsPerRow);
    const WidgetId action = offset % kRowActionsPerRow;
    if (slot >= visible_rows_) {
        return;
    }
    const std::size_t index = page_index_ * kRowsPerPage + slot;
    if (index >= results_.size()) {
        return;
    }
    const std::string account_id = results_[index].id;
    if (action == kRowActionCopy) {
        copy_account_code(account_id);
    } else if (action == kRowActionEdit) {
        open_edit_account(account_id);
    } else if (action == kRowActionDelete) {
        open_delete_account(account_id);
    }
}

TextField *AppModel::focused_text_field(WidgetId id) const {
    switch (id) {
    case kPasswordId:       return password_field_;
    case kConfirmId:        return confirm_field_;
    case kSearchId:         return search_field_;
    case kIssuerId:         return issuer_field_;
    case kLabelId:          return label_field_;
    case kSecretId:         return secret_field_;
    case kDigitsId:         return digits_field_;
    case kPeriodId:         return period_field_;
    case kBackupPasswordId: return backup_password_field_;
    case kBackupConfirmId:  return backup_confirm_field_;
    default:                return nullptr;
    }
}

void AppModel::sync_focus_state() {
    const WidgetId focused =
        router_ != nullptr ? router_->focused() : kNoWidget;
    auto apply = [focused](TextField *field) {
        if (field != nullptr) {
            field->set_focused(field->id() == focused);
        }
    };
    apply(password_field_);
    apply(confirm_field_);
    apply(search_field_);
    apply(issuer_field_);
    apply(label_field_);
    apply(secret_field_);
    apply(digits_field_);
    apply(period_field_);
    apply(backup_password_field_);
    apply(backup_confirm_field_);
}

// --- Vault actions --------------------------------------------------------

void AppModel::submit_primary() {
    if (vault_.state() == application::VaultState::Empty) {
        const std::string_view password = password_field_ != nullptr
                                              ? password_field_->text()
                                              : std::string_view{};
        const std::string_view confirm  = confirm_field_ != nullptr
                                              ? confirm_field_->text()
                                              : std::string_view{};
        if (password.empty()) {
            set_error("Password must not be empty.");
            return;
        }
        if (password != confirm) {
            set_error("Passwords do not match.");
            return;
        }
        auto result = vault_.create(password);
        if (!result) {
            set_error(result.error().message);
            return;
        }
        clear_error();
        clear_session_state();
        rebuild_screen();
        return;
    }

    if (vault_.state() == application::VaultState::Locked) {
        const std::string_view password = password_field_ != nullptr
                                              ? password_field_->text()
                                              : std::string_view{};
        if (password.empty()) {
            set_error("Password must not be empty.");
            return;
        }
        auto result = vault_.unlock(password);
        if (!result) {
            set_error(result.error().message);
            return;
        }
        clear_error();
        clear_session_state();
        rebuild_screen();
    }
}

void AppModel::lock_vault() {
    vault_.lock();
    clear_session_state();
    rebuild_screen();
}

bool AppModel::check_auto_lock() {
    if (vault_.auto_lock_if_idle()) {
        clear_session_state();
        rebuild_screen();
        return true;
    }
    return false;
}

// --- Account flow ---------------------------------------------------------

void AppModel::open_add_account() {
    if (!vault_.unlocked()) {
        return;
    }
    view_ = AccountView::AddAccount;
    editing_account_id_.clear();
    form_algorithm_  = domain::TotpAlgorithm::Sha1;
    secret_revealed_ = false;
    clear_error();
    clear_feedback();
    rebuild_screen();
}

void AppModel::open_edit_account(std::string_view id) {
    if (!vault_.unlocked()) {
        return;
    }
    const domain::TotpAccount *account = find_account(id);
    if (account == nullptr) {
        return;
    }
    view_               = AccountView::EditAccount;
    editing_account_id_ = std::string(id);
    form_algorithm_     = account->settings.algorithm;
    secret_revealed_    = false;
    clear_error();
    clear_feedback();
    rebuild_screen();
}

void AppModel::open_delete_account(std::string_view id) {
    if (!vault_.unlocked()) {
        return;
    }
    if (find_account(id) == nullptr) {
        return;
    }
    view_              = AccountView::DeleteConfirm;
    pending_delete_id_ = std::string(id);
    clear_error();
    clear_feedback();
    rebuild_screen();
}

void AppModel::cancel_form() {
    if (!vault_.unlocked() || view_ == AccountView::List) {
        return;
    }
    // The backup sub-screens return to the backup menu; the backup menu and
    // every other screen return to the account list. Leaving any backup
    // screen (including cancelling a pending file dialog) drops the backup
    // draft so a stale dialog result can never be applied later.
    const bool from_backup_sub_screen =
        view_ == AccountView::BackupExport ||
        view_ == AccountView::BackupImport ||
        view_ == AccountView::BackupImportConfirm;
    const bool from_backup_menu = view_ == AccountView::Backup;
    if (from_backup_sub_screen) {
        view_ = AccountView::Backup;
        reset_backup_state();
    } else {
        view_ = AccountView::List;
        if (from_backup_menu) {
            reset_backup_state();
        }
    }
    editing_account_id_.clear();
    pending_delete_id_.clear();
    secret_revealed_ = false;
    clear_error();
    clear_feedback();
    rebuild_screen();
}

void AppModel::cycle_algorithm() {
    if (!vault_.unlocked() || (view_ != AccountView::AddAccount &&
                               view_ != AccountView::EditAccount)) {
        return;
    }
    form_algorithm_ = next_algorithm(form_algorithm_);
    if (algorithm_button_ != nullptr) {
        algorithm_button_->set_label(algorithm_label(form_algorithm_));
    }
    clear_error();
}

void AppModel::toggle_secret_reveal() {
    if (!vault_.unlocked() ||
        (view_ != AccountView::AddAccount &&
         view_ != AccountView::EditAccount) ||
        secret_field_ == nullptr) {
        return;
    }
    secret_revealed_ = !secret_revealed_;
    secret_field_->set_masked(!secret_revealed_);
    if (reveal_secret_button_ != nullptr) {
        reveal_secret_button_->set_label(secret_revealed_ ? "Hide" : "Show");
    }
}

void AppModel::submit_account_form() {
    if (!vault_.unlocked() || (view_ != AccountView::AddAccount &&
                               view_ != AccountView::EditAccount)) {
        return;
    }
    if (issuer_field_ == nullptr || label_field_ == nullptr ||
        secret_field_ == nullptr || digits_field_ == nullptr ||
        period_field_ == nullptr) {
        return;
    }

    const std::optional<std::uint32_t> digits =
        parse_uint32(digits_field_->text());
    if (!digits.has_value()) {
        set_error("Digits must be a whole number between 6 and 8.");
        return;
    }
    const std::optional<std::uint32_t> period =
        parse_uint32(period_field_->text());
    if (!period.has_value()) {
        set_error("Period must be a whole number of seconds (at least 1).");
        return;
    }

    domain::TotpSettings settings;
    settings.algorithm      = form_algorithm_;
    settings.period_seconds = *period;
    settings.digits         = *digits;

    if (view_ == AccountView::AddAccount) {
        application::AccountInput input;
        input.issuer        = std::string(issuer_field_->text());
        input.label         = std::string(label_field_->text());
        input.secret_base32 = std::string(secret_field_->text());
        input.settings      = settings;
        auto result         = accounts_.add_account(input);
        if (!result) {
            set_error(ui_error_message(result.error()));
            return;
        }
        view_ = AccountView::List;
        editing_account_id_.clear();
        secret_revealed_ = false;
        clear_error();
        rebuild_screen();
        set_feedback("Account added.", false);
        return;
    }

    application::AccountUpdate update;
    update.issuer                      = std::string(issuer_field_->text());
    update.label                       = std::string(label_field_->text());
    const std::string_view secret_text = secret_field_->text();
    if (!secret_text.empty()) {
        update.secret_base32 = std::string(secret_text);
    }
    update.settings = settings;
    auto result     = accounts_.update_account(editing_account_id_, update);
    if (!result) {
        set_error(ui_error_message(result.error()));
        return;
    }
    view_ = AccountView::List;
    editing_account_id_.clear();
    secret_revealed_ = false;
    clear_error();
    rebuild_screen();
    set_feedback("Changes saved.", false);
}

void AppModel::confirm_delete() {
    if (!vault_.unlocked() || view_ != AccountView::DeleteConfirm ||
        pending_delete_id_.empty()) {
        return;
    }
    const std::string id = pending_delete_id_;
    auto result          = accounts_.delete_account(id);
    if (!result) {
        set_error(ui_error_message(result.error()));
        return;
    }
    remove_runtime(id);
    pending_delete_id_.clear();
    view_ = AccountView::List;
    clear_error();
    rebuild_screen();
    set_feedback("Account deleted.", false);
}

void AppModel::copy_account_code(std::string_view id) {
    if (!vault_.unlocked()) {
        return;
    }
    const domain::TotpAccount *account = find_account(id);
    if (account == nullptr) {
        return;
    }
    application::TotpRuntime &runtime = runtime_for(std::string(id));
    auto view                         = runtime.evaluate(*account);
    if (!view) {
        set_feedback(ui_error_message(view.error()), true);
        return;
    }
    if (!clipboard_) {
        set_feedback("Clipboard is unavailable.", true);
        return;
    }
    if (!clipboard_(view->code)) {
        set_feedback("Clipboard is unavailable.", true);
        return;
    }
    set_feedback("Code copied to clipboard.", false);
}

void AppModel::change_page(int delta) {
    if (!vault_.unlocked() || view_ != AccountView::List) {
        return;
    }
    const std::size_t count = page_count();
    std::size_t next        = page_index_;
    if (delta < 0) {
        if (next > 0) {
            --next;
        }
    } else if (delta > 0) {
        if (next + 1 < count) {
            ++next;
        }
    }
    if (next == page_index_) {
        return;
    }
    page_index_ = next;
    clear_feedback();
    refresh_account_rows();
}

// --- Backup flow ------------------------------------------------------------

void AppModel::reset_backup_state() noexcept {
    backup_path_.clear();
    backup_password_.clear();
    pending_dialog_id_ = 0;
}

void AppModel::open_backup() {
    if (!vault_.unlocked()) {
        return;
    }
    view_ = AccountView::Backup;
    reset_backup_state();
    clear_error();
    clear_feedback();
    rebuild_screen();
}

void AppModel::start_backup_dialog(FileDialogKind kind) {
    if (!vault_.unlocked() || view_ != AccountView::Backup) {
        return;
    }
    // The host tracks a single in-flight dialog id, so never launch a second
    // dialog while one is pending. The menu buttons are disabled while pending,
    // so this guard only matters for programmatic callers.
    if (pending_dialog_id_ != 0) {
        return;
    }
    if (!file_dialog_launcher_) {
        // No host dialog adapter is installed (tests, headless); report an
        // inline error rather than silently doing nothing.
        set_error("File dialogs are not available on this platform.");
        return;
    }
    clear_error();
    const std::uint64_t request_id = next_file_dialog_id_++;
    pending_dialog_id_             = request_id;
    pending_dialog_kind_           = kind;
    file_dialog_launcher_(request_id, kind);
    refresh_backup_controls();
}

void AppModel::request_backup_export() {
    start_backup_dialog(FileDialogKind::SaveBackup);
}

void AppModel::request_backup_import() {
    start_backup_dialog(FileDialogKind::OpenBackup);
}

void AppModel::refresh_backup_controls() {
    const bool busy = pending_dialog_id_ != 0;
    if (backup_export_button_ != nullptr) {
        backup_export_button_->set_enabled(!busy);
    }
    if (backup_import_button_ != nullptr) {
        backup_import_button_->set_enabled(!busy);
    }
    if (backup_back_button_ != nullptr) {
        backup_back_button_->set_enabled(!busy);
    }
    if (backup_status_label_ != nullptr) {
        backup_status_label_->set_text(
            busy ? "Waiting for the file dialog…" : ""
        );
    }
}

void AppModel::submit_backup_export() {
    if (!vault_.unlocked() || view_ != AccountView::BackupExport) {
        return;
    }
    if (backup_path_.empty()) {
        set_error("Choose a backup file first.");
        return;
    }
    const std::string_view password = backup_password_field_ != nullptr
                                          ? backup_password_field_->text()
                                          : std::string_view{};
    const std::string_view confirm  = backup_confirm_field_ != nullptr
                                          ? backup_confirm_field_->text()
                                          : std::string_view{};
    auto result                     = backup_.export_to_file(
        std::filesystem::path(backup_path_),
        password,
        confirm
    );
    if (!result) {
        set_error(ui_error_message(result.error()));
        return;
    }
    // Success: clear the draft and return to the account list with feedback.
    const std::string feedback = "Backup exported.";
    reset_backup_state();
    view_ = AccountView::List;
    clear_error();
    rebuild_screen();
    set_feedback(feedback, false);
}

void AppModel::submit_backup_import() {
    if (!vault_.unlocked() || view_ != AccountView::BackupImport) {
        return;
    }
    if (backup_path_.empty()) {
        set_error("Choose a backup file first.");
        return;
    }
    const std::string_view password = backup_password_field_ != nullptr
                                          ? backup_password_field_->text()
                                          : std::string_view{};
    // Decrypt and validate before asking for replacement confirmation, so a
    // wrong password or corrupt file never reaches the destructive step.
    auto read =
        backup_.read_file(std::filesystem::path(backup_path_), password);
    if (!read) {
        set_error(ui_error_message(read.error()));
        return;
    }
    backup_password_.assign(
        std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>(password.data()),
            password.size()
        )
    );
    view_ = AccountView::BackupImportConfirm;
    clear_error();
    rebuild_screen();
}

void AppModel::confirm_backup_import() {
    if (!vault_.unlocked() || view_ != AccountView::BackupImportConfirm) {
        return;
    }
    if (backup_path_.empty() || backup_password_.empty()) {
        set_error("The import session expired; start over.");
        view_ = AccountView::Backup;
        reset_backup_state();
        rebuild_screen();
        return;
    }
    const std::span<const std::uint8_t> password = backup_password_.bytes();
    const std::string_view password_view(
        reinterpret_cast<const char *>(password.data()),
        password.size()
    );
    auto result = backup_.import_from_file(
        std::filesystem::path(backup_path_),
        password_view
    );
    if (!result) {
        set_error(ui_error_message(result.error()));
        return;
    }
    // Success: adopt the imported data, clear the draft, and refresh the list.
    const std::string feedback = "Backup imported.";
    reset_backup_state();
    clear_session_state();
    clear_error();
    rebuild_screen();
    set_feedback(feedback, false);
}

// --- Auto-lock settings -----------------------------------------------------

void AppModel::open_auto_lock_settings() {
    if (!vault_.unlocked()) {
        return;
    }
    view_ = AccountView::AutoLockSettings;
    clear_error();
    clear_feedback();
    rebuild_screen();
}

void AppModel::apply_auto_lock_preset(std::uint32_t seconds) {
    if (!vault_.unlocked() || view_ != AccountView::AutoLockSettings) {
        return;
    }
    const domain::VaultData *data = vault_.data();
    if (data == nullptr) {
        return;
    }
    domain::VaultData next          = domain::clone_vault_data(*data);
    next.settings.auto_lock_seconds = seconds;
    auto result                     = vault_.commit(std::move(next));
    if (!result) {
        set_error(ui_error_message(result.error()));
        return;
    }
    clear_error();
    refresh_auto_lock_controls();
}

void AppModel::refresh_auto_lock_controls() {
    const domain::VaultData *data = vault_.data();
    const std::uint32_t current   = data != nullptr
                                        ? data->settings.auto_lock_seconds
                                        : domain::kDefaultAutoLockSeconds;
    if (auto_lock_current_label_ != nullptr) {
        auto_lock_current_label_->set_text(format_auto_lock_label(current));
    }
    for (std::size_t index = 0; index < 5; ++index) {
        Button *button = auto_lock_preset_buttons_[index];
        if (button != nullptr) {
            button->set_enabled(true);
        }
    }
}

// --- Screen construction --------------------------------------------------

void AppModel::reset_screen_state() noexcept {
    top_bar_            = nullptr;
    shell_              = nullptr;
    root_               = nullptr;
    title_label_        = nullptr;
    password_field_     = nullptr;
    confirm_field_      = nullptr;
    primary_button_     = nullptr;
    lock_button_        = nullptr;
    error_label_        = nullptr;
    search_field_       = nullptr;
    add_account_button_ = nullptr;
    prev_page_button_   = nullptr;
    next_page_button_   = nullptr;
    feedback_label_     = nullptr;
    empty_label_        = nullptr;
    page_label_         = nullptr;
    list_container_     = nullptr;
    visible_rows_       = 0;
    for (AccountRow *&row : rows_) {
        row = nullptr;
    }
    issuer_field_                = nullptr;
    label_field_                 = nullptr;
    secret_field_                = nullptr;
    digits_field_                = nullptr;
    period_field_                = nullptr;
    reveal_secret_button_        = nullptr;
    algorithm_button_            = nullptr;
    save_button_                 = nullptr;
    form_cancel_button_          = nullptr;
    delete_confirm_button_       = nullptr;
    delete_cancel_button_        = nullptr;
    backup_button_               = nullptr;
    theme_button_                = nullptr;
    auto_lock_button_            = nullptr;
    backup_export_button_        = nullptr;
    backup_import_button_        = nullptr;
    backup_back_button_          = nullptr;
    backup_password_field_       = nullptr;
    backup_confirm_field_        = nullptr;
    backup_export_submit_button_ = nullptr;
    backup_export_cancel_button_ = nullptr;
    backup_import_submit_button_ = nullptr;
    backup_import_cancel_button_ = nullptr;
    import_confirm_button_       = nullptr;
    import_cancel_button_        = nullptr;
    backup_status_label_         = nullptr;
    auto_lock_back_button_       = nullptr;
    auto_lock_current_label_     = nullptr;
    for (Button *&preset : auto_lock_preset_buttons_) {
        preset = nullptr;
    }
    // The screen's fields are gone, so any IME draft owned by them is too.
    composing_.clear();
    composing_end_   = 0;
    composing_field_ = kNoWidget;
    error_message_.clear();
}

void AppModel::clear_session_state() {
    view_ = AccountView::List;
    search_query_.clear();
    results_.clear();
    page_index_ = 0;
    editing_account_id_.clear();
    pending_delete_id_.clear();
    form_algorithm_  = domain::TotpAlgorithm::Sha1;
    secret_revealed_ = false;
    feedback_message_.clear();
    feedback_is_error_ = false;
    runtimes_.clear();
    reset_backup_state();
}

void AppModel::build_window_chrome() {
    top_bar_ = screen_.make<TopBar>();
    if (top_bar_ == nullptr) {
        return;
    }
    top_bar_->set_theme(theme_);
    // The toggle shows the mode a press switches to, matching the prototype.
    top_bar_->set_theme_icon(
        mode_ == ThemeMode::Light ? vars::MaterialId::kIconDarkMode
                                  : vars::MaterialId::kIconLightMode
    );
    top_bar_->set_app_title("Aus");
    top_bar_->set_status_text("Saved locally");
    top_bar_->configure_controls();

    if (top_bar_->theme_button() != nullptr) {
        top_bar_->theme_button()->set_id(kThemeId);
        theme_button_ = top_bar_->theme_button();
    }
    if (top_bar_->lock_button() != nullptr) {
        top_bar_->lock_button()->set_id(kLockId);
        lock_button_ = top_bar_->lock_button();
        // Nothing to lock until the vault is unlocked.
        lock_button_->set_enabled(vault_.unlocked());
    }
    if (top_bar_->minimize_button() != nullptr) {
        top_bar_->minimize_button()->set_id(kMinimizeId);
    }
    if (top_bar_->close_button() != nullptr) {
        top_bar_->close_button()->set_id(kCloseId);
    }

    shell_ = screen_.make<WindowShell>();
    if (shell_ != nullptr) {
        shell_->set_top_bar(top_bar_);
        shell_->set_content(root_);
    }
}

void AppModel::rebuild_screen() {
    screen_.reset();
    reset_screen_state();

    if (!vault_.unlocked()) {
        view_ = AccountView::List;
        editing_account_id_.clear();
        pending_delete_id_.clear();
    }

    switch (vault_.state()) {
    case application::VaultState::Empty:  build_create_screen(); break;
    case application::VaultState::Locked: build_unlock_screen(); break;
    case application::VaultState::Unlocked:
        if (view_ == AccountView::EditAccount &&
            find_account(editing_account_id_) == nullptr) {
            view_ = AccountView::List;
            editing_account_id_.clear();
        }
        if (view_ == AccountView::DeleteConfirm &&
            find_account(pending_delete_id_) == nullptr) {
            view_ = AccountView::List;
            pending_delete_id_.clear();
        }
        switch (view_) {
        case AccountView::List:        build_account_list_screen(); break;
        case AccountView::AddAccount:  build_account_form_screen(false); break;
        case AccountView::EditAccount: build_account_form_screen(true); break;
        case AccountView::DeleteConfirm: build_delete_screen(); break;
        case AccountView::Backup:        build_backup_screen(); break;
        case AccountView::BackupExport:  build_backup_export_screen(); break;
        case AccountView::BackupImport:  build_backup_import_screen(); break;
        case AccountView::BackupImportConfirm:
            build_import_confirm_screen();
            break;
        case AccountView::AutoLockSettings: build_auto_lock_screen(); break;
        }
        break;
    }

    // Wrap the freshly built screen in the persistent window chrome so the top
    // bar is present (and hit-testable) on every screen.
    build_window_chrome();

    Widget *router_root = shell_ != nullptr ? static_cast<Widget *>(shell_)
                                            : static_cast<Widget *>(root_);
    router_             = std::make_unique<InputRouter>(router_root);
    if (vault_.unlocked()) {
        switch (view_) {
        case AccountView::List:
            if (search_field_ != nullptr) {
                router_->focus(kSearchId);
            }
            break;
        case AccountView::AddAccount:
        case AccountView::EditAccount:
            if (issuer_field_ != nullptr) {
                router_->focus(kIssuerId);
            }
            break;
        case AccountView::DeleteConfirm:
            if (delete_cancel_button_ != nullptr) {
                router_->focus(kDeleteCancelId);
            }
            break;
        case AccountView::Backup:
            if (backup_export_button_ != nullptr) {
                router_->focus(kBackupExportId);
            }
            break;
        case AccountView::BackupExport:
        case AccountView::BackupImport:
            if (backup_password_field_ != nullptr) {
                router_->focus(kBackupPasswordId);
            }
            break;
        case AccountView::BackupImportConfirm:
            if (import_cancel_button_ != nullptr) {
                router_->focus(kImportCancelId);
            }
            break;
        case AccountView::AutoLockSettings:
            if (auto_lock_back_button_ != nullptr) {
                router_->focus(kAutoLockBackId);
            }
            break;
        }
    }
    sync_focus_state();
}

void AppModel::build_create_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kCardPadding);
    root_->set_gap(kCardGap);
    title_label_ = add_label(
        root_,
        "Create your vault",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight + 4.0F,
        TextAlign::Center
    );
    password_field_ = add_text_field(
        root_,
        kPasswordId,
        "Master password",
        true,
        kFieldHeight
    );
    confirm_field_ = add_text_field(
        root_,
        kConfirmId,
        "Confirm password",
        true,
        kFieldHeight
    );
    primary_button_ =
        add_button(root_, kPrimaryId, "Create vault", kButtonHeight);
    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );
}

void AppModel::build_unlock_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kCardPadding);
    root_->set_gap(kCardGap);
    title_label_ = add_label(
        root_,
        "Unlock vault",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight + 4.0F,
        TextAlign::Center
    );
    password_field_ = add_text_field(
        root_,
        kPasswordId,
        "Master password",
        true,
        kFieldHeight
    );
    primary_button_ = add_button(root_, kPrimaryId, "Unlock", kButtonHeight);
    error_label_    = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );
}

void AppModel::build_account_list_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    HorizontalContainer *header = screen_.make<HorizontalContainer>();
    if (header != nullptr) {
        header->set_gap(10.0F);
        root_->add_child(header);
        title_label_ = add_horizontal_label(
            header,
            "Accounts",
            vars::TextStyleId::kHeadlineMd,
            theme_.on_surface,
            kListTitleHeight,
            TextAlign::Left,
            true
        );
        backup_button_ = add_horizontal_button(
            header,
            kBackupId,
            "Backup",
            72.0F,
            kListTitleHeight,
            ButtonKind::Secondary
        );
        // Theme and lock live in the window top bar now; the list header keeps
        // the vault-level actions until the list screen is reworked (stage 4).
        auto_lock_button_ = add_horizontal_button(
            header,
            kAutoLockId,
            "Auto-lock",
            84.0F,
            kListTitleHeight,
            ButtonKind::Secondary
        );
    }

    HorizontalContainer *search_row = screen_.make<HorizontalContainer>();
    if (search_row != nullptr) {
        search_row->set_gap(8.0F);
        root_->add_child(search_row);
        search_field_ = add_horizontal_field(
            search_row,
            kSearchId,
            "Search accounts",
            false,
            kCompactFieldHeight,
            true
        );
        if (search_field_ != nullptr && !search_query_.empty()) {
            search_field_->insert_text(search_query_);
        }
        add_account_button_ = add_horizontal_button(
            search_row,
            kAddAccountId,
            "Add account",
            116.0F,
            kCompactFieldHeight,
            ButtonKind::Primary
        );
    }

    feedback_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.on_surface_variant,
        16.0F,
        TextAlign::Left
    );
    if (feedback_label_ != nullptr && !feedback_message_.empty()) {
        feedback_label_->set_text(feedback_message_);
        feedback_label_->set_text_color(
            feedback_is_error_ ? theme_.error : theme_.on_surface_variant
        );
    }

    empty_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodyMd,
        theme_.on_surface_variant,
        0.0F,
        TextAlign::Center
    );

    list_container_ = screen_.make<Container>();
    if (list_container_ != nullptr) {
        list_container_->set_gap(kRowGap);
        list_container_->set_padding(0.0F);
        root_->add_child(list_container_);
    }

    for (std::size_t slot = 0; slot < kRowsPerPage; ++slot) {
        AccountRow *account_row = screen_.make<AccountRow>();
        rows_[slot]             = account_row;
        if (account_row == nullptr) {
            continue;
        }
        account_row->set_theme(theme_);
        account_row->copy_button()->set_id(row_action_id(slot, kRowActionCopy));
        account_row->edit_button()->set_id(row_action_id(slot, kRowActionEdit));
        account_row->delete_button()->set_id(
            row_action_id(slot, kRowActionDelete)
        );
        account_row->set_active(false);
    }

    HorizontalContainer *footer = screen_.make<HorizontalContainer>();
    if (footer != nullptr) {
        footer->set_gap(8.0F);
        root_->add_child(footer);
        prev_page_button_ = add_horizontal_button(
            footer,
            kPrevPageId,
            "Previous",
            84.0F,
            kSmallButtonHeight,
            ButtonKind::Secondary
        );
        page_label_ = add_horizontal_label(
            footer,
            "",
            vars::TextStyleId::kLabelSm,
            theme_.on_surface_variant,
            kSmallButtonHeight,
            TextAlign::Center,
            true
        );
        next_page_button_ = add_horizontal_button(
            footer,
            kNextPageId,
            "Next",
            84.0F,
            kSmallButtonHeight,
            ButtonKind::Secondary
        );
    }

    refresh_account_rows();
}

void AppModel::build_account_form_screen(bool editing) {
    const domain::TotpAccount *account =
        editing ? find_account(editing_account_id_) : nullptr;
    if (editing && account == nullptr) {
        return;
    }
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    title_label_ = add_label(
        root_,
        editing ? "Edit account" : "Add account",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight,
        TextAlign::Center
    );

    issuer_field_ =
        add_text_field(root_, kIssuerId, "Issuer", false, kCompactFieldHeight);
    if (issuer_field_ != nullptr && account != nullptr) {
        issuer_field_->insert_text(account->issuer);
    }

    label_field_ =
        add_text_field(root_, kLabelId, "Label", false, kCompactFieldHeight);
    if (label_field_ != nullptr && account != nullptr) {
        label_field_->insert_text(account->label);
    }

    HorizontalContainer *secret_row = screen_.make<HorizontalContainer>();
    if (secret_row != nullptr) {
        secret_row->set_gap(8.0F);
        root_->add_child(secret_row);
        secret_field_ = add_horizontal_field(
            secret_row,
            kSecretId,
            editing ? "New secret (optional)" : "Base32 secret",
            true,
            kCompactFieldHeight,
            true
        );
        if (secret_field_ != nullptr) {
            secret_field_->set_masked(!secret_revealed_);
        }
        reveal_secret_button_ = add_horizontal_button(
            secret_row,
            kRevealSecretId,
            secret_revealed_ ? "Hide" : "Show",
            72.0F,
            kCompactFieldHeight,
            ButtonKind::Secondary
        );
    }

    HorizontalContainer *options_row = screen_.make<HorizontalContainer>();
    if (options_row != nullptr) {
        options_row->set_gap(8.0F);
        root_->add_child(options_row);
        algorithm_button_ = add_horizontal_button(
            options_row,
            kAlgorithmId,
            algorithm_label(form_algorithm_),
            120.0F,
            kCompactFieldHeight,
            ButtonKind::Secondary
        );
        digits_field_ = add_horizontal_field(
            options_row,
            kDigitsId,
            "Digits (6-8)",
            false,
            kCompactFieldHeight,
            true
        );
        if (digits_field_ != nullptr) {
            digits_field_->insert_text(
                account != nullptr ? std::to_string(account->settings.digits)
                                   : std::string("6")
            );
        }
        period_field_ = add_horizontal_field(
            options_row,
            kPeriodId,
            "Period (s)",
            false,
            kCompactFieldHeight,
            true
        );
        if (period_field_ != nullptr) {
            period_field_->insert_text(
                account != nullptr
                    ? std::to_string(account->settings.period_seconds)
                    : std::string("30")
            );
        }
    }

    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Left
    );

    HorizontalContainer *buttons_row = screen_.make<HorizontalContainer>();
    if (buttons_row != nullptr) {
        buttons_row->set_gap(8.0F);
        root_->add_child(buttons_row);
        form_cancel_button_ = add_horizontal_button(
            buttons_row,
            kFormCancelId,
            "Cancel",
            100.0F,
            kCompactButtonHeight,
            ButtonKind::Secondary
        );
        save_button_ = add_stretch_button(
            buttons_row,
            kSaveId,
            editing ? "Save changes" : "Add account",
            kCompactButtonHeight,
            ButtonKind::Primary
        );
    }
}

void AppModel::build_delete_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    title_label_ = add_label(
        root_,
        "Delete account?",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight,
        TextAlign::Center
    );
    add_label(
        root_,
        "This account and its codes cannot be recovered after deletion.",
        vars::TextStyleId::kBodyMd,
        theme_.on_surface_variant,
        44.0F,
        TextAlign::Center
    );
    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );

    HorizontalContainer *buttons_row = screen_.make<HorizontalContainer>();
    if (buttons_row != nullptr) {
        buttons_row->set_gap(8.0F);
        root_->add_child(buttons_row);
        delete_cancel_button_ = add_stretch_button(
            buttons_row,
            kDeleteCancelId,
            "Cancel",
            kCompactButtonHeight,
            ButtonKind::Secondary
        );
        delete_confirm_button_ = add_stretch_button(
            buttons_row,
            kDeleteConfirmId,
            "Delete",
            kCompactButtonHeight,
            ButtonKind::Danger
        );
    }
}

void AppModel::build_backup_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    title_label_ = add_label(
        root_,
        "Backup",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight,
        TextAlign::Center
    );
    add_label(
        root_,
        "Export an encrypted copy of your vault, or import one.",
        vars::TextStyleId::kBodySm,
        theme_.on_surface_variant,
        36.0F,
        TextAlign::Center
    );
    backup_status_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.on_surface_variant,
        kErrorHeight,
        TextAlign::Center
    );
    backup_export_button_ =
        add_button(root_, kBackupExportId, "Export backup", kButtonHeight);
    backup_import_button_ = add_button(
        root_,
        kBackupImportId,
        "Import backup",
        kButtonHeight,
        ButtonKind::Secondary
    );
    backup_back_button_ = add_button(
        root_,
        kBackupBackId,
        "Back",
        kButtonHeight,
        ButtonKind::Secondary
    );
    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );
    refresh_backup_controls();
}

void AppModel::build_backup_export_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    title_label_ = add_label(
        root_,
        "Export backup",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight,
        TextAlign::Center
    );
    const std::string file_label =
        "File: " + short_file_name(std::filesystem::path(backup_path_));
    add_label(
        root_,
        file_label.c_str(),
        vars::TextStyleId::kBodySm,
        theme_.on_surface_variant,
        kErrorHeight,
        TextAlign::Center
    );
    backup_password_field_ = add_text_field(
        root_,
        kBackupPasswordId,
        "Backup password",
        true,
        kCompactFieldHeight
    );
    backup_confirm_field_ = add_text_field(
        root_,
        kBackupConfirmId,
        "Confirm backup password",
        true,
        kCompactFieldHeight
    );
    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );

    HorizontalContainer *buttons_row = screen_.make<HorizontalContainer>();
    if (buttons_row != nullptr) {
        buttons_row->set_gap(8.0F);
        root_->add_child(buttons_row);
        backup_export_cancel_button_ = add_stretch_button(
            buttons_row,
            kBackupExportCancelId,
            "Cancel",
            kCompactButtonHeight,
            ButtonKind::Secondary
        );
        backup_export_submit_button_ = add_stretch_button(
            buttons_row,
            kBackupExportSubmitId,
            "Export",
            kCompactButtonHeight,
            ButtonKind::Primary
        );
    }
}

void AppModel::build_backup_import_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    title_label_ = add_label(
        root_,
        "Import backup",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight,
        TextAlign::Center
    );
    const std::string file_label =
        "File: " + short_file_name(std::filesystem::path(backup_path_));
    add_label(
        root_,
        file_label.c_str(),
        vars::TextStyleId::kBodySm,
        theme_.on_surface_variant,
        kErrorHeight,
        TextAlign::Center
    );
    backup_password_field_ = add_text_field(
        root_,
        kBackupPasswordId,
        "Backup password",
        true,
        kCompactFieldHeight
    );
    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );

    HorizontalContainer *buttons_row = screen_.make<HorizontalContainer>();
    if (buttons_row != nullptr) {
        buttons_row->set_gap(8.0F);
        root_->add_child(buttons_row);
        backup_import_cancel_button_ = add_stretch_button(
            buttons_row,
            kBackupImportCancelId,
            "Cancel",
            kCompactButtonHeight,
            ButtonKind::Secondary
        );
        backup_import_submit_button_ = add_stretch_button(
            buttons_row,
            kBackupImportSubmitId,
            "Continue",
            kCompactButtonHeight,
            ButtonKind::Primary
        );
    }
}

void AppModel::build_import_confirm_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    title_label_ = add_label(
        root_,
        "Replace vault?",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight,
        TextAlign::Center
    );
    add_label(
        root_,
        "Importing replaces all current accounts and settings. This cannot be "
        "undone.",
        vars::TextStyleId::kBodyMd,
        theme_.on_surface_variant,
        44.0F,
        TextAlign::Center
    );
    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );

    HorizontalContainer *buttons_row = screen_.make<HorizontalContainer>();
    if (buttons_row != nullptr) {
        buttons_row->set_gap(8.0F);
        root_->add_child(buttons_row);
        import_cancel_button_ = add_stretch_button(
            buttons_row,
            kImportCancelId,
            "Cancel",
            kCompactButtonHeight,
            ButtonKind::Secondary
        );
        import_confirm_button_ = add_stretch_button(
            buttons_row,
            kImportConfirmId,
            "Replace vault",
            kCompactButtonHeight,
            ButtonKind::Danger
        );
    }
}

void AppModel::build_auto_lock_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kListPadding);
    root_->set_gap(kListGap);

    title_label_ = add_label(
        root_,
        "Auto-lock",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kListTitleHeight,
        TextAlign::Center
    );
    auto_lock_current_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodyMd,
        theme_.on_surface,
        24.0F,
        TextAlign::Center
    );
    add_label(
        root_,
        "The vault locks after this much inactivity.",
        vars::TextStyleId::kBodySm,
        theme_.on_surface_variant,
        36.0F,
        TextAlign::Center
    );

    HorizontalContainer *preset_row = screen_.make<HorizontalContainer>();
    if (preset_row != nullptr) {
        preset_row->set_gap(8.0F);
        root_->add_child(preset_row);
        for (std::size_t index = 0; index < 5; ++index) {
            const AutoLockPreset &preset     = kAutoLockPresets[index];
            auto_lock_preset_buttons_[index] = add_stretch_button(
                preset_row,
                preset.id,
                preset.label,
                kCompactButtonHeight,
                ButtonKind::Secondary
            );
        }
    }

    auto_lock_back_button_ = add_button(
        root_,
        kAutoLockBackId,
        "Back",
        kButtonHeight,
        ButtonKind::Secondary
    );
    error_label_ = add_label(
        root_,
        "",
        vars::TextStyleId::kBodySm,
        theme_.error,
        kErrorHeight,
        TextAlign::Center
    );
    refresh_auto_lock_controls();
}

// --- List data ------------------------------------------------------------

const domain::TotpAccount *
AppModel::find_account(std::string_view id) const noexcept {
    const domain::VaultData *data = vault_.data();
    if (data == nullptr) {
        return nullptr;
    }
    for (const domain::TotpAccount &account : data->accounts) {
        if (account.id == id) {
            return &account;
        }
    }
    return nullptr;
}

application::TotpRuntime &AppModel::runtime_for(const std::string &id) {
    for (AccountRuntime &entry : runtimes_) {
        if (entry.id == id) {
            return entry.runtime;
        }
    }
    runtimes_.emplace_back(id, wall_clock_, monotonic_clock_);
    return runtimes_.back().runtime;
}

void AppModel::remove_runtime(std::string_view id) {
    runtimes_.erase(
        std::remove_if(
            runtimes_.begin(),
            runtimes_.end(),
            [id](const AccountRuntime &entry) { return entry.id == id; }
        ),
        runtimes_.end()
    );
}

void AppModel::prune_runtimes() {
    runtimes_.erase(
        std::remove_if(
            runtimes_.begin(),
            runtimes_.end(),
            [this](const AccountRuntime &entry) {
                return find_account(entry.id) == nullptr;
            }
        ),
        runtimes_.end()
    );
}

std::size_t AppModel::page_count() const noexcept {
    if (results_.empty()) {
        return 1;
    }
    return (results_.size() + kRowsPerPage - 1) / kRowsPerPage;
}

void AppModel::refresh_account_rows() {
    if (!vault_.unlocked() || list_container_ == nullptr) {
        return;
    }
    prune_runtimes();
    auto found = accounts_.search_accounts(search_query_);
    if (!found) {
        results_.clear();
        set_feedback(ui_error_message(found.error()), true);
    } else {
        results_ = std::move(*found);
    }
    page_index_ = std::min(page_index_, page_count() - 1);

    list_container_->clear_children();
    visible_rows_           = 0;
    const std::size_t start = page_index_ * kRowsPerPage;
    for (std::size_t slot = 0; slot < kRowsPerPage; ++slot) {
        AccountRow *account_row = rows_[slot];
        if (account_row == nullptr) {
            continue;
        }
        if (start + slot >= results_.size()) {
            account_row->set_active(false);
            continue;
        }
        const application::AccountSummary &summary = results_[start + slot];
        account_row->set_account(summary.issuer, summary.label);
        account_row->set_active(true);
        list_container_->add_child(account_row);
        ++visible_rows_;
    }

    if (router_ != nullptr) {
        const WidgetId focused = router_->focused();
        const WidgetId row_end =
            kRowActionBase +
            static_cast<WidgetId>(kRowsPerPage) * kRowActionsPerRow;
        if (focused >= kRowActionBase && focused < row_end) {
            router_->focus(kSearchId);
        }
    }

    if (empty_label_ != nullptr) {
        if (results_.empty()) {
            empty_label_->set_text(
                has_non_whitespace(search_query_)
                    ? "No accounts match your search."
                    : "No accounts yet. Add your first account."
            );
            empty_label_->set_preferred_size({0.0F, 64.0F});
        } else {
            empty_label_->set_text("");
            empty_label_->set_preferred_size({0.0F, 0.0F});
        }
    }
    refresh_list_chrome();
    refresh_list_codes();
}

void AppModel::refresh_list_chrome() {
    if (prev_page_button_ != nullptr) {
        prev_page_button_->set_enabled(page_index_ > 0);
    }
    if (next_page_button_ != nullptr) {
        next_page_button_->set_enabled(page_index_ + 1 < page_count());
    }
    if (page_label_ != nullptr) {
        if (results_.empty()) {
            page_label_->set_text("");
        } else {
            const std::string label = "Page " +
                                      std::to_string(page_index_ + 1) + " of " +
                                      std::to_string(page_count());
            page_label_->set_text(label);
        }
    }
}

void AppModel::refresh_list_codes() {
    if (!vault_.unlocked() || view_ != AccountView::List) {
        return;
    }
    const std::size_t start = page_index_ * kRowsPerPage;
    for (std::size_t slot = 0; slot < visible_rows_; ++slot) {
        AccountRow *account_row = rows_[slot];
        if (account_row == nullptr) {
            continue;
        }
        const std::size_t index = start + slot;
        if (index >= results_.size()) {
            account_row->set_code(std::string_view{});
            account_row->set_progress_permille(0);
            continue;
        }
        const domain::TotpAccount *account = find_account(results_[index].id);
        if (account == nullptr) {
            account_row->set_code(std::string_view{});
            account_row->set_progress_permille(0);
            continue;
        }
        application::TotpRuntime &runtime = runtime_for(account->id);
        auto view                         = runtime.evaluate(*account);
        if (!view) {
            account_row->set_code(std::string_view{});
            account_row->set_progress_permille(0);
            continue;
        }
        account_row->set_code(view->code);
        account_row->set_progress_permille(view->progress_permille);
    }
}

// --- Widget factories -----------------------------------------------------

Button *AppModel::configure_button(
    Button *button,
    WidgetId id,
    const char *label,
    float preferred_width,
    float height,
    ButtonKind kind
) {
    button->set_id(id);
    button->set_flag(InteractionFlag::Hoverable);
    button->set_flag(InteractionFlag::Pressable);
    button->set_flag(InteractionFlag::Focusable);
    button->set_label(label);
    button->set_text_style(
        height <= kListTitleHeight ? vars::TextStyleId::kLabelSm
                                   : vars::TextStyleId::kLabelLg
    );
    button->set_preferred_size({preferred_width, height});
    button->skins().set(VisualState::Normal, button_normal_skin(kind));
    button->skins().set(VisualState::Hovered, button_normal_skin(kind));
    button->skins().set(VisualState::Pressed, button_pressed_skin(kind));
    button->skins().set(VisualState::Dragging, button_pressed_skin(kind));
    button->skins().set(VisualState::Disabled, button_disabled_skin());
    return button;
}

TextField *AppModel::configure_text_field(
    TextField *field,
    WidgetId id,
    const char *placeholder,
    bool masked,
    float height
) {
    field->set_id(id);
    // Focusable for keyboard input; Draggable so the router captures pointer
    // presses for caret placement and drag selection.
    field->set_flag(InteractionFlag::Focusable);
    field->set_flag(InteractionFlag::Draggable);
    field->set_placeholder(placeholder);
    field->set_masked(masked);
    field->set_text_style(vars::TextStyleId::kBodyMd);
    field->set_text_color(theme_.on_surface);
    field->set_placeholder_color(theme_.on_surface_variant);
    field->set_preferred_size({0.0F, height});
    field->skins().set(VisualState::Normal, field_skin());
    field->skins().set(VisualState::Hovered, field_skin());
    field->skins().set(VisualState::Pressed, field_skin());
    field->skins().set(VisualState::Dragging, field_skin());
    field->skins().set(VisualState::Disabled, field_disabled_skin());
    return field;
}

Label *AppModel::configure_label(
    Label *label,
    const char *text,
    vars::TextStyleId style,
    Color color,
    float height,
    TextAlign align
) {
    label->set_text(text);
    label->set_text_style(style);
    label->set_text_color(color);
    label->set_text_align(align);
    label->set_preferred_size({0.0F, height});
    return label;
}

Button *AppModel::add_button(
    Container *parent,
    WidgetId id,
    const char *label,
    float height,
    ButtonKind kind
) {
    Button *button = screen_.make<Button>();
    if (button == nullptr) {
        return nullptr;
    }
    configure_button(button, id, label, 0.0F, height, kind);
    parent->add_child(button);
    return button;
}

TextField *AppModel::add_text_field(
    Container *parent,
    WidgetId id,
    const char *placeholder,
    bool masked,
    float height
) {
    TextField *field = screen_.make<TextField>();
    if (field == nullptr) {
        return nullptr;
    }
    configure_text_field(field, id, placeholder, masked, height);
    parent->add_child(field);
    return field;
}

Label *AppModel::add_label(
    Container *parent,
    const char *text,
    vars::TextStyleId style,
    Color color,
    float height,
    TextAlign align
) {
    Label *label = screen_.make<Label>();
    if (label == nullptr) {
        return nullptr;
    }
    configure_label(label, text, style, color, height, align);
    parent->add_child(label);
    return label;
}

Button *AppModel::add_horizontal_button(
    HorizontalContainer *parent,
    WidgetId id,
    const char *label,
    float width,
    float height,
    ButtonKind kind
) {
    Button *button = screen_.make<Button>();
    if (button == nullptr) {
        return nullptr;
    }
    configure_button(button, id, label, width, height, kind);
    parent->add_child(button, false);
    return button;
}

Button *AppModel::add_stretch_button(
    HorizontalContainer *parent,
    WidgetId id,
    const char *label,
    float height,
    ButtonKind kind
) {
    Button *button = screen_.make<Button>();
    if (button == nullptr) {
        return nullptr;
    }
    configure_button(button, id, label, 0.0F, height, kind);
    parent->add_child(button, true);
    return button;
}

TextField *AppModel::add_horizontal_field(
    HorizontalContainer *parent,
    WidgetId id,
    const char *placeholder,
    bool masked,
    float height,
    bool stretch
) {
    TextField *field = screen_.make<TextField>();
    if (field == nullptr) {
        return nullptr;
    }
    configure_text_field(field, id, placeholder, masked, height);
    parent->add_child(field, stretch);
    return field;
}

Label *AppModel::add_horizontal_label(
    HorizontalContainer *parent,
    const char *text,
    vars::TextStyleId style,
    Color color,
    float height,
    TextAlign align,
    bool stretch
) {
    Label *label = screen_.make<Label>();
    if (label == nullptr) {
        return nullptr;
    }
    configure_label(label, text, style, color, height, align);
    parent->add_child(label, stretch);
    return label;
}

// --- Skins ----------------------------------------------------------------

Skin AppModel::button_normal_skin(ButtonKind kind) const {
    Skin skin;
    skin.corner_radius = kControlRadius;
    switch (kind) {
    case ButtonKind::Primary:
        skin.background = theme_.primary;
        skin.foreground = theme_.on_primary;
        break;
    case ButtonKind::Secondary:
        skin.background = theme_.surface_container_high;
        skin.foreground = theme_.on_surface;
        break;
    case ButtonKind::Danger:
        skin.background = theme_.error;
        skin.foreground = theme_.on_error;
        break;
    }
    return skin;
}

Skin AppModel::button_pressed_skin(ButtonKind kind) const {
    Skin skin;
    if (kind == ButtonKind::Danger) {
        skin.background = theme_.error;
        skin.foreground = theme_.on_error;
    } else {
        skin.background = theme_.primary_container;
        skin.foreground = theme_.on_primary_container;
    }
    skin.corner_radius = kControlRadius;
    return skin;
}

Skin AppModel::button_disabled_skin() const {
    Skin skin;
    skin.background    = theme_.surface_container_high;
    skin.foreground    = theme_.on_surface_variant;
    skin.corner_radius = kControlRadius;
    return skin;
}

Skin AppModel::field_skin() const {
    Skin skin;
    skin.background    = theme_.surface;
    skin.foreground    = theme_.on_surface;
    skin.corner_radius = kControlRadius;
    return skin;
}

Skin AppModel::field_disabled_skin() const {
    Skin skin;
    skin.background    = theme_.surface_container_high;
    skin.foreground    = theme_.on_surface_variant;
    skin.corner_radius = kControlRadius;
    return skin;
}

// --- Feedback and errors --------------------------------------------------

void AppModel::set_feedback(std::string message, bool is_error) {
    feedback_message_  = std::move(message);
    feedback_is_error_ = is_error;
    if (feedback_label_ != nullptr) {
        feedback_label_->set_text(feedback_message_);
        feedback_label_->set_text_color(
            is_error ? theme_.error : theme_.on_surface_variant
        );
    }
}

void AppModel::clear_feedback() {
    if (feedback_message_.empty() && !feedback_is_error_) {
        return;
    }
    feedback_message_.clear();
    feedback_is_error_ = false;
    if (feedback_label_ != nullptr) {
        feedback_label_->set_text("");
    }
}

void AppModel::set_error(std::string message) {
    error_message_ = std::move(message);
    refresh_error_label();
}

void AppModel::clear_error() {
    if (error_message_.empty()) {
        return;
    }
    error_message_.clear();
    refresh_error_label();
}

void AppModel::refresh_error_label() {
    if (error_label_ != nullptr) {
        error_label_->set_text(error_message_);
    }
}

} // namespace aus::desktop::ui
