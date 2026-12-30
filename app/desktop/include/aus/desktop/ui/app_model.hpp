#pragma once

#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/ui/arenas.hpp>
#include <aus/desktop/ui/draw_list.hpp>
#include <aus/desktop/ui/input.hpp>
#include <aus/desktop/ui/skins.hpp>
#include <aus/desktop/ui/theme.hpp>
#include <aus/desktop/ui/widget.hpp>
#include <aus/desktop/ui/widgets.hpp>

#include <memory>
#include <string>

namespace aus::desktop::ui {

/// Headless application model for the desktop UI: it owns the vault service
/// interaction, the theme, the widget arenas, and the current screen, and it
/// turns `InputEvent`s into service calls and screen transitions.
///
/// The model never touches SDL. The host (see `application.cpp`) owns the
/// window, the `FrameArena`, the `DrawList`, and the `Renderer`; each frame it
/// calls `arrange`, `update`, and `draw`, then renders the emitted draw list.
/// Keeping the model SDL-free makes the vault flow, validation, and text
/// routing unit-testable without a window system.
class AppModel {
public:
    /// Stable widget ids used to map router actions back to screen controls.
    static constexpr WidgetId kPasswordId = 1;
    static constexpr WidgetId kConfirmId  = 2;
    static constexpr WidgetId kPrimaryId  = 3;
    static constexpr WidgetId kLockId     = 4;

    static constexpr std::size_t kScreenCapacity   = std::size_t{32} * 1024;
    static constexpr std::size_t kResourceCapacity = std::size_t{4} * 1024;
    static constexpr std::size_t kDrawCommandCount = 256;

    explicit AppModel(
        application::VaultService &vault,
        ThemeMode mode = ThemeMode::Light
    );

    AppModel(const AppModel &)            = delete;
    AppModel &operator=(const AppModel &) = delete;

    void set_theme_mode(ThemeMode mode);
    [[nodiscard]] const Theme &theme() const noexcept { return theme_; }
    [[nodiscard]] ThemeMode theme_mode() const noexcept { return mode_; }

    /// Lays out the current screen's centered card for a `window_width` x
    /// `window_height` client area.
    void arrange(float window_width, float window_height);
    /// Runs per-frame widget logic; `scratch` is the host's `FrameArena`.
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
    /// screen rebuilds to the unlock screen. The host calls this once per frame
    /// before `arrange`. Returns true when a lock just happened.
    bool check_auto_lock();

    [[nodiscard]] application::VaultService &vault() noexcept { return vault_; }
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
    [[nodiscard]] Container *root() const noexcept { return root_; }
    [[nodiscard]] InputRouter *router() const noexcept { return router_.get(); }

private:
    void rebuild_screen();
    void build_create_screen();
    void build_unlock_screen();
    void build_unlocked_screen();
    void draw_focus_ring(DrawList *draw_list);
    void process_actions();
    void process_action(const UiAction &action);
    TextField *focused_text_field(WidgetId id) const;

    void set_error(std::string message);
    void clear_error();
    void refresh_error_label();

    Button *
    add_button(Container *parent, WidgetId id, const char *label, float height);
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

    Skin button_normal_skin() const;
    Skin button_pressed_skin() const;
    Skin button_disabled_skin() const;
    Skin field_skin() const;
    Skin field_disabled_skin() const;

    application::VaultService &vault_;
    Theme theme_;
    ThemeMode mode_;

    ScreenArena screen_{kScreenCapacity};
    ResourceArena resources_{kResourceCapacity};
    std::unique_ptr<InputRouter> router_;

    Container *root_           = nullptr;
    Label *title_label_        = nullptr;
    TextField *password_field_ = nullptr;
    TextField *confirm_field_  = nullptr;
    Button *primary_button_    = nullptr;
    Button *lock_button_       = nullptr;
    Label *error_label_        = nullptr;

    std::string error_message_;
    float window_width_  = 0.0F;
    float window_height_ = 0.0F;
    FocusRing focus_ring_{};
};

} // namespace aus::desktop::ui