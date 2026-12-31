// Headless tests for the 7a desktop UI layer: theme token mapping and contrast,
// the TextField widget, and the AppModel vault flow (create / unlock / lock,
// validation, text routing, auto-lock, and draw emission). None of these need a
// window system; the SDL renderer is exercised by manual smoke testing.

#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/ui/app_model.hpp>
#include <aus/desktop/ui/color.hpp>
#include <aus/desktop/ui/theme.hpp>
#include <aus/desktop/ui/widgets.hpp>

#include <vars/palette.hpp>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

// Several draw contexts are built with partial designated initializers, relying
// on member defaults for the rest.
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#endif

namespace app    = aus::desktop::application;
namespace domain = aus::desktop::domain;
namespace ui     = aus::desktop::ui;
namespace fs     = std::filesystem;

namespace {

int g_failures = 0;

void expect(bool condition, std::string_view message) {
    if (!condition) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s\n",
            static_cast<int>(message.size()),
            message.data()
        );
    }
}

template <typename Expected, typename Actual>
void expect_eq(
    const Expected &expected,
    const Actual &actual,
    std::string_view message
) {
    if (!(expected == actual)) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s\n",
            static_cast<int>(message.size()),
            message.data()
        );
    }
}

class TempDir {
public:
    TempDir() {
        root_ = fs::temp_directory_path() /
                ("aus-ui-app-tests-" +
                 std::to_string(
                     std::chrono::steady_clock::now().time_since_epoch().count()
                 ));
        std::error_code error;
        fs::create_directories(root_, error);
    }
    TempDir(const TempDir &)            = delete;
    TempDir &operator=(const TempDir &) = delete;
    ~TempDir() noexcept {
        try {
            std::error_code ignored;
            fs::remove_all(root_, ignored);
        } catch (...) {
            ++g_failures;
        }
    }
    [[nodiscard]] fs::path path(std::string_view name) const {
        return root_ / std::string(name);
    }

private:
    fs::path root_;
};

// A steady clock the test can move forward deterministically.
struct TestClock {
    std::chrono::steady_clock::time_point time{};
    std::chrono::steady_clock::time_point operator()() const { return time; }
};

constexpr ui::Color kWhite{255, 255, 255, 255};
constexpr ui::Color kBlack{0, 0, 0, 255};

// --- Theme ----------------------------------------------------------------

void test_theme_colors() {
    const ui::Theme light = ui::theme_for(ui::ThemeMode::Light);
    expect_eq(
        (ui::Color{247, 250, 248, 255}),
        light.background,
        "light background is #F7FAF8"
    );
    expect_eq(
        (ui::Color{0, 92, 85, 255}),
        light.primary,
        "light primary is #005C55"
    );
    expect_eq(
        (ui::Color{255, 255, 255, 255}),
        light.on_primary,
        "light on-primary is white"
    );

    const ui::Theme dark = ui::theme_for(ui::ThemeMode::Dark);
    expect_eq(
        (ui::Color{16, 20, 20, 255}),
        dark.background,
        "dark background is #101414"
    );
    expect_eq(
        (ui::Color{128, 213, 203, 255}),
        dark.primary,
        "dark primary is #80D5CB"
    );

    // Light and dark differ.
    expect(!(light.background == dark.background), "themes differ");
}

void test_palette_tokens_parse() {
    constexpr std::size_t count =
        static_cast<std::size_t>(vars::PaletteId::Size);
    for (std::size_t index = 0; index < count; ++index) {
        const auto parsed = ui::parse_hex_color(vars::kPalette[index]);
        expect(parsed.has_value(), "generated palette token parses");
        if (parsed.has_value()) {
            expect_eq(
                255,
                static_cast<int>(parsed->alpha),
                "generated palette token is opaque"
            );
        }
    }
}

void test_theme_contrast() {
    expect_eq(0.0F, ui::relative_luminance(kBlack), "black luminance ~ 0");
    expect(ui::relative_luminance(kWhite) > 0.99F, "white luminance ~ 1");
    expect(ui::contrast_ratio(kWhite, kBlack) > 20.9F, "white/black ~ 21");
    expect_eq(1.0F, ui::contrast_ratio(kWhite, kWhite), "same color = 1");

    // Core text-on-background pairs must meet WCAG AA (4.5:1) in both modes.
    for (ui::ThemeMode mode : {ui::ThemeMode::Light, ui::ThemeMode::Dark}) {
        const ui::Theme theme = ui::theme_for(mode);
        expect(
            ui::contrast_ratio(theme.on_background, theme.background) >= 4.5F,
            "on-background meets AA"
        );
        expect(
            ui::contrast_ratio(theme.on_primary, theme.primary) >= 4.5F,
            "on-primary meets AA"
        );
        expect(
            ui::contrast_ratio(theme.on_surface, theme.surface_container) >=
                4.5F,
            "on-surface meets AA on card"
        );
        expect(
            ui::contrast_ratio(theme.error, theme.surface_container) >= 4.5F,
            "error text meets AA on card"
        );
    }
}

// --- TextField ------------------------------------------------------------

void test_text_field_editing() {
    ui::TextField field;
    field.set_masked(true);

    field.insert_text("abc");
    expect_eq(std::string_view("abc"), field.text(), "insert appends");
    expect_eq(3u, field.length(), "length tracks text");
    expect_eq(3u, field.caret(), "caret follows insert");

    field.backspace();
    expect_eq(std::string_view("ab"), field.text(), "backspace removes");
    expect_eq(2u, field.caret(), "caret moves back");

    field.insert_text("XY");
    expect_eq(std::string_view("abXY"), field.text(), "insert at caret");

    // Backspace at the start is a no-op.
    field.clear();
    expect_eq(0u, field.caret(), "clear resets caret");
    field.backspace();
    expect_eq(0u, field.length(), "backspace on empty is safe");

    // Capacity is capped.
    const std::string long_text(300, 'x');
    field.insert_text(long_text);
    expect_eq(ui::TextField::kMaxChars, field.length(), "text capped at max");

    // Masking does not change the stored value (display-only).
    field.clear();
    field.insert_text("secret");
    expect(field.masked(), "masked flag set");
    expect_eq(
        std::string_view("secret"),
        field.text(),
        "masked field still holds the value"
    );

    // Backspace removes a whole UTF-8 code point, not just its last byte.
    field.clear();
    field.insert_text("a\xC3\xA9"); // 'a' + U+00E9 (2 bytes)
    expect_eq(3u, field.length(), "two code points stored in three bytes");
    field.backspace();
    expect_eq(
        std::string_view("a"),
        field.text(),
        "backspace removes full two-byte code point"
    );
    expect_eq(1u, field.caret(), "caret lands on a code point boundary");

    field.clear();
    field.insert_text("\xE2\x98\x95x"); // U+2615 (3 bytes) + 'x'
    field.backspace();
    expect_eq(
        std::string_view("\xE2\x98\x95"),
        field.text(),
        "backspace removes one ASCII byte after a multibyte char"
    );
    field.backspace();
    expect_eq(
        std::string_view(),
        field.text(),
        "backspace removes full three-byte code point"
    );
    expect_eq(0u, field.caret(), "caret returns to start");

    // Capacity truncation never leaves a partial code point behind.
    field.clear();
    const std::string almost_full(ui::TextField::kMaxChars - 1, 'a');
    field.insert_text(almost_full);
    field.insert_text("\xC3\xA9"); // only one byte of room left
    expect_eq(
        ui::TextField::kMaxChars - 1,
        field.length(),
        "two-byte char dropped when it cannot fit whole"
    );
    expect_eq(
        almost_full,
        std::string(field.text()),
        "stored text stays valid UTF-8 at capacity"
    );
}

void test_text_field_draw() {
    ui::FrameArena arena(8192);

    // Plain text renders the value.
    {
        ui::DrawList list(&arena, 8);
        ui::TextField field;
        field.set_text_style(vars::TextStyleId::kBodyMd);
        field.insert_text("hi");
        field.arrange({0, 0, 200, 44});
        field.draw(ui::DrawContext{.draw_list = &list});
        expect_eq(1u, list.size(), "plain field emits one text command");
        if (list.size() == 1) {
            expect_eq(
                ui::DrawCommandKind::Text,
                list.commands()[0].kind,
                "text command kind"
            );
            expect_eq(
                std::string_view("hi"),
                list.commands()[0].text,
                "plain text drawn"
            );
        }
    }

    // Masked text renders bullets, not the value.
    {
        arena.reset();
        ui::DrawList list(&arena, 8);
        ui::TextField field;
        field.set_masked(true);
        field.insert_text("ab");
        field.arrange({0, 0, 200, 44});
        field.draw(ui::DrawContext{.draw_list = &list});
        expect_eq(1u, list.size(), "masked field emits one text command");
        if (list.size() == 1) {
            expect(
                list.commands()[0].text.find("ab") == std::string_view::npos,
                "masked text hides the value"
            );
            expect(
                list.commands()[0].text.size() == 6,
                "two bullets (3 UTF-8 bytes each)"
            );
        }
    }

    // Masked multibyte text shows one bullet per code point, not per byte.
    {
        arena.reset();
        ui::DrawList list(&arena, 8);
        ui::TextField field;
        field.set_masked(true);
        field.insert_text("a\xC3\xA9");
        field.arrange({0, 0, 200, 44});
        field.draw(ui::DrawContext{.draw_list = &list});
        expect_eq(1u, list.size(), "masked multibyte emits one text command");
        if (list.size() == 1) {
            expect(
                list.commands()[0].text.size() == 6,
                "two code points render as two bullets"
            );
        }
    }

    // Empty field renders the placeholder.
    {
        arena.reset();
        ui::DrawList list(&arena, 8);
        ui::TextField field;
        field.set_placeholder("Password");
        field.arrange({0, 0, 200, 44});
        field.draw(ui::DrawContext{.draw_list = &list});
        expect_eq(1u, list.size(), "empty field emits placeholder");
        if (list.size() == 1) {
            expect_eq(
                std::string_view("Password"),
                list.commands()[0].text,
                "placeholder drawn"
            );
        }
    }
}

// --- AppModel -------------------------------------------------------------

void test_appmodel_create_validation() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);

    expect(vault.state() == app::VaultState::Empty, "starts empty");
    expect(model.root() != nullptr, "create screen built");
    expect(model.password_field() != nullptr, "password field exists");
    expect(model.confirm_field() != nullptr, "confirm field exists");

    // Empty password is rejected.
    model.submit_primary();
    expect(vault.state() == app::VaultState::Empty, "empty password rejected");
    expect(!model.error_message().empty(), "empty password shows error");

    // Mismatched confirmation is rejected.
    model.password_field()->insert_text("abc");
    model.confirm_field()->insert_text("abd");
    model.submit_primary();
    expect(vault.state() == app::VaultState::Empty, "mismatch rejected");
    expect(
        model.error_message().find("match") != std::string::npos,
        "mismatch error message"
    );

    // Edit state is preserved across the rejected attempt.
    expect_eq(
        std::string_view("abc"),
        model.password_field()->text(),
        "password kept after mismatch"
    );
}

void test_appmodel_create_and_lock_unlock() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);

    model.password_field()->insert_text("correct horse");
    model.confirm_field()->insert_text("correct horse");
    model.submit_primary();
    expect(vault.state() == app::VaultState::Unlocked, "create unlocks");
    expect(model.lock_button() != nullptr, "unlocked screen has lock button");
    expect(model.password_field() == nullptr, "unlock screen gone");

    // Lock returns to the unlock screen.
    model.lock_vault();
    expect(vault.state() == app::VaultState::Locked, "lock locks");
    expect(model.password_field() != nullptr, "unlock screen rebuilt");
    expect(model.lock_button() == nullptr, "lock button gone");

    // Wrong password keeps the vault locked and shows an error.
    model.password_field()->insert_text("wrong");
    model.submit_primary();
    expect(
        vault.state() == app::VaultState::Locked,
        "wrong password stays locked"
    );
    expect(!model.error_message().empty(), "wrong password shows error");

    // Correct password unlocks.
    model.password_field()->clear();
    model.password_field()->insert_text("correct horse");
    model.submit_primary();
    expect(
        vault.state() == app::VaultState::Unlocked,
        "correct password unlocks"
    );
    expect(model.error_message().empty(), "error cleared on success");
}

void test_appmodel_text_routing() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);

    // Focus the first focusable widget (the password field) and type.
    model.router()->focus_next();
    expect_eq(
        ui::AppModel::kPasswordId,
        model.router()->focused(),
        "password focused first"
    );

    ui::InputEvent typed{};
    typed.kind = ui::InputEvent::Kind::TextInput;
    typed.text = "se";
    model.handle_event(typed);
    ui::InputEvent typed2{};
    typed2.kind = ui::InputEvent::Kind::TextInput;
    typed2.text = "cret";
    model.handle_event(typed2);
    expect_eq(
        std::string_view("secret"),
        model.password_field()->text(),
        "TextInput routed to focused field"
    );

    ui::InputEvent backspace{};
    backspace.kind = ui::InputEvent::Kind::KeyDown;
    backspace.key  = ui::KeyCode::Backspace;
    model.handle_event(backspace);
    expect_eq(
        std::string_view("secre"),
        model.password_field()->text(),
        "Backspace routed to focused field"
    );
}

void test_appmodel_auto_lock() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    TestClock clock;
    clock.time = std::chrono::steady_clock::now();
    app::VaultService vault(store, [&clock] { return clock.time; });
    ui::AppModel model(vault);

    model.password_field()->insert_text("pw");
    model.confirm_field()->insert_text("pw");
    model.submit_primary();
    expect(vault.state() == app::VaultState::Unlocked, "created for auto-lock");

    // Within the timeout, no lock.
    clock.time += std::chrono::seconds(10);
    expect(!model.check_auto_lock(), "no auto-lock within timeout");
    expect(vault.state() == app::VaultState::Unlocked, "still unlocked");

    // Past the 300 s default, the vault locks and the screen rebuilds.
    clock.time += std::chrono::seconds(300);
    expect(model.check_auto_lock(), "auto-lock triggers past timeout");
    expect(vault.state() == app::VaultState::Locked, "auto-lock locks vault");
    expect(model.password_field() != nullptr, "unlock screen after auto-lock");
}

void test_appmodel_draw_emits_screen() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);

    ui::FrameArena arena(std::size_t{64} * 1024);
    model.arrange(1024.0F, 720.0F);
    model.update(0.016, &arena);
    ui::DrawList list(&arena, ui::AppModel::kDrawCommandCount);
    model.draw(&list);

    // Background + card + title + two fields (bg+text) + button (bg+text) +
    // error placeholder should all emit commands.
    expect(list.size() > 6, "screen emits draw commands");

    // The card is centered horizontally within the window.
    expect(model.root() != nullptr, "root exists for draw");
    const ui::Rect card = model.root()->bounds();
    expect(
        card.x > 0.0F && card.x + card.width < 1024.0F,
        "card centered horizontally"
    );
}

} // namespace

int main() {
    try {
        test_theme_colors();
        test_palette_tokens_parse();
        test_theme_contrast();
        test_text_field_editing();
        test_text_field_draw();
        test_appmodel_create_validation();
        test_appmodel_create_and_lock_unlock();
        test_appmodel_text_routing();
        test_appmodel_auto_lock();
        test_appmodel_draw_emits_screen();
    } catch (...) {
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}