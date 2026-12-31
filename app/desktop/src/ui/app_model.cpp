#include <aus/desktop/ui/app_model.hpp>

#include <aus/desktop/application/vault_error.hpp>

#include <vars/typography.hpp>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace aus::desktop::ui {

namespace {

constexpr float kCardWidth           = 400.0F;
constexpr float kListCardWidth       = 720.0F;
constexpr float kFormCardWidth       = 480.0F;
constexpr float kDeleteCardWidth     = 440.0F;
constexpr float kWindowMargin        = 24.0F;
constexpr float kWideWindowMargin    = 16.0F;
constexpr float kCardPadding         = 24.0F;
constexpr float kListPadding         = 16.0F;
constexpr float kCardGap             = 12.0F;
constexpr float kListGap             = 8.0F;
constexpr float kCardCornerRadius    = 12.0F;
constexpr float kFieldHeight         = 44.0F;
constexpr float kCompactFieldHeight  = 40.0F;
constexpr float kButtonHeight        = 44.0F;
constexpr float kCompactButtonHeight = 40.0F;
constexpr float kSmallButtonHeight   = 28.0F;
constexpr float kListTitleHeight     = 32.0F;
constexpr float kErrorHeight         = 20.0F;
constexpr float kControlRadius       = 8.0F;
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

float AppModel::card_max_width() const noexcept {
    if (!vault_.unlocked()) {
        return kCardWidth;
    }
    switch (view_) {
    case AccountView::List:          return kListCardWidth;
    case AccountView::AddAccount:
    case AccountView::EditAccount:   return kFormCardWidth;
    case AccountView::DeleteConfirm: return kDeleteCardWidth;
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
    const float margin     = window_margin();
    const float card_width = std::min(
        card_max_width(),
        std::max(0.0F, window_width - 2.0F * margin)
    );
    const Vec2 measured = root_->measure(LayoutConstraints{card_width, -1.0F});
    const float card_x  = std::max(margin, (window_width - card_width) / 2.0F);
    const float card_y  = std::max(margin, (window_height - measured.y) / 2.0F);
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
    if (root_ == nullptr) {
        return;
    }
    draw_list->add_solid_rect(
        root_->bounds(),
        theme_.surface_container,
        kCardCornerRadius
    );
    const DrawContext context{draw_list, &resources_};
    root_->draw(context);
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
    const Widget *focused_widget = find_widget(root_, focused);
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
        field->insert_text(action.text);
        if (field == search_field_) {
            search_query_ = std::string(field->text());
            page_index_   = 0;
            clear_feedback();
            refresh_account_rows();
        } else {
            clear_error();
        }
        break;
    }
    case UiActionKind::KeyPressed:
        if (action.key == KeyCode::Backspace) {
            TextField *field = focused_text_field(action.widget);
            if (field != nullptr) {
                field->backspace();
                if (field == search_field_) {
                    search_query_ = std::string(field->text());
                    page_index_   = 0;
                    clear_feedback();
                    refresh_account_rows();
                } else {
                    clear_error();
                }
            }
        } else if (action.key == KeyCode::Escape) {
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
                }
            }
        }
        break;
    case UiActionKind::FocusChanged:
    case UiActionKind::Pressed:
    case UiActionKind::Dragged:
    case UiActionKind::KeyReleased:  break;
    }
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
    case kDeleteCancelId:  return true;
    default:               break;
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
    default:               handle_row_action(id); break;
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
    case kPasswordId: return password_field_;
    case kConfirmId:  return confirm_field_;
    case kSearchId:   return search_field_;
    case kIssuerId:   return issuer_field_;
    case kLabelId:    return label_field_;
    case kSecretId:   return secret_field_;
    case kDigitsId:   return digits_field_;
    case kPeriodId:   return period_field_;
    default:          return nullptr;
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
    view_ = AccountView::List;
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
    clipboard_(view->code);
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

// --- Screen construction --------------------------------------------------

void AppModel::reset_screen_state() noexcept {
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
    issuer_field_          = nullptr;
    label_field_           = nullptr;
    secret_field_          = nullptr;
    digits_field_          = nullptr;
    period_field_          = nullptr;
    reveal_secret_button_  = nullptr;
    algorithm_button_      = nullptr;
    save_button_           = nullptr;
    form_cancel_button_    = nullptr;
    delete_confirm_button_ = nullptr;
    delete_cancel_button_  = nullptr;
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
        }
        break;
    }

    router_ = std::make_unique<InputRouter>(
        root_ != nullptr ? static_cast<Widget *>(root_) : nullptr
    );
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
        header->set_gap(12.0F);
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
        lock_button_ = add_horizontal_button(
            header,
            kLockId,
            "Lock",
            80.0F,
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
    field->set_flag(InteractionFlag::Focusable);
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
