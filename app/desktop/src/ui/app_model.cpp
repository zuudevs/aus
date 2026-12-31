#include <aus/desktop/ui/app_model.hpp>

#include <aus/desktop/application/vault_error.hpp>

#include <vars/typography.hpp>

#include <algorithm>
#include <utility>

namespace aus::desktop::ui {

namespace {

constexpr float kCardWidth        = 400.0F;
constexpr float kWindowMargin     = 24.0F;
constexpr float kCardPadding      = 24.0F;
constexpr float kCardGap          = 12.0F;
constexpr float kCardCornerRadius = 12.0F;
constexpr float kFieldHeight      = 44.0F;
constexpr float kButtonHeight     = 44.0F;
constexpr float kTitleHeight      = 36.0F;
constexpr float kErrorHeight      = 20.0F;
constexpr float kSubtitleHeight   = 20.0F;
constexpr float kControlRadius    = 8.0F;

} // namespace

AppModel::AppModel(application::VaultService &vault, ThemeMode mode)
    : vault_(vault)
    , theme_(theme_for(mode))
    , mode_(mode) {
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
    const float card_width = std::min(
        kCardWidth,
        std::max(0.0F, window_width - 2.0F * kWindowMargin)
    );
    const Vec2 measured = root_->measure(LayoutConstraints{card_width, -1.0F});
    const float card_x =
        std::max(kWindowMargin, (window_width - card_width) / 2.0F);
    const float card_y =
        std::max(kWindowMargin, (window_height - measured.y) / 2.0F);
    root_->arrange(Rect{card_x, card_y, card_width, measured.y});
}

void AppModel::update(double delta_time, FrameArena *scratch) {
    if (root_ != nullptr && scratch != nullptr) {
        root_->update(UpdateContext{scratch, delta_time});
    }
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
    Rect focused_bounds{};
    bool have_bounds = false;
    if (password_field_ != nullptr && password_field_->id() == focused) {
        focused_bounds = password_field_->bounds();
        have_bounds    = true;
    } else if (confirm_field_ != nullptr && confirm_field_->id() == focused) {
        focused_bounds = confirm_field_->bounds();
        have_bounds    = true;
    } else if (primary_button_ != nullptr && primary_button_->id() == focused) {
        focused_bounds = primary_button_->bounds();
        have_bounds    = true;
    } else if (lock_button_ != nullptr && lock_button_->id() == focused) {
        focused_bounds = lock_button_->bounds();
        have_bounds    = true;
    }
    if (!have_bounds) {
        return;
    }
    const Rect ring       = focus_ring_.overlay_rect(focused_bounds);
    const float thickness = focus_ring_.width;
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
    if (router_ != nullptr) {
        router_->handle(event);
    }
    process_actions();
}

void AppModel::process_actions() {
    UiAction action{};
    while (router_ != nullptr && router_->commands().pop(action)) {
        process_action(action);
    }
}

void AppModel::process_action(const UiAction &action) {
    switch (action.kind) {
    case UiActionKind::Activated:
        if (action.widget == kPrimaryId) {
            submit_primary();
        } else if (action.widget == kLockId) {
            lock_vault();
        }
        break;
    case UiActionKind::TextInput:
        if (TextField *field = focused_text_field(action.widget)) {
            field->insert_text(action.text);
            clear_error();
        }
        break;
    case UiActionKind::KeyPressed:
        if (action.key == KeyCode::Backspace) {
            if (TextField *field = focused_text_field(action.widget)) {
                field->backspace();
            }
        } else if (action.key == KeyCode::Enter) {
            submit_primary();
        }
        break;
    case UiActionKind::FocusChanged:
    case UiActionKind::Pressed:
    case UiActionKind::Dragged:
    case UiActionKind::KeyReleased:  break;
    }
}

TextField *AppModel::focused_text_field(WidgetId id) const {
    if (id == kPasswordId) {
        return password_field_;
    }
    if (id == kConfirmId) {
        return confirm_field_;
    }
    return nullptr;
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
        rebuild_screen();
    }
}

void AppModel::lock_vault() {
    vault_.lock();
    rebuild_screen();
}

bool AppModel::check_auto_lock() {
    if (vault_.auto_lock_if_idle()) {
        rebuild_screen();
        return true;
    }
    return false;
}

// --- Screen construction --------------------------------------------------

void AppModel::rebuild_screen() {
    screen_.reset();
    root_           = nullptr;
    title_label_    = nullptr;
    password_field_ = nullptr;
    confirm_field_  = nullptr;
    primary_button_ = nullptr;
    lock_button_    = nullptr;
    error_label_    = nullptr;
    error_message_.clear();

    switch (vault_.state()) {
    case application::VaultState::Empty:    build_create_screen(); break;
    case application::VaultState::Locked:   build_unlock_screen(); break;
    case application::VaultState::Unlocked: build_unlocked_screen(); break;
    }

    router_ = std::make_unique<InputRouter>(
        root_ != nullptr ? static_cast<Widget *>(root_) : nullptr
    );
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
        kTitleHeight,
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
        kTitleHeight,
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

void AppModel::build_unlocked_screen() {
    root_ = screen_.make<Container>();
    if (root_ == nullptr) {
        return;
    }
    root_->set_padding(kCardPadding);
    root_->set_gap(kCardGap);
    title_label_ = add_label(
        root_,
        "Vault unlocked",
        vars::TextStyleId::kHeadlineMd,
        theme_.on_surface,
        kTitleHeight,
        TextAlign::Center
    );
    add_label(
        root_,
        "Your vault is ready.",
        vars::TextStyleId::kBodyMd,
        theme_.on_surface_variant,
        kSubtitleHeight,
        TextAlign::Center
    );
    lock_button_ = add_button(root_, kLockId, "Lock", kButtonHeight);
}

// --- Widget factories -----------------------------------------------------

Button *AppModel::add_button(
    Container *parent,
    WidgetId id,
    const char *label,
    float height
) {
    Button *button = screen_.make<Button>();
    if (button == nullptr) {
        return nullptr;
    }
    button->set_id(id);
    button->set_flag(InteractionFlag::Hoverable);
    button->set_flag(InteractionFlag::Pressable);
    button->set_flag(InteractionFlag::Focusable);
    button->set_label(label);
    button->set_text_style(vars::TextStyleId::kLabelLg);
    button->set_preferred_size({0.0F, height});
    button->skins().set(VisualState::Normal, button_normal_skin());
    button->skins().set(VisualState::Hovered, button_normal_skin());
    button->skins().set(VisualState::Pressed, button_pressed_skin());
    button->skins().set(VisualState::Dragging, button_pressed_skin());
    button->skins().set(VisualState::Disabled, button_disabled_skin());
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
    label->set_text(text);
    label->set_text_style(style);
    label->set_text_color(color);
    label->set_text_align(align);
    label->set_preferred_size({0.0F, height});
    parent->add_child(label);
    return label;
}

// --- Skins ----------------------------------------------------------------

Skin AppModel::button_normal_skin() const {
    Skin skin;
    skin.background    = theme_.primary;
    skin.foreground    = theme_.on_primary;
    skin.corner_radius = kControlRadius;
    return skin;
}

Skin AppModel::button_pressed_skin() const {
    Skin skin;
    skin.background    = theme_.primary_container;
    skin.foreground    = theme_.on_primary_container;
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

// --- Errors ---------------------------------------------------------------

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