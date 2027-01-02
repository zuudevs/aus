#pragma once

#include <aus/desktop/application/account_service.hpp>
#include <aus/desktop/application/backup_service.hpp>
#include <aus/desktop/application/totp_runtime.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/domain/secure_bytes.hpp>
#include <aus/desktop/domain/totp_algorithm.hpp>
#include <aus/desktop/ui/arenas.hpp>
#include <aus/desktop/ui/draw_list.hpp>
#include <aus/desktop/ui/input.hpp>
#include <aus/desktop/ui/skins.hpp>
#include <aus/desktop/ui/theme.hpp>
#include <aus/desktop/ui/widget.hpp>
#include <aus/desktop/ui/widgets.hpp>

#include <vars/typography.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aus::desktop::ui {

/// File dialog kind requested by `AppModel`; the host maps it to a platform
/// save or open dialog with the matching backup filter.
enum class FileDialogKind : std::uint8_t {
    SaveBackup,
    OpenBackup,
};

/// Result reported back by the host for one file dialog request.
enum class FileDialogResultKind : std::uint8_t {
    Selected,
    Cancelled,
    Failed,
};

/// Window-level command the model requests from the host, which owns the
/// native window. The top bar's minimize and close controls emit these; theme
/// switching and vault locking stay model-side and never reach the host.
enum class WindowControlCommand : std::uint8_t {
    Minimize,
    Close,
};

struct FileDialogResult {
    FileDialogResultKind kind{FileDialogResultKind::Cancelled};
    std::string path;
    std::string error;
};

/// Headless application model for the desktop UI: it owns the vault and
/// account service interaction, the TOTP runtimes, the theme, the widget
/// arenas, and the current screen, and it turns `InputEvent`s into service
/// calls, clipboard writes, and screen transitions.
///
/// The model never touches SDL. The host (see `application.cpp`) owns the
/// window, the `FrameArena`, the `DrawList`, the `Renderer`, and the platform
/// clipboard callback; each frame it calls `arrange`, `update`, and `draw`,
/// then renders the emitted draw list. Keeping the model SDL-free makes the
/// vault and account flows, validation, TOTP countdowns, and text routing
/// unit-testable without a window system.
class AppModel {
public:
    /// Stable widget ids used to map router actions back to screen controls.
    static constexpr WidgetId kPasswordId = 1;
    static constexpr WidgetId kConfirmId  = 2;
    static constexpr WidgetId kPrimaryId  = 3;
    static constexpr WidgetId kLockId     = 4;

    static constexpr WidgetId kSearchId        = 10;
    static constexpr WidgetId kAddAccountId    = 11;
    static constexpr WidgetId kPrevPageId      = 12;
    static constexpr WidgetId kNextPageId      = 13;
    static constexpr WidgetId kIssuerId        = 20;
    static constexpr WidgetId kLabelId         = 21;
    static constexpr WidgetId kSecretId        = 22;
    static constexpr WidgetId kAlgorithmId     = 23;
    static constexpr WidgetId kDigitsId        = 24;
    static constexpr WidgetId kPeriodId        = 25;
    static constexpr WidgetId kRevealSecretId  = 26;
    static constexpr WidgetId kSaveId          = 27;
    static constexpr WidgetId kFormCancelId    = 28;
    static constexpr WidgetId kDeleteConfirmId = 30;
    static constexpr WidgetId kDeleteCancelId  = 31;

    // List header actions.
    static constexpr WidgetId kBackupId   = 40;
    static constexpr WidgetId kThemeId    = 41;
    static constexpr WidgetId kAutoLockId = 42;

    // Backup menu and export form.
    static constexpr WidgetId kBackupExportId       = 43;
    static constexpr WidgetId kBackupImportId       = 44;
    static constexpr WidgetId kBackupBackId         = 45;
    static constexpr WidgetId kBackupPasswordId     = 46;
    static constexpr WidgetId kBackupConfirmId      = 47;
    static constexpr WidgetId kBackupExportSubmitId = 48;
    static constexpr WidgetId kBackupExportCancelId = 49;

    // Backup import flow.
    static constexpr WidgetId kBackupImportSubmitId = 50;
    static constexpr WidgetId kBackupImportCancelId = 51;
    static constexpr WidgetId kImportConfirmId      = 52;
    static constexpr WidgetId kImportCancelId       = 53;

    // Auto-lock settings.
    static constexpr WidgetId kAutoLockBackId = 54;

    static constexpr WidgetId kAutoLock1MinId  = 60;
    static constexpr WidgetId kAutoLock5MinId  = 61;
    static constexpr WidgetId kAutoLock15MinId = 62;
    static constexpr WidgetId kAutoLock30MinId = 63;
    static constexpr WidgetId kAutoLockNeverId = 64;

    // Window chrome (borderless top bar) controls.
    static constexpr WidgetId kMinimizeId = 70;
    static constexpr WidgetId kCloseId    = 71;

    /// Row action ids occupy `kRowActionBase + slot * kRowActionsPerRow +
    /// action` for the bounded visible row slots.
    static constexpr WidgetId kRowActionBase    = 100;
    static constexpr WidgetId kRowActionsPerRow = 4;
    static constexpr WidgetId kRowActionCopy    = 0;
    static constexpr WidgetId kRowActionEdit    = 1;
    static constexpr WidgetId kRowActionDelete  = 2;

    [[nodiscard]] static constexpr WidgetId
    row_action_id(std::size_t slot, WidgetId action) noexcept {
        return kRowActionBase +
               static_cast<WidgetId>(slot) * kRowActionsPerRow + action;
    }

    /// Maximum account rows mounted at once; the rest are reached by paging.
    static constexpr std::size_t kRowsPerPage = 3;

    static constexpr std::size_t kScreenCapacity   = std::size_t{32} * 1024;
    static constexpr std::size_t kResourceCapacity = std::size_t{4} * 1024;
    static constexpr std::size_t kDrawCommandCount = 256;

    /// Which unlocked screen is active.
    enum class AccountView : std::uint8_t {
        List,
        AddAccount,
        EditAccount,
        DeleteConfirm,
        Backup,
        BackupExport,
        BackupImport,
        BackupImportConfirm,
        AutoLockSettings,
    };

    /// Platform clipboard writer injected by the host; the model only ever
    /// passes the current code or an explicit copy / cut selection, never logs
    /// or persists it. Returns whether the write succeeded; a failed cut
    /// keeps the selection instead of losing it.
    using ClipboardWriter = std::function<bool(std::string_view)>;

    /// Platform clipboard reader injected by the host for paste; returns
    /// `std::nullopt` when the clipboard is unavailable or unreadable.
    using ClipboardReader = std::function<std::optional<std::string>()>;

    /// Host-provided text measurement (font metrics) used to position the
    /// caret and selection highlight and to map pointer positions onto code
    /// point boundaries. Returns the rendered width of `text` in pixels for
    /// `style`; unset means caret geometry is not drawn and pointer placement
    /// is ignored.
    using TextMeasurer =
        std::function<float(vars::TextStyleId style, std::string_view text)>;

    /// Host adapter that opens a save/open file dialog for `request_id`. The
    /// host reports the outcome through `complete_file_dialog`; results with a
    /// stale id (after lock, auto-lock, or leaving the flow) are ignored.
    using FileDialogLauncher =
        std::function<void(std::uint64_t request_id, FileDialogKind kind)>;

    /// Host adapter that performs window-level commands (minimize, close) on
    /// the native window. Empty means window controls are inert.
    using WindowControlHandler =
        std::function<void(WindowControlCommand command)>;

    explicit AppModel(
        application::VaultService &vault,
        ThemeMode mode                                 = ThemeMode::Light,
        application::TotpRuntime::WallClock wall_clock = {},
        application::TotpRuntime::MonotonicClock monotonic_clock = {},
        ClipboardWriter clipboard                                = {}
    );

    AppModel(const AppModel &)            = delete;
    AppModel &operator=(const AppModel &) = delete;

    void set_theme_mode(ThemeMode mode);
    void toggle_theme();
    [[nodiscard]] const Theme &theme() const noexcept { return theme_; }
    [[nodiscard]] ThemeMode theme_mode() const noexcept { return mode_; }

    /// Installs the host file dialog launcher; empty means dialogs are
    /// unavailable and requesting one reports an inline error.
    void set_file_dialog_launcher(FileDialogLauncher launcher);
    /// Installs the host window-control handler (minimize, close); empty leaves
    /// the top bar's window controls inert.
    void set_window_control_handler(WindowControlHandler handler);
    /// Installs the host clipboard reader used by paste; empty (or a reader
    /// reporting failure) makes paste report an inline error.
    void set_clipboard_reader(ClipboardReader reader);
    /// Installs the host text measurer used for caret / selection geometry and
    /// pointer caret placement; unset disables both.
    void set_text_measurer(TextMeasurer measurer);
    /// Reports a host dialog outcome. Unknown or stale request ids are ignored.
    void complete_file_dialog(
        std::uint64_t request_id,
        const FileDialogResult &result
    );
    [[nodiscard]] bool file_dialog_pending() const noexcept {
        return pending_dialog_id_ != 0;
    }

    /// Lays out the current screen's centered card for a `window_width` x
    /// `window_height` client area.
    void arrange(float window_width, float window_height);
    /// Runs per-frame widget logic and refreshes visible TOTP codes; `scratch`
    /// is the host's `FrameArena`.
    void update(double delta_time, FrameArena *scratch);
    /// Emits the background, the card, its widgets, and the focus ring.
    void draw(DrawList *draw_list);

    /// Routes one input event through the router and processes the resulting
    /// actions (service calls, screen transitions, text editing).
    void handle_event(const InputEvent &event);

    /// Performs the primary action of the current screen (create or unlock).
    /// Also invoked by the router when the primary button is activated; public
    /// so tests can drive the flow without synthesizing pointer events.
    void submit_primary();
    /// Locks the vault and returns to the unlock screen.
    void lock_vault();

    /// Checks the inactivity auto-lock; if the vault timed out it locks and the
    /// screen rebuilds to the unlock screen. The host calls this on every event
    /// -loop wake before `arrange`. Returns true when a lock just happened.
    bool check_auto_lock();

    /// True when something is scheduled to refresh on the loop's wake cadence:
    /// the vault is unlocked, so the TOTP countdown needs redrawing and the
    /// auto-lock check is live. While the vault is locked or empty (creation /
    /// unlock screen) nothing is scheduled and an idle wake renders nothing.
    [[nodiscard]] bool has_scheduled_work() const noexcept {
        return vault_.unlocked();
    }

    // --- Account flow commands -------------------------------------------

    void open_add_account();
    void open_edit_account(std::string_view id);
    void open_delete_account(std::string_view id);
    void submit_account_form();
    void cancel_form();
    void confirm_delete();
    void cycle_algorithm();
    void toggle_secret_reveal();
    void copy_account_code(std::string_view id);
    void change_page(int delta);

    // --- Backup flow commands --------------------------------------------

    void open_backup();
    void request_backup_export();
    void request_backup_import();
    void submit_backup_export();
    void submit_backup_import();
    void confirm_backup_import();

    // --- Auto-lock settings commands -------------------------------------

    void open_auto_lock_settings();
    void apply_auto_lock_preset(std::uint32_t seconds);
    void submit_auto_lock();

    [[nodiscard]] AccountView account_view() const noexcept { return view_; }

    [[nodiscard]] application::VaultService &vault() noexcept { return vault_; }
    [[nodiscard]] application::AccountService &accounts() noexcept {
        return accounts_;
    }
    [[nodiscard]] TextField *password_field() const noexcept {
        return password_field_;
    }
    [[nodiscard]] TextField *confirm_field() const noexcept {
        return confirm_field_;
    }
    [[nodiscard]] Button *lock_button() const noexcept { return lock_button_; }
    [[nodiscard]] Button *primary_button() const noexcept {
        return primary_button_;
    }
    [[nodiscard]] const std::string &error_message() const noexcept {
        return error_message_;
    }
    [[nodiscard]] const std::string &feedback_message() const noexcept {
        return feedback_message_;
    }
    [[nodiscard]] Container *root() const noexcept { return root_; }
    [[nodiscard]] InputRouter *router() const noexcept { return router_.get(); }

    /// Height of the window chrome top bar strip in window coordinates. The
    /// model lays out in these coordinates and the host uses this value to
    /// place the borderless window's draggable / resizable regions.
    [[nodiscard]] static constexpr float top_bar_height() noexcept {
        return TopBar::kHeight;
    }
    /// True when `point` (window / client coordinates) lands on a top bar
    /// control, so the host's window drag hit-testing keeps it clickable
    /// instead of draggable.
    [[nodiscard]] bool is_top_bar_control(Vec2 point) const noexcept;

    // List screen accessors.
    [[nodiscard]] TextField *search_field() const noexcept {
        return search_field_;
    }
    [[nodiscard]] Button *add_account_button() const noexcept {
        return add_account_button_;
    }
    [[nodiscard]] Button *prev_page_button() const noexcept {
        return prev_page_button_;
    }
    [[nodiscard]] Button *next_page_button() const noexcept {
        return next_page_button_;
    }
    [[nodiscard]] AccountRow *row(std::size_t slot) const noexcept {
        return slot < kRowsPerPage ? rows_[slot] : nullptr;
    }
    [[nodiscard]] std::size_t visible_row_count() const noexcept {
        return visible_rows_;
    }
    [[nodiscard]] std::size_t page_index() const noexcept {
        return page_index_;
    }
    [[nodiscard]] std::size_t page_count() const noexcept;
    [[nodiscard]] std::size_t result_count() const noexcept {
        return results_.size();
    }
    [[nodiscard]] const std::string &search_query() const noexcept {
        return search_query_;
    }

    // Account form accessors.
    [[nodiscard]] TextField *issuer_field() const noexcept {
        return issuer_field_;
    }
    [[nodiscard]] TextField *label_field() const noexcept {
        return label_field_;
    }
    [[nodiscard]] TextField *secret_field() const noexcept {
        return secret_field_;
    }
    [[nodiscard]] TextField *digits_field() const noexcept {
        return digits_field_;
    }
    [[nodiscard]] TextField *period_field() const noexcept {
        return period_field_;
    }
    [[nodiscard]] Button *reveal_secret_button() const noexcept {
        return reveal_secret_button_;
    }
    [[nodiscard]] Button *algorithm_button() const noexcept {
        return algorithm_button_;
    }
    [[nodiscard]] Button *save_button() const noexcept { return save_button_; }
    [[nodiscard]] Button *form_cancel_button() const noexcept {
        return form_cancel_button_;
    }
    [[nodiscard]] domain::TotpAlgorithm form_algorithm() const noexcept {
        return form_algorithm_;
    }
    [[nodiscard]] bool secret_revealed() const noexcept {
        return secret_revealed_;
    }

    // Delete confirmation accessors.
    [[nodiscard]] Button *delete_confirm_button() const noexcept {
        return delete_confirm_button_;
    }
    [[nodiscard]] Button *delete_cancel_button() const noexcept {
        return delete_cancel_button_;
    }

    // Header and backup flow accessors.
    [[nodiscard]] Button *backup_button() const noexcept {
        return backup_button_;
    }
    [[nodiscard]] Button *theme_button() const noexcept {
        return theme_button_;
    }
    // Window chrome controls live in the top bar.
    [[nodiscard]] Button *minimize_button() const noexcept {
        return top_bar_ != nullptr ? top_bar_->minimize_button() : nullptr;
    }
    [[nodiscard]] Button *close_button() const noexcept {
        return top_bar_ != nullptr ? top_bar_->close_button() : nullptr;
    }
    [[nodiscard]] Button *auto_lock_button() const noexcept {
        return auto_lock_button_;
    }
    [[nodiscard]] Button *backup_export_button() const noexcept {
        return backup_export_button_;
    }
    [[nodiscard]] Button *backup_import_button() const noexcept {
        return backup_import_button_;
    }
    [[nodiscard]] Button *backup_back_button() const noexcept {
        return backup_back_button_;
    }
    [[nodiscard]] TextField *backup_password_field() const noexcept {
        return backup_password_field_;
    }
    [[nodiscard]] TextField *backup_confirm_field() const noexcept {
        return backup_confirm_field_;
    }
    [[nodiscard]] Button *backup_export_submit_button() const noexcept {
        return backup_export_submit_button_;
    }
    [[nodiscard]] Button *backup_export_cancel_button() const noexcept {
        return backup_export_cancel_button_;
    }
    [[nodiscard]] Button *backup_import_submit_button() const noexcept {
        return backup_import_submit_button_;
    }
    [[nodiscard]] Button *backup_import_cancel_button() const noexcept {
        return backup_import_cancel_button_;
    }
    [[nodiscard]] Button *import_confirm_button() const noexcept {
        return import_confirm_button_;
    }
    [[nodiscard]] Button *import_cancel_button() const noexcept {
        return import_cancel_button_;
    }
    [[nodiscard]] const std::string &backup_path() const noexcept {
        return backup_path_;
    }

    // Auto-lock settings accessors.
    [[nodiscard]] Button *auto_lock_back_button() const noexcept {
        return auto_lock_back_button_;
    }

private:
    struct AccountRuntime {
        std::string id;
        application::TotpRuntime runtime;

        AccountRuntime(
            std::string account_id,
            const application::TotpRuntime::WallClock &wall_clock,
            const application::TotpRuntime::MonotonicClock &monotonic_clock
        )
            : id(std::move(account_id))
            , runtime(wall_clock, monotonic_clock) {}

        AccountRuntime(const AccountRuntime &)                = delete;
        AccountRuntime &operator=(const AccountRuntime &)     = delete;
        AccountRuntime(AccountRuntime &&) noexcept            = default;
        AccountRuntime &operator=(AccountRuntime &&) noexcept = default;
    };

    enum class ButtonKind : std::uint8_t {
        Primary,
        Secondary,
        Danger,
    };

    void rebuild_screen();
    void reset_screen_state() noexcept;
    /// Builds the persistent window chrome (top bar + shell) that wraps the
    /// current screen; called at the end of `rebuild_screen`.
    void build_window_chrome();
    void build_create_screen();
    void build_unlock_screen();
    void build_account_list_screen();
    void build_account_form_screen(bool editing);
    void build_delete_screen();
    void build_backup_screen();
    void build_backup_export_screen();
    void build_backup_import_screen();
    void build_import_confirm_screen();
    void build_auto_lock_screen();
    void start_backup_dialog(FileDialogKind kind);
    void refresh_backup_controls();
    void refresh_auto_lock_controls();
    void reset_backup_state() noexcept;
    void clear_pending_dialog() noexcept;
    void draw_focus_ring(DrawList *draw_list);
    void draw_text_overlay(DrawList *draw_list);
    /// X position of the caret for the stored-text byte offset `offset` in
    /// `field`, or -1 when the text measurer is unset.
    [[nodiscard]] float
    caret_x(const TextField &field, std::size_t offset) const;
    /// Maps a pointer position onto the nearest code point boundary of
    /// `field`; returns the current caret when measurement is unavailable.
    [[nodiscard]] std::size_t
    pointer_offset_for(const TextField &field, Vec2 position) const;
    void process_actions();
    void process_action(const UiAction &action);
    void activate_widget(WidgetId id);
    void handle_row_action(WidgetId id);
    [[nodiscard]] bool is_button_id(WidgetId id) const noexcept;
    TextField *focused_text_field(WidgetId id) const;
    /// Handles editing keys (caret moves, deletion, clipboard shortcuts) for
    /// the text field focused by `action`; returns false when the action was
    /// not a field edit so the caller can apply the default key behavior.
    bool handle_field_key(const UiAction &action);
    /// Applies text, copy / cut, and paste to `field`, then refreshes the
    /// screen state that depends on the value (search query, error clearing).
    void after_field_edit(TextField *field);
    void copy_field_selection(TextField *field, bool cut);
    void paste_into_field(TextField *field);
    /// Removes the in-progress IME composition from `field`, if any.
    void erase_composition(TextField *field);
    void sync_focus_state();
    void clear_session_state();

    void refresh_account_rows();
    void refresh_list_codes();
    void refresh_list_chrome();
    void clear_feedback();
    void set_feedback(std::string message, bool is_error);

    [[nodiscard]] const domain::TotpAccount *
    find_account(std::string_view id) const noexcept;
    application::TotpRuntime &runtime_for(const std::string &id);
    void remove_runtime(std::string_view id);
    void prune_runtimes();

    void set_error(std::string message);
    void clear_error();
    void refresh_error_label();

    Button *configure_button(
        Button *button,
        WidgetId id,
        const char *label,
        float preferred_width,
        float height,
        ButtonKind kind
    );
    TextField *configure_text_field(
        TextField *field,
        WidgetId id,
        const char *placeholder,
        bool masked,
        float height
    );
    Label *configure_label(
        Label *label,
        const char *text,
        vars::TextStyleId style,
        Color color,
        float height,
        TextAlign align
    );
    Button *add_button(
        Container *parent,
        WidgetId id,
        const char *label,
        float height,
        ButtonKind kind = ButtonKind::Primary
    );
    TextField *add_text_field(
        Container *parent,
        WidgetId id,
        const char *placeholder,
        bool masked,
        float height
    );
    Label *add_label(
        Container *parent,
        const char *text,
        vars::TextStyleId style,
        Color color,
        float height,
        TextAlign align
    );
    Button *add_horizontal_button(
        HorizontalContainer *parent,
        WidgetId id,
        const char *label,
        float width,
        float height,
        ButtonKind kind = ButtonKind::Secondary
    );
    Button *add_stretch_button(
        HorizontalContainer *parent,
        WidgetId id,
        const char *label,
        float height,
        ButtonKind kind = ButtonKind::Primary
    );
    TextField *add_horizontal_field(
        HorizontalContainer *parent,
        WidgetId id,
        const char *placeholder,
        bool masked,
        float height,
        bool stretch
    );
    Label *add_horizontal_label(
        HorizontalContainer *parent,
        const char *text,
        vars::TextStyleId style,
        Color color,
        float height,
        TextAlign align,
        bool stretch
    );

    Skin button_normal_skin(ButtonKind kind) const;
    Skin button_pressed_skin(ButtonKind kind) const;
    Skin button_disabled_skin() const;
    Skin field_skin() const;
    Skin field_disabled_skin() const;

    [[nodiscard]] float card_max_width() const noexcept;
    [[nodiscard]] float window_margin() const noexcept;

    application::VaultService &vault_;
    application::AccountService accounts_;
    application::BackupService backup_;
    Theme theme_;
    ThemeMode mode_;
    application::TotpRuntime::WallClock wall_clock_;
    application::TotpRuntime::MonotonicClock monotonic_clock_;
    ClipboardWriter clipboard_;
    ClipboardReader clipboard_reader_;
    TextMeasurer text_measurer_;

    ScreenArena screen_{kScreenCapacity};
    ResourceArena resources_{kResourceCapacity};
    std::unique_ptr<InputRouter> router_;

    /// Window chrome: the top bar strip and the shell that wraps it around the
    /// current screen card. The input router is rooted at `shell_`.
    TopBar *top_bar_           = nullptr;
    WindowShell *shell_        = nullptr;
    Container *root_           = nullptr;
    Label *title_label_        = nullptr;
    TextField *password_field_ = nullptr;
    TextField *confirm_field_  = nullptr;
    Button *primary_button_    = nullptr;
    Button *lock_button_       = nullptr;
    Label *error_label_        = nullptr;

    std::string error_message_;
    std::string feedback_message_;
    // In-progress IME composition text owned by `composing_field_`; a later
    // update or commit replaces or removes it until it commits or cancels.
    std::string composing_;
    // End position of the draft as recorded when it was inserted. An update
    // or commit erases the draft at this position even if the caret moved;
    // it is only erased while its bytes are still intact there.
    std::size_t composing_end_ = 0;
    bool feedback_is_error_    = false;
    float window_width_        = 0.0F;
    float window_height_       = 0.0F;
    // The field that owns `composing_` (kNoWidget when none is active).
    WidgetId composing_field_  = kNoWidget;
    FocusRing focus_ring_{};

    AccountView view_ = AccountView::List;

    // List screen state.
    TextField *search_field_        = nullptr;
    Button *add_account_button_     = nullptr;
    Button *prev_page_button_       = nullptr;
    Button *next_page_button_       = nullptr;
    Label *feedback_label_          = nullptr;
    Label *empty_label_             = nullptr;
    Label *page_label_              = nullptr;
    Container *list_container_      = nullptr;
    AccountRow *rows_[kRowsPerPage] = {};
    std::size_t visible_rows_       = 0;
    std::vector<application::AccountSummary> results_;
    std::string search_query_;
    std::size_t page_index_ = 0;

    // Add / edit form state.
    std::string editing_account_id_;
    domain::TotpAlgorithm form_algorithm_ = domain::TotpAlgorithm::Sha1;
    bool secret_revealed_                 = false;
    TextField *issuer_field_              = nullptr;
    TextField *label_field_               = nullptr;
    TextField *secret_field_              = nullptr;
    TextField *digits_field_              = nullptr;
    TextField *period_field_              = nullptr;
    Button *reveal_secret_button_         = nullptr;
    Button *algorithm_button_             = nullptr;
    Button *save_button_                  = nullptr;
    Button *form_cancel_button_           = nullptr;

    // Delete confirmation state.
    std::string pending_delete_id_;
    Button *delete_confirm_button_ = nullptr;
    Button *delete_cancel_button_  = nullptr;

    // List header actions.
    Button *backup_button_    = nullptr;
    Button *theme_button_     = nullptr;
    Button *auto_lock_button_ = nullptr;

    // Backup flow state.
    std::string backup_path_;
    domain::SecureBytes backup_password_;
    FileDialogLauncher file_dialog_launcher_;
    WindowControlHandler window_control_handler_;
    std::uint64_t next_file_dialog_id_ = 1;
    std::uint64_t pending_dialog_id_   = 0;
    FileDialogKind pending_dialog_kind_{FileDialogKind::SaveBackup};
    Button *backup_export_button_        = nullptr;
    Button *backup_import_button_        = nullptr;
    Button *backup_back_button_          = nullptr;
    TextField *backup_password_field_    = nullptr;
    TextField *backup_confirm_field_     = nullptr;
    Button *backup_export_submit_button_ = nullptr;
    Button *backup_export_cancel_button_ = nullptr;
    Button *backup_import_submit_button_ = nullptr;
    Button *backup_import_cancel_button_ = nullptr;
    Button *import_confirm_button_       = nullptr;
    Button *import_cancel_button_        = nullptr;
    Label *backup_status_label_          = nullptr;

    // Auto-lock settings state.
    Button *auto_lock_back_button_       = nullptr;
    Label *auto_lock_current_label_      = nullptr;
    Button *auto_lock_preset_buttons_[5] = {};

    // Per-account TOTP runtimes keep countdown state stable across accounts.
    std::vector<AccountRuntime> runtimes_;
};

} // namespace aus::desktop::ui
