// Headless tests for the 7a desktop UI layer: theme token mapping and contrast,
// the TextField widget, and the AppModel vault flow (create / unlock / lock,
// validation, text routing, auto-lock, and draw emission). None of these need a
// window system; the SDL renderer is exercised by manual smoke testing.

#include <aus/desktop/application/backup_service.hpp>
#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/domain/vault_data.hpp>
#include <aus/desktop/ui/app_model.hpp>
#include <aus/desktop/ui/color.hpp>
#include <aus/desktop/ui/theme.hpp>
#include <aus/desktop/ui/widgets.hpp>

#include <vars/palette.hpp>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

// A wall clock the test can set independently from the monotonic clock.
struct TestWallClock {
    std::chrono::system_clock::time_point time{};
    std::chrono::system_clock::time_point operator()() const { return time; }
};

constexpr ui::Color kWhite{255, 255, 255, 255};
constexpr ui::Color kBlack{0, 0, 0, 255};

// --- AppModel flow helpers -------------------------------------------------

void create_vault(ui::AppModel &model, std::string_view password = "pw") {
    model.password_field()->insert_text(password);
    model.confirm_field()->insert_text(password);
    model.submit_primary();
}

void replace_text(ui::TextField *field, std::string_view text) {
    field->clear();
    field->insert_text(text);
}

void send_key(
    ui::AppModel &model,
    ui::KeyCode key,
    bool shift  = false,
    bool ctrl   = false,
    bool alt    = false,
    bool repeat = false
) {
    ui::InputEvent event{};
    event.kind   = ui::InputEvent::Kind::KeyDown;
    event.key    = key;
    event.shift  = shift;
    event.ctrl   = ctrl;
    event.alt    = alt;
    event.repeat = repeat;
    model.handle_event(event);
}

void send_text(ui::AppModel &model, std::string_view text) {
    ui::InputEvent event{};
    event.kind = ui::InputEvent::Kind::TextInput;
    event.text = text;
    model.handle_event(event);
}

void send_text_editing(ui::AppModel &model, std::string_view text) {
    ui::InputEvent event{};
    event.kind = ui::InputEvent::Kind::TextEditing;
    event.text = text;
    model.handle_event(event);
}

void send_pointer(
    ui::AppModel &model,
    ui::Vec2 position,
    ui::InputEvent::Kind kind
) {
    ui::InputEvent event{};
    event.kind     = kind;
    event.position = position;
    model.handle_event(event);
}

void erase_chars(ui::AppModel &model, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        send_key(model, ui::KeyCode::Backspace);
    }
}

// Issuer, label, and secret are distinct account fields in form order.
void add_account_via_ui(
    ui::AppModel &model,
    std::string_view issuer, // NOLINT(bugprone-easily-swappable-parameters)
    std::string_view label,
    std::string_view secret
) {
    model.open_add_account();
    model.issuer_field()->insert_text(issuer);
    model.label_field()->insert_text(label);
    model.secret_field()->insert_text(secret);
    model.submit_account_form();
}

void tick_model(ui::AppModel &model) {
    ui::FrameArena arena(std::size_t{64} * 1024);
    model.arrange(1024.0F, 720.0F);
    model.update(0.016, &arena);
}

std::string draw_model_texts(
    ui::AppModel &model,
    float width,
    float height,
    std::size_t *command_count = nullptr,
    bool *was_full             = nullptr
) {
    ui::FrameArena arena(std::size_t{96} * 1024);
    model.arrange(width, height);
    ui::DrawList list(&arena, ui::AppModel::kDrawCommandCount);
    model.update(0.016, &arena);
    model.draw(&list);
    std::string texts;
    for (const ui::DrawCommand &command : list.commands()) {
        if (command.kind == ui::DrawCommandKind::Text) {
            texts.append(command.text);
            texts.push_back('\n');
        }
    }
    if (command_count != nullptr) {
        *command_count = list.size();
    }
    if (was_full != nullptr) {
        *was_full = list.full();
    }
    return texts;
}

// Arranges, updates, and draws one frame, returning the number of solid-rect
// commands emitted; used to assert the caret / selection overlay appears.
std::size_t count_solid_rects(ui::AppModel &model) {
    ui::FrameArena arena(std::size_t{96} * 1024);
    model.arrange(1024.0F, 720.0F);
    ui::DrawList list(&arena, ui::AppModel::kDrawCommandCount);
    model.update(0.016, &arena);
    model.draw(&list);
    std::size_t count = 0;
    for (const ui::DrawCommand &command : list.commands()) {
        if (command.kind == ui::DrawCommandKind::SolidRect) {
            ++count;
        }
    }
    return count;
}

const domain::TotpAccount *
find_in_vault(ui::AppModel &model, std::string_view id) {
    const domain::VaultData *data = model.vault().data();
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

const domain::TotpAccount *find_in_vault_first(ui::AppModel &model) {
    const domain::VaultData *data = model.vault().data();
    if (data == nullptr || data->accounts.empty()) {
        return nullptr;
    }
    return &data->accounts.front();
}

std::string secret_bytes(const domain::TotpAccount &account) {
    const auto bytes = account.secret.bytes();
    return std::string(
        reinterpret_cast<const char *>(bytes.data()),
        bytes.size()
    );
}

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

    // Prototype parity roles resolve to their generated palette values.
    expect_eq(
        (ui::Color{197, 230, 225, 255}),
        light.secondary_container,
        "light secondary-container is #C5E6E1"
    );
    expect_eq(
        (ui::Color{189, 201, 198, 255}),
        light.outline_variant,
        "light outline-variant is #BDC9C6"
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
    expect_eq(
        (ui::Color{11, 15, 14, 255}),
        dark.surface_container_lowest,
        "dark surface-container-lowest is #0B0F0E"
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

    // Every text-on-background pair the UI actually paints must meet WCAG AA
    // (4.5:1) in both themes, and every non-text indicator (the focus ring)
    // must meet the 3:1 graphical-contrast minimum. The pairs below mirror the
    // roles used by app_model.cpp and widgets.cpp.
    for (ui::ThemeMode mode : {ui::ThemeMode::Light, ui::ThemeMode::Dark}) {
        const ui::Theme theme        = ui::theme_for(mode);
        const bool dark              = mode == ui::ThemeMode::Dark;
        const std::string_view label = dark ? "dark" : "light";

        auto expect_text_aa = [&](ui::Color foreground,
                                  ui::Color background,
                                  std::string_view role) {
            const float ratio = ui::contrast_ratio(foreground, background);
            expect(
                ratio >= 4.5F,
                std::string("text AA on ") + std::string(label) + ": " +
                    std::string(role)
            );
        };
        auto expect_indicator_aa = [&](ui::Color foreground,
                                       ui::Color background,
                                       std::string_view role) {
            const float ratio = ui::contrast_ratio(foreground, background);
            expect(
                ratio >= 3.0F,
                std::string("indicator AA on ") + std::string(label) + ": " +
                    std::string(role)
            );
        };

        // Page and card text.
        expect_text_aa(theme.on_background, theme.background, "page text");
        expect_text_aa(theme.on_surface, theme.surface_container, "card title");
        expect_text_aa(
            theme.on_surface_variant,
            theme.surface_container,
            "card hint / feedback"
        );
        expect_text_aa(theme.error, theme.surface_container, "inline error");
        // Row and field text.
        expect_text_aa(theme.on_surface, theme.surface, "row issuer / code");
        expect_text_aa(
            theme.on_surface_variant,
            theme.surface,
            "row label / placeholder"
        );
        expect_text_aa(
            theme.on_surface,
            theme.surface_container_high,
            "secondary button label"
        );
        expect_text_aa(
            theme.on_surface_variant,
            theme.surface_container_high,
            "disabled control label"
        );
        // Buttons.
        expect_text_aa(theme.on_primary, theme.primary, "primary button");
        expect_text_aa(
            theme.on_primary_container,
            theme.primary_container,
            "pressed / hovered button"
        );
        expect_text_aa(theme.on_error, theme.error, "danger button");
        // Prototype parity roles: badges, destructive hover, chips, search
        // field, cards and the modal scrim.
        expect_text_aa(
            theme.on_secondary_container,
            theme.secondary_container,
            "copied badge"
        );
        expect_text_aa(
            theme.on_error_container,
            theme.error_container,
            "destructive hover"
        );
        expect_text_aa(
            theme.on_surface_variant,
            theme.surface_container_low,
            "filter chip label"
        );
        expect_text_aa(
            theme.on_surface_variant,
            theme.surface_container_lowest,
            "search field hint"
        );
        expect_text_aa(
            theme.on_surface,
            theme.surface_container_lowest,
            "card title on card"
        );
        expect_text_aa(
            theme.on_surface,
            theme.surface_container_low,
            "row text on hover"
        );
        expect_text_aa(
            theme.inverse_on_surface,
            theme.inverse_surface,
            "scrim / snackbar text"
        );
        // Non-text focus ring (primary) against the surfaces it can overlay.
        expect_indicator_aa(
            theme.primary,
            theme.surface_container,
            "ring/card"
        );
        expect_indicator_aa(theme.primary, theme.surface, "ring/row");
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

void test_text_field_selection() {
    ui::TextField field;

    // Insert replaces the selection.
    field.insert_text("hello world");
    field.set_selection(5, 11); // " world"
    expect(field.has_selection(), "selection set");
    expect_eq(
        std::string_view(" world"),
        field.selection(),
        "selection content"
    );
    field.insert_text("WORLD");
    expect_eq(
        std::string_view("helloWORLD"),
        field.text(),
        "insert replaces selection"
    );
    expect_eq(10u, field.caret(), "caret after replacement");
    expect(!field.has_selection(), "selection collapsed after insert");

    // Backspace and Delete remove the selection.
    field.clear();
    field.insert_text("abcdef");
    field.set_selection(1, 4); // "bcd"
    field.backspace();
    expect_eq(
        std::string_view("aef"),
        field.text(),
        "backspace removes selection"
    );
    expect_eq(1u, field.caret(), "caret at selection start");

    field.set_selection(1, 3); // "ef"
    field.delete_forward();
    expect_eq(std::string_view("a"), field.text(), "delete removes selection");

    // Delete at the end and backspace at the start are no-ops.
    field.clear();
    field.insert_text("xy");
    field.move_end(false);
    expect_eq(2u, field.caret(), "move_end reaches the end");
    field.delete_forward();
    expect_eq(std::string_view("xy"), field.text(), "delete at end is a no-op");
    field.move_home(false);
    expect_eq(0u, field.caret(), "move_home reaches the start");
    field.backspace();
    expect_eq(
        std::string_view("xy"),
        field.text(),
        "backspace at start is a no-op"
    );

    // Caret movement stays on code point boundaries. The value is a, U+00E9,
    // b (bytes 0, 1-2, 3); the strings are split so the hex escapes cannot
    // swallow the following letter.
    field.clear();
    field.insert_text(
        "a\xC3\xA9"
        "b"
    );
    field.move_end(false);
    field.move_caret(-1, false);
    expect_eq(3u, field.caret(), "left from end lands before 'b'");
    field.move_caret(-1, false);
    expect_eq(1u, field.caret(), "left crosses the two-byte char");
    field.move_caret(1, true);
    expect(field.has_selection(), "shift+right extends");
    expect_eq(1u, field.anchor(), "anchor stays at the extend start");
    expect_eq(3u, field.caret(), "caret extended over the two-byte char");
    expect_eq(
        std::string_view("\xC3\xA9"),
        field.selection(),
        "selection covers the two-byte char"
    );

    // Select all, then shift+Home collapses to the start.
    field.clear();
    field.insert_text("select me");
    field.select_all();
    expect_eq(
        std::string_view("select me"),
        field.selection(),
        "select all selects the value"
    );
    field.move_home(true);
    expect_eq(0u, field.caret(), "shift+home collapses to start");
    expect(!field.has_selection(), "no selection at the start");

    // A plain arrow move collapses an existing selection to the moved edge.
    field.clear();
    field.insert_text("abcdef");
    field.select_all();
    field.move_caret(-1, false);
    expect_eq(0u, field.caret(), "left collapses to the selection start");
    expect(!field.has_selection(), "collapse removes the selection");
    field.select_all();
    field.move_caret(1, false);
    expect_eq(6u, field.caret(), "right collapses to the selection end");
    expect(!field.has_selection(), "collapse removes the selection");

    // Shift+arrow moves the caret from its end, shrinking the selection.
    field.select_all();
    field.move_caret(-1, true);
    expect_eq(5u, field.caret(), "shift+left shrinks from the end");
    expect_eq(0u, field.anchor(), "anchor unchanged while extending");

    // Word movement and deletion.
    field.clear();
    field.insert_text("alpha beta gamma");
    field.move_home(false);
    field.move_caret(1, false, true); // word right
    expect_eq(5u, field.caret(), "word move stops at the separator");
    field.move_caret(1, false, true);
    expect_eq(10u, field.caret(), "word move crosses the separator");
    field.move_caret(-1, false, true); // word left
    expect_eq(6u, field.caret(), "word move back starts the word");
    field.delete_word_forward();
    expect_eq(
        std::string_view("alpha gamma"),
        field.text(),
        "word delete forward"
    );

    field.clear();
    field.insert_text("alpha beta");
    field.move_end(false);
    field.delete_word_backwards();
    expect_eq(
        std::string_view("alpha "),
        field.text(),
        "word delete backwards"
    );

    // set_selection clamps and snaps to code point boundaries.
    field.clear();
    field.insert_text("a\xC3\xA9");
    field.set_selection(1, 99);
    expect_eq(1u, field.anchor(), "anchor clamped at the start");
    expect_eq(3u, field.caret(), "caret clamped to the end");
    field.set_selection(2, 0); // anchor inside the two-byte char
    expect_eq(1u, field.anchor(), "anchor snapped to boundary");
    expect_eq(0u, field.caret(), "caret snapped to start");

    // selection() normalizes a reversed range.
    field.clear();
    field.insert_text("abcdef");
    field.set_selection(4, 1);
    expect_eq(
        std::string_view("bcd"),
        field.selection(),
        "reversed selection normalized"
    );

    // Control characters never reach the value.
    field.clear();
    field.insert_text(
        "a\nb\tc\x1B"
        "d"
    );
    expect_eq(
        std::string_view("abcd"),
        field.text(),
        "control characters filtered"
    );

    // Capacity truncation never leaves a partial code point behind, even for
    // input far longer than the buffer.
    field.clear();
    const std::string long_text(300, 'x');
    field.insert_text(long_text);
    expect_eq(
        ui::TextField::kMaxChars,
        field.length(),
        "long insert capped at capacity"
    );
    field.clear();
    const std::string almost_full(ui::TextField::kMaxChars - 1, 'a');
    field.insert_text(almost_full);
    field.insert_text("\xC3\xA9\xC3\xA9");
    expect_eq(
        ui::TextField::kMaxChars - 1,
        field.length(),
        "two-byte chars dropped at capacity"
    );

    // A full field never shifts its value when nothing can be inserted.
    field.clear();
    std::string full_text;
    full_text.reserve(ui::TextField::kMaxChars);
    for (std::size_t index = 0; index < ui::TextField::kMaxChars; ++index) {
        full_text.push_back(static_cast<char>('0' + (index % 10)));
    }
    field.insert_text(full_text);
    expect_eq(
        ui::TextField::kMaxChars,
        field.length(),
        "field filled to capacity"
    );
    field.move_home(false);
    field.insert_text("abc");
    expect_eq(
        full_text,
        std::string(field.text()),
        "insert into a full field is a no-op"
    );
    expect_eq(0u, field.caret(), "caret unchanged on a full field");

    // Code point boundaries and display text.
    field.clear();
    field.insert_text("a\xC3\xA9\xE2\x98\x95"); // 1 + 2 + 3 bytes
    std::size_t boundaries[ui::TextField::kMaxChars + 1];
    const std::size_t count = field.code_point_boundaries(
        boundaries,
        sizeof(boundaries) / sizeof(boundaries[0])
    );
    expect_eq(4u, count, "boundaries include start and end");
    expect_eq(0u, boundaries[0], "first boundary at zero");
    expect_eq(1u, boundaries[1], "boundary after 'a'");
    expect_eq(3u, boundaries[2], "boundary after the two-byte char");
    expect_eq(6u, boundaries[3], "last boundary is the length");
    expect_eq(
        std::string_view("a\xC3\xA9\xE2\x98\x95"),
        field.display_text(),
        "plain display text is the value"
    );
    field.set_masked(true);
    expect_eq(
        std::string_view("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2"),
        field.display_text(),
        "masked display text is bullets"
    );

    // Pointer selection snaps, clamps, and extends from the anchor.
    field.set_masked(false);
    field.clear();
    field.insert_text("abcdef");
    field.begin_pointer_selection(2);
    expect_eq(2u, field.caret(), "pointer places the caret");
    expect(!field.has_selection(), "pointer click collapses the selection");
    field.extend_pointer_selection(5);
    expect_eq(2u, field.anchor(), "drag keeps the anchor");
    expect_eq(5u, field.caret(), "drag moves the caret");
    field.begin_pointer_selection(999);
    expect_eq(6u, field.caret(), "pointer offset clamped to the length");

    // delete_range_preserving_caret shifts the caret and anchor past the
    // deleted range and clamps offsets inside it.
    field.clear();
    field.insert_text("abcdef");
    field.set_selection(4, 6);                 // anchor 4, caret 6 ("ef")
    field.delete_range_preserving_caret(1, 3); // delete "bc"
    expect_eq(
        std::string_view("adef"),
        field.text(),
        "range deleted, rest of the value intact"
    );
    expect_eq(2u, field.anchor(), "anchor past the range shifts left");
    expect_eq(4u, field.caret(), "caret past the range shifts left");

    field.clear();
    field.insert_text("abcdef");
    field.set_selection(2, 2); // caret inside the future range
    field.delete_range_preserving_caret(1, 3);
    expect_eq(1u, field.caret(), "caret inside the range clamps to its start");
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
    expect(model.lock_button()->enabled(), "lock button enabled when unlocked");
    expect(model.password_field() == nullptr, "unlock screen gone");

    // Lock returns to the unlock screen. The lock control lives in the always
    // present top bar, so it stays mounted but disables while locked.
    model.lock_vault();
    expect(vault.state() == app::VaultState::Locked, "lock locks");
    expect(model.password_field() != nullptr, "unlock screen rebuilt");
    expect(model.lock_button() != nullptr, "lock button stays in the top bar");
    expect(
        !model.lock_button()->enabled(),
        "lock button disabled while locked"
    );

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

    // Focus the password field directly and type. (The top bar's theme control
    // now precedes the screen in tab order, so focus the field explicitly.)
    model.router()->focus(ui::AppModel::kPasswordId);
    expect_eq(
        ui::AppModel::kPasswordId,
        model.router()->focused(),
        "password field focused"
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

void test_appmodel_text_selection_routing() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model);
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");
    add_account_via_ui(model, "GitLab", "bob", "MFRGGZDFMZTWQ2LK");

    // The list screen keeps focus on the search field.
    expect_eq(
        ui::AppModel::kSearchId,
        model.router()->focused(),
        "search focused on the list"
    );
    send_text(model, "git");
    expect_eq(2u, model.result_count(), "search filters accounts");

    // Caret movement keys route to the focused field.
    send_key(model, ui::KeyCode::Home);
    expect_eq(0u, model.search_field()->caret(), "Home moves to the start");
    send_key(model, ui::KeyCode::Right);
    expect_eq(1u, model.search_field()->caret(), "Right moves one code point");
    send_key(model, ui::KeyCode::Right, true); // Shift+Right
    expect(model.search_field()->has_selection(), "Shift+Right selects");
    send_key(model, ui::KeyCode::End);
    expect_eq(3u, model.search_field()->caret(), "End moves to the caret end");
    expect(
        !model.search_field()->has_selection(),
        "End collapses the selection"
    );

    // Ctrl+A selects all; typing replaces the selection and refreshes search.
    send_key(model, ui::KeyCode::A, false, true);
    expect_eq(
        3u,
        model.search_field()->selection().size(),
        "Ctrl+A selects the whole value"
    );
    send_text(model, "hub");
    expect_eq(
        std::string_view("hub"),
        model.search_field()->text(),
        "typing replaces the selection"
    );
    expect_eq(1u, model.result_count(), "search refreshed after replace");

    // With a selection, a plain arrow move collapses it to the moved edge.
    model.search_field()->select_all();
    send_key(model, ui::KeyCode::Left);
    expect_eq(
        0u,
        model.search_field()->caret(),
        "Left collapses the selection to the start"
    );
    model.search_field()->select_all();
    send_key(model, ui::KeyCode::Right);
    expect_eq(
        3u,
        model.search_field()->caret(),
        "Right collapses the selection to the end"
    );

    // Backspace with a selection removes the selection.
    model.search_field()->set_selection(0, 1);
    send_key(model, ui::KeyCode::Backspace);
    expect_eq(
        std::string_view("ub"),
        model.search_field()->text(),
        "Backspace removes the selection"
    );
    expect_eq(1u, model.result_count(), "search refreshed after Backspace");

    // Delete removes forward of the caret.
    model.search_field()->move_home(false);
    send_key(model, ui::KeyCode::Delete);
    expect_eq(
        std::string_view("b"),
        model.search_field()->text(),
        "Delete removes forward"
    );

    // Ctrl+word movement and Ctrl+Backspace work through the router.
    send_key(model, ui::KeyCode::A, false, true);     // select the leftover "b"
    send_text(model, "one two");                      // replaces it
    send_key(model, ui::KeyCode::Home);
    send_key(model, ui::KeyCode::Right, false, true); // Ctrl+Right
    expect_eq(3u, model.search_field()->caret(), "Ctrl+Right jumps a word");
    send_key(model, ui::KeyCode::Backspace, false, true); // Ctrl+Backspace
    expect_eq(
        std::string_view(" two"),
        model.search_field()->text(),
        "Ctrl+Backspace deletes a word"
    );
}

void test_appmodel_clipboard_editing() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    std::vector<std::string> clipboard;
    std::optional<std::string> paste_source;
    ui::AppModel model(
        vault,
        ui::ThemeMode::Light,
        {},
        {},
        [&clipboard](std::string_view text) {
            clipboard.emplace_back(text);
            return true;
        }
    );
    model.set_clipboard_reader([&paste_source]() -> std::optional<std::string> {
        return paste_source;
    });
    create_vault(model);
    add_account_via_ui(model, "Hello app", "world", "JBSWY3DPEHPK3PXP");

    // Copy writes the selection to the clipboard.
    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "abc");
    expect_eq(0u, model.result_count(), "search narrows to no matches");
    model.search_field()->select_all();
    send_key(model, ui::KeyCode::C, false, true);
    expect_eq(1u, clipboard.size(), "copy wrote the clipboard");
    if (!clipboard.empty()) {
        expect_eq(
            std::string("abc"),
            clipboard[0],
            "copy carried the selection"
        );
    }

    // Cut copies and deletes; the emptied search shows every account again.
    send_key(model, ui::KeyCode::X, false, true);
    expect_eq(2u, clipboard.size(), "cut wrote the clipboard");
    if (clipboard.size() == 2) {
        expect_eq(std::string("abc"), clipboard[1], "cut carried the text");
    }
    expect_eq(0u, model.search_field()->length(), "cut emptied the field");
    expect_eq(1u, model.result_count(), "search refreshed after cut");

    // Paste inserts at the caret and refreshes search.
    paste_source = "hello";
    send_key(model, ui::KeyCode::V, false, true);
    expect_eq(
        std::string_view("hello"),
        model.search_field()->text(),
        "paste inserted the clipboard"
    );
    expect_eq(1u, model.result_count(), "search refreshed after paste");

    // A failing reader reports the clipboard as unavailable.
    paste_source.reset();
    send_key(model, ui::KeyCode::V, false, true);
    expect_eq(
        std::string("Clipboard is unavailable."),
        model.feedback_message(),
        "failed paste reports unavailable"
    );

    // Masked fields reject copy and cut but accept paste.
    model.open_add_account();
    model.router()->focus(ui::AppModel::kSecretId);
    send_text(model, "JBSWY3DPEHPK3PXP");
    model.secret_field()->select_all();
    const std::size_t before = clipboard.size();
    send_key(model, ui::KeyCode::C, false, true);
    expect_eq(before, clipboard.size(), "masked copy denied");
    send_key(model, ui::KeyCode::X, false, true);
    expect_eq(before, clipboard.size(), "masked cut denied");
    expect(
        model.secret_field()->has_selection(),
        "masked selection kept after denied copy"
    );
    paste_source = "MFRGGZDFMZTWQ2LK";
    send_key(model, ui::KeyCode::V, false, true);
    expect_eq(
        std::string_view("MFRGGZDFMZTWQ2LK"),
        model.secret_field()->text(),
        "masked paste allowed"
    );

    // Pasting during an active composition ends it: the draft is erased at
    // its recorded position while the paste lands at the user's caret, and
    // a late commit inserts once instead of duplicating the draft.
    model.cancel_form();
    model.router()->focus(ui::AppModel::kSearchId);
    replace_text(model.search_field(), "ABCDE");
    send_text_editing(model, "\xE3\x81\x8B");  // "ka" draft lands at the end
    model.search_field()->set_selection(2, 2); // caret moves before the draft
    paste_source = "XYZ";
    send_key(model, ui::KeyCode::V, false, true);
    expect_eq(
        std::string_view("ABXYZCDE"),
        model.search_field()->text(),
        "paste lands at the moved caret and erases the draft"
    );
    send_text(model, "\xE3\x81\x8B"); // the late IME commit
    expect_eq(
        std::string_view(
            "ABXYZ\xE3\x81\x8B"
            "CDE"
        ),
        model.search_field()->text(),
        "late commit inserts once"
    );
}

void test_appmodel_clipboard_write_failure() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    bool write_fails = true;
    ui::AppModel model(
        vault,
        ui::ThemeMode::Light,
        {},
        {},
        [&write_fails](std::string_view) { return !write_fails; }
    );
    create_vault(model);

    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "abc");
    model.search_field()->select_all();

    // A failed cut keeps the selection and reports the failure.
    send_key(model, ui::KeyCode::X, false, true);
    expect_eq(3u, model.search_field()->length(), "failed cut keeps the text");
    expect(
        model.search_field()->has_selection(),
        "failed cut keeps the selection"
    );
    expect_eq(
        std::string("Clipboard is unavailable."),
        model.feedback_message(),
        "failed cut reports unavailable"
    );

    // A failed copy reports the failure too.
    write_fails = false;
    send_key(model, ui::KeyCode::C, false, true);
    expect_eq(
        std::string("Copied to clipboard."),
        model.feedback_message(),
        "copy succeeds once the writer works"
    );
    write_fails = true;
    model.search_field()->select_all();
    send_key(model, ui::KeyCode::X, false, true);
    expect_eq(
        3u,
        model.search_field()->length(),
        "cut fails again while the writer fails"
    );

    // Once the writer works, the cut deletes and reports success.
    write_fails = false;
    send_key(model, ui::KeyCode::X, false, true);
    expect_eq(0u, model.search_field()->length(), "successful cut deletes");
    expect_eq(
        std::string("Cut to clipboard."),
        model.feedback_message(),
        "successful cut reports success"
    );
}

void test_appmodel_text_composition() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model);
    model.router()->focus(ui::AppModel::kSearchId);

    // A composition draft replaces the previous draft.
    send_text_editing(model, "\xE3\x81\x8B");
    expect_eq(
        std::string_view("\xE3\x81\x8B"),
        model.search_field()->text(),
        "composition draft inserted"
    );
    send_text_editing(model, "\xE3\x81\x8B\xE3\x82\x93");
    expect_eq(
        std::string_view("\xE3\x81\x8B\xE3\x82\x93"),
        model.search_field()->text(),
        "composition replaces the previous draft"
    );

    // The committed text keeps a single copy.
    send_text(model, "\xE3\x81\x8B\xE3\x82\x93");
    expect_eq(
        std::string_view("\xE3\x81\x8B\xE3\x82\x93"),
        model.search_field()->text(),
        "commit does not duplicate the draft"
    );

    // An empty composition ends without committing.
    send_text_editing(model, "x");
    send_text_editing(model, "");
    expect_eq(
        std::string_view("\xE3\x81\x8B\xE3\x82\x93"),
        model.search_field()->text(),
        "cancelled composition removed"
    );

    // A later composition still works.
    send_text_editing(model, "ab");
    send_text_editing(model, "");
    expect_eq(
        std::string_view("\xE3\x81\x8B\xE3\x82\x93"),
        model.search_field()->text(),
        "second composition cleaned up"
    );

    // Near capacity, a composition draft only erases the bytes actually
    // inserted, never existing text.
    const std::string almost_full(ui::TextField::kMaxChars - 1, 'x');
    replace_text(model.search_field(), almost_full);
    send_text_editing(model, "yz"); // only one byte fits
    expect_eq(
        ui::TextField::kMaxChars,
        model.search_field()->length(),
        "draft fills the remaining room"
    );
    send_text_editing(model, ""); // cancel
    expect_eq(
        ui::TextField::kMaxChars - 1,
        model.search_field()->length(),
        "cancel erases only the inserted byte"
    );
    expect_eq(
        almost_full,
        std::string(model.search_field()->text()),
        "existing text intact after cancelled draft"
    );

    // Moving the caret during a composition: the old draft is erased at its
    // recorded position while the user's caret survives the erase, and the
    // new draft inserts at the moved caret: "keep medraft" with "draft"
    // removed and "more" at index 3 is "kee" + "more" + "p me".
    replace_text(model.search_field(), "keep me");
    send_text_editing(model, "draft");         // draft lands at the end
    model.search_field()->set_selection(3, 3); // caret moves into the middle
    send_text_editing(model, "more");
    expect_eq(
        std::string_view(
            "kee"
            "more"
            "p me"
        ),
        model.search_field()->text(),
        "moved caret survives the draft erase"
    );

    // A commit arriving after the caret moved does not duplicate the draft:
    // the draft is erased at its recorded position and the commit lands at
    // the user's caret: "keep medraft" becomes "kee" + "draft" + "p me".
    replace_text(model.search_field(), "keep me");
    send_text_editing(model, "draft");
    model.search_field()->set_selection(3, 3);
    send_text(model, "draft"); // the IME commit for the moved-away draft
    expect_eq(
        std::string_view(
            "kee"
            "draft"
            "p me"
        ),
        model.search_field()->text(),
        "late commit does not duplicate the draft"
    );

    // Clicking outside every widget drops focus and abandons the draft;
    // refocusing and typing keeps the composed text instead of silently
    // erasing it with the next keystroke.
    model.arrange(1024.0F, 720.0F);
    replace_text(model.search_field(), "base");
    send_text_editing(model, "draft");
    send_pointer(
        model,
        ui::Vec2{2.0F, 2.0F},
        ui::InputEvent::Kind::PointerDown
    );
    expect_eq(
        ui::kNoWidget,
        model.router()->focused(),
        "focus dropped on the empty-space click"
    );
    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "x");
    expect(
        std::string(model.search_field()->text()).find("draft") !=
            std::string::npos,
        "refocused typing keeps the composed text"
    );
}

void test_appmodel_caret_overlay_and_pointer() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model);
    model.router()->focus(ui::AppModel::kSearchId);

    // Without a measurer no caret geometry is emitted.
    const std::size_t baseline = count_solid_rects(model);

    // A fixed 7 px per character measurer makes the geometry predictable.
    model.set_text_measurer([](vars::TextStyleId, std::string_view text) {
        return static_cast<float>(text.size()) * 7.0F;
    });
    expect_eq(
        baseline + 1,
        count_solid_rects(model),
        "focused field emits the caret"
    );

    model.search_field()->insert_text("abc");
    model.search_field()->select_all();
    expect_eq(
        baseline + 2,
        count_solid_rects(model),
        "selection adds the highlight rect"
    );

    // Pointer placement maps x onto the nearest code point boundary.
    const ui::Rect bounds = model.search_field()->bounds();
    const float center_y  = bounds.y + bounds.height / 2.0F;
    send_pointer(
        model,
        ui::Vec2{bounds.x + ui::TextField::kPaddingX + 9.0F, center_y},
        ui::InputEvent::Kind::PointerDown
    );
    expect_eq(1u, model.search_field()->caret(), "click places the caret");
    expect(
        !model.search_field()->has_selection(),
        "click collapses the selection"
    );
    send_pointer(
        model,
        ui::Vec2{bounds.x + ui::TextField::kPaddingX + 20.0F, center_y},
        ui::InputEvent::Kind::PointerMove
    );
    expect_eq(1u, model.search_field()->anchor(), "drag keeps the anchor");
    expect_eq(3u, model.search_field()->caret(), "drag extends the caret");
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

// --- Account list, search, CRUD, clipboard --------------------------------

void test_appmodel_account_list_and_crud() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    TestWallClock wall;
    wall.time =
        std::chrono::system_clock::time_point{std::chrono::seconds{1700000010}};
    TestClock mono;
    mono.time =
        std::chrono::steady_clock::time_point{std::chrono::seconds{100}};
    std::vector<std::string> clipboard;
    ui::AppModel model(
        vault,
        ui::ThemeMode::Light,
        [&wall] { return wall.time; },
        [&mono] { return mono.time; },
        [&clipboard](std::string_view text) {
            clipboard.emplace_back(text);
            return true;
        }
    );
    create_vault(model);
    expect(vault.state() == app::VaultState::Unlocked, "vault created");
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "unlock lands on account list"
    );
    expect(model.search_field() != nullptr, "list has search field");
    expect_eq(
        ui::AppModel::kSearchId,
        model.router()->focused(),
        "search field initially focused"
    );
    expect_eq(0u, model.result_count(), "empty vault has no accounts");
    expect_eq(0u, model.visible_row_count(), "no rows mounted");
    expect_eq(1u, model.page_count(), "empty list has one page");
    expect(!model.prev_page_button()->enabled(), "prev disabled when empty");
    expect(!model.next_page_button()->enabled(), "next disabled when empty");
    const std::string empty_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        empty_texts.find("No accounts yet. Add your first account.") !=
            std::string::npos,
        "empty state hint drawn"
    );

    // Open add form and verify defaults and masking.
    model.open_add_account();
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "add screen active"
    );
    expect(model.issuer_field() != nullptr, "issuer field exists");
    expect(model.label_field() != nullptr, "label field exists");
    expect(model.secret_field() != nullptr, "secret field exists");
    expect_eq(
        std::string_view("6"),
        model.digits_field()->text(),
        "digits default to 6"
    );
    expect_eq(
        std::string_view("30"),
        model.period_field()->text(),
        "period defaults to 30"
    );
    expect(model.secret_field()->masked(), "secret starts masked");
    expect(!model.secret_revealed(), "secret starts hidden");

    model.issuer_field()->insert_text("GitHub");
    model.label_field()->insert_text("alice@example.com");
    model.secret_field()->insert_text("JBSWY3DPEHPK3PXP");
    const std::string masked_form = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        masked_form.find("JBSWY3DPEHPK3PXP") == std::string::npos,
        "masked form does not draw the raw secret"
    );
    model.toggle_secret_reveal();
    expect(model.secret_revealed(), "reveal toggle sets state");
    expect(!model.secret_field()->masked(), "reveal unmasks field");
    expect_eq(
        std::string_view("Hide"),
        model.reveal_secret_button()->label(),
        "reveal button reads Hide when shown"
    );
    const std::string revealed_form = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        revealed_form.find("JBSWY3DPEHPK3PXP") != std::string::npos,
        "revealed form draws the secret"
    );
    model.toggle_secret_reveal();
    expect(model.secret_field()->masked(), "hiding masks field again");
    expect_eq(
        std::string_view("Show"),
        model.reveal_secret_button()->label(),
        "reveal button reads Show when hidden"
    );

    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "successful add returns to list"
    );
    expect_eq(1u, model.result_count(), "account added to list");
    expect_eq(1u, model.visible_row_count(), "one row mounted");
    expect(model.row(0) != nullptr && model.row(0)->active(), "row active");
    expect(model.row(1) != nullptr && !model.row(1)->active(), "row 1 idle");
    expect(model.row(0)->code().size() == 6, "row shows six-digit code");
    expect(
        model.feedback_message().find("added") != std::string::npos,
        "add feedback shown"
    );

    const domain::TotpAccount *added = find_in_vault_first(model);
    expect(added != nullptr, "account persisted in vault");
    if (added == nullptr) {
        return;
    }
    const std::string github_id = added->id;
    expect_eq(
        std::string_view("GitHub"),
        std::string_view(added->issuer),
        "issuer saved"
    );
    expect_eq(
        std::string_view("alice@example.com"),
        std::string_view(added->label),
        "label saved"
    );
    expect(
        added->settings.algorithm == domain::TotpAlgorithm::Sha1,
        "default algorithm SHA-1"
    );
    expect_eq(6u, added->settings.digits, "default digits saved");
    expect_eq(30u, added->settings.period_seconds, "default period saved");
    const std::string first_code(model.row(0)->code());
    const std::string formatted =
        first_code.substr(0, 3) + " " + first_code.substr(3);
    const std::string list_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(list_texts.find("GitHub") != std::string::npos, "list draws issuer");
    expect(
        list_texts.find("alice@example.com") != std::string::npos,
        "list draws label"
    );
    expect(
        list_texts.find(formatted) != std::string::npos,
        "list draws grouped code"
    );
    expect(
        list_texts.find("JBSWY3DPEHPK3PXP") == std::string::npos,
        "list never draws the secret"
    );

    // Copy via the row's copy button activated by Enter.
    model.router()->focus(
        ui::AppModel::row_action_id(0, ui::AppModel::kRowActionCopy)
    );
    send_key(model, ui::KeyCode::Enter);
    expect_eq(1u, clipboard.size(), "copy button invokes clipboard once");
    if (!clipboard.empty()) {
        expect_eq(first_code, clipboard[0], "clipboard gets raw code");
    }
    expect(
        model.feedback_message().find("copied") != std::string::npos,
        "copy feedback shown"
    );

    // Add three more accounts to force paging.
    add_account_via_ui(model, "GitLab", "bob", "GEZDGNBVGY3TQOJQ");
    add_account_via_ui(model, "Mail", "carol", "MFRGGZDFMZTWQ2LK");
    add_account_via_ui(model, "Steam", "dave", "ORSXG5A=");
    expect_eq(4u, model.result_count(), "four accounts listed");
    expect_eq(2u, model.page_count(), "four accounts need two pages");
    expect_eq(3u, model.visible_row_count(), "first page mounts three rows");
    expect(model.next_page_button()->enabled(), "next enabled on page 1");
    expect(!model.prev_page_button()->enabled(), "prev disabled on page 1");
    const std::string page1_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        page1_texts.find("Page 1 of 2") != std::string::npos,
        "page indicator on first page"
    );
    expect(
        page1_texts.find("GitHub") != std::string::npos &&
            page1_texts.find("Steam") == std::string::npos,
        "page 1 shows only its rows"
    );

    model.router()->focus(ui::AppModel::kNextPageId);
    send_key(model, ui::KeyCode::Enter);
    expect_eq(1u, model.page_index(), "next button advances page");
    expect_eq(1u, model.visible_row_count(), "last page mounts one row");
    expect(!model.next_page_button()->enabled(), "next disabled on page 2");
    expect(model.prev_page_button()->enabled(), "prev enabled on page 2");
    const std::string page2_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        page2_texts.find("Page 2 of 2") != std::string::npos,
        "page indicator on second page"
    );
    expect(
        page2_texts.find("Steam") != std::string::npos &&
            page2_texts.find("GitHub") == std::string::npos,
        "page 2 shows only the fourth account"
    );

    model.router()->focus(ui::AppModel::kPrevPageId);
    send_key(model, ui::KeyCode::Enter);
    expect_eq(0u, model.page_index(), "prev button returns to page 1");

    // Mouse wheel pages the list as well.
    ui::InputEvent scroll{};
    scroll.kind     = ui::InputEvent::Kind::Scroll;
    scroll.scroll_y = -1.0;
    model.handle_event(scroll);
    expect_eq(1u, model.page_index(), "wheel down advances page");
    scroll.scroll_y = 1.0;
    model.handle_event(scroll);
    expect_eq(0u, model.page_index(), "wheel up returns to first page");

    // Search is case-insensitive across issuer and label and resets paging.
    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "hub");
    expect_eq(
        std::string_view("hub"),
        model.search_query(),
        "search query tracks field"
    );
    expect_eq(1u, model.result_count(), "issuer search matches one account");
    expect_eq(1u, model.visible_row_count(), "search mounts matching row");
    expect_eq(0u, model.page_index(), "search resets page");
    expect(model.feedback_message().empty(), "search clears old feedback");
    const std::string hub_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        hub_texts.find("GitHub") != std::string::npos &&
            hub_texts.find("GitLab") == std::string::npos,
        "search filters visible rows"
    );

    erase_chars(model, 3);
    send_text(model, "  ");
    expect_eq(4u, model.result_count(), "blank query returns all accounts");
    erase_chars(model, 2);
    send_text(model, "zzz");
    expect_eq(0u, model.result_count(), "no-match query returns empty");
    expect_eq(0u, model.visible_row_count(), "no rows mounted on no match");
    expect(!model.prev_page_button()->enabled(), "prev disabled on no match");
    expect(!model.next_page_button()->enabled(), "next disabled on no match");
    const std::string no_match_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        no_match_texts.find("No accounts match your search.") !=
            std::string::npos,
        "no-match message drawn"
    );
    erase_chars(model, 3);
    send_text(model, "MAIL");
    expect_eq(1u, model.result_count(), "label search is case-insensitive");
    expect(model.row(0)->code().size() == 6, "filtered row shows code");
    erase_chars(model, 4);
    send_text(model, "alice");
    expect_eq(1u, model.result_count(), "label substring matches");
    erase_chars(model, 5);
    expect_eq(4u, model.result_count(), "clearing search restores all");

    // Edit account through the row Edit button.
    model.router()->focus(
        ui::AppModel::row_action_id(0, ui::AppModel::kRowActionEdit)
    );
    send_key(model, ui::KeyCode::Enter);
    expect(
        model.account_view() == ui::AppModel::AccountView::EditAccount,
        "edit button opens edit screen"
    );
    expect_eq(
        std::string_view("GitHub"),
        model.issuer_field()->text(),
        "edit prefills issuer"
    );
    expect_eq(
        std::string_view("alice@example.com"),
        model.label_field()->text(),
        "edit prefills label"
    );
    expect_eq(
        std::string_view(""),
        model.secret_field()->text(),
        "edit leaves secret blank"
    );
    expect(model.secret_field()->masked(), "edit secret starts masked");
    expect(
        model.form_algorithm() == domain::TotpAlgorithm::Sha1,
        "edit prefills algorithm"
    );
    const domain::TotpAccount *before_edit = find_in_vault(model, github_id);
    expect(before_edit != nullptr, "account found before edit");
    if (before_edit == nullptr) {
        return;
    }
    const std::string original_secret = secret_bytes(*before_edit);
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "blank secret edit saves"
    );
    expect(
        model.feedback_message().find("saved") != std::string::npos,
        "save feedback shown"
    );
    added = find_in_vault(model, github_id);
    expect(added != nullptr, "account still present");
    if (added == nullptr) {
        return;
    }
    expect_eq(
        original_secret,
        secret_bytes(*added),
        "blank secret keeps existing secret"
    );

    // Edit fields, algorithm, digits, period, and secret.
    model.open_edit_account(github_id);
    replace_text(model.issuer_field(), "GitHub Corp");
    replace_text(model.label_field(), "alice-ops");
    model.cycle_algorithm();
    expect(
        model.form_algorithm() == domain::TotpAlgorithm::Sha256,
        "algorithm cycles to SHA-256"
    );
    replace_text(model.digits_field(), "8");
    replace_text(model.period_field(), "60");
    model.secret_field()->insert_text("GEZDGNBVGY3TQOJQ");
    expect(model.secret_field()->masked(), "new secret starts masked");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "edit with new secret saves"
    );
    expect(!model.secret_revealed(), "reveal state resets after save");
    added = find_in_vault(model, github_id);
    expect(added != nullptr, "edited account found");
    if (added == nullptr) {
        return;
    }
    expect_eq(
        std::string_view("GitHub Corp"),
        std::string_view(added->issuer),
        "issuer updated"
    );
    expect_eq(
        std::string_view("alice-ops"),
        std::string_view(added->label),
        "label updated"
    );
    expect(
        added->settings.algorithm == domain::TotpAlgorithm::Sha256,
        "algorithm updated"
    );
    expect_eq(8u, added->settings.digits, "digits updated");
    expect_eq(60u, added->settings.period_seconds, "period updated");
    expect(secret_bytes(*added) != original_secret, "secret replaced");
    expect_eq(8u, model.row(0)->code().size(), "row shows eight-digit code");

    // Invalid edit keeps the form and its values.
    model.open_edit_account(github_id);
    replace_text(model.issuer_field(), "");
    replace_text(model.label_field(), "draft-label");
    replace_text(model.digits_field(), "7");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::EditAccount,
        "invalid edit stays on form"
    );
    expect(!model.error_message().empty(), "invalid edit shows error");
    expect_eq(
        std::string_view(""),
        model.issuer_field()->text(),
        "invalid issuer keeps edited value"
    );
    expect_eq(
        std::string_view("draft-label"),
        model.label_field()->text(),
        "invalid edit keeps label draft"
    );
    expect_eq(
        std::string_view("7"),
        model.digits_field()->text(),
        "invalid edit keeps digits draft"
    );
    expect_eq(
        std::string_view("GitHub Corp"),
        std::string_view(find_in_vault(model, github_id)->issuer),
        "invalid edit leaves vault unchanged"
    );

    replace_text(model.issuer_field(), "GitHub Corp");
    model.secret_field()->insert_text("bad secret!");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::EditAccount,
        "invalid Base32 stays on form"
    );
    expect(
        model.error_message().find("Base32") != std::string::npos,
        "invalid Base32 error shown"
    );
    expect_eq(
        std::string_view("bad secret!"),
        model.secret_field()->text(),
        "invalid secret kept in field"
    );
    expect(
        secret_bytes(*find_in_vault(model, github_id)) != "bad secret!",
        "invalid secret not persisted"
    );

    replace_text(model.secret_field(), "");
    replace_text(model.digits_field(), "8");
    replace_text(model.period_field(), "60");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "corrected edit saves"
    );
    expect_eq(
        std::string_view("draft-label"),
        std::string_view(find_in_vault(model, github_id)->label),
        "corrected edit commits label"
    );

    // Delete confirmation: cancel first, then confirm with keyboard.
    model.router()->focus(
        ui::AppModel::row_action_id(0, ui::AppModel::kRowActionDelete)
    );
    send_key(model, ui::KeyCode::Enter);
    expect(
        model.account_view() == ui::AppModel::AccountView::DeleteConfirm,
        "delete button opens confirmation"
    );
    expect(model.delete_cancel_button() != nullptr, "cancel exists");
    expect(model.delete_confirm_button() != nullptr, "confirm exists");
    expect_eq(
        ui::AppModel::kDeleteCancelId,
        model.router()->focused(),
        "delete confirmation focuses cancel"
    );
    send_key(model, ui::KeyCode::Escape);
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "Escape cancels deletion"
    );
    expect_eq(4u, model.result_count(), "cancel keeps account");

    model.open_delete_account(github_id);
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kDeleteConfirmId,
        model.router()->focused(),
        "Tab moves to delete confirmation"
    );
    send_key(model, ui::KeyCode::Enter);
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "confirm returns to list"
    );
    expect_eq(3u, model.result_count(), "confirmed delete removes account");
    expect(
        find_in_vault(model, github_id) == nullptr,
        "deleted account gone from vault"
    );
    expect(
        model.feedback_message().find("deleted") != std::string::npos,
        "delete feedback shown"
    );

    model.lock_vault();
    expect(vault.state() == app::VaultState::Locked, "lock relocks vault");
    expect(model.search_field() == nullptr, "list screen torn down on lock");
    expect_eq(0u, model.result_count(), "session results cleared on lock");
    expect(model.search_query().empty(), "search cleared on lock");
}

// --- TOTP runtime countdown and rollover ----------------------------------

void test_appmodel_totp_rollover() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    TestWallClock wall;
    wall.time =
        std::chrono::system_clock::time_point{std::chrono::seconds{1700000010}};
    TestClock mono;
    mono.time = std::chrono::steady_clock::time_point{};
    std::vector<std::string> clipboard;
    ui::AppModel model(
        vault,
        ui::ThemeMode::Light,
        [&wall] { return wall.time; },
        [&mono] { return mono.time; },
        [&clipboard](std::string_view text) {
            clipboard.emplace_back(text);
            return true;
        }
    );
    create_vault(model);
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");
    expect_eq(1u, model.result_count(), "account added for rollover");
    const domain::TotpAccount *account = find_in_vault_first(model);
    expect(account != nullptr, "rollover account present");
    if (account == nullptr) {
        return;
    }
    const std::string account_id = account->id;

    tick_model(model);
    expect_eq(
        0u,
        model.row(0)->progress_permille(),
        "step starts at zero progress"
    );
    const std::string first_code(model.row(0)->code());
    expect_eq(6u, first_code.size(), "first code has six digits");

    mono.time += std::chrono::seconds(5);
    tick_model(model);
    expect_eq(166u, model.row(0)->progress_permille(), "progress at 5s");
    expect_eq(
        first_code,
        std::string(model.row(0)->code()),
        "code stable within step at 5s"
    );

    mono.time += std::chrono::seconds(10);
    tick_model(model);
    expect_eq(500u, model.row(0)->progress_permille(), "progress at 15s");
    expect_eq(
        first_code,
        std::string(model.row(0)->code()),
        "code stable within step at 15s"
    );

    mono.time += std::chrono::seconds(14);
    tick_model(model);
    expect_eq(966u, model.row(0)->progress_permille(), "progress at 29s");
    expect_eq(
        first_code,
        std::string(model.row(0)->code()),
        "code stable just before rollover"
    );

    model.copy_account_code(account_id);
    expect_eq(1u, clipboard.size(), "clipboard called before rollover");
    if (!clipboard.empty()) {
        expect_eq(first_code, clipboard[0], "copied code matches row");
    }

    mono.time += std::chrono::seconds(1);
    tick_model(model);
    expect_eq(0u, model.row(0)->progress_permille(), "progress resets at 30s");
    const std::string second_code(model.row(0)->code());
    expect_eq(6u, second_code.size(), "second code has six digits");
    expect(second_code != first_code, "code changes after rollover");
    expect(
        model.row(0)->progress_permille() < 10u,
        "countdown restarts after rollover"
    );

    model.copy_account_code(account_id);
    expect_eq(2u, clipboard.size(), "clipboard called after rollover");
    if (clipboard.size() >= 2) {
        expect_eq(second_code, clipboard[1], "copied new code");
        expect(clipboard[1] != first_code, "copy reflects rollover");
    }

    // Copy evaluates the runtime even before the next frame refreshes rows.
    mono.time += std::chrono::seconds(30);
    model.copy_account_code(account_id);
    expect_eq(3u, clipboard.size(), "third copy happened");
    if (clipboard.size() >= 3) {
        expect(
            clipboard[2] != second_code,
            "copy advances with monotonic clock"
        );
    }
    tick_model(model);
    if (clipboard.size() >= 3) {
        expect_eq(
            clipboard[2],
            std::string(model.row(0)->code()),
            "row catches up to copied step"
        );
    }

    // Another account keeps its own runtime entry and also rolls over.
    add_account_via_ui(model, "Mail", "carol", "MFRGGZDFMZTWQ2LK");
    expect_eq(2u, model.result_count(), "second account added");
    expect_eq(2u, model.visible_row_count(), "two rows mounted");
    expect(model.row(1)->code().size() == 6, "second row has a code");
    mono.time += std::chrono::seconds(30);
    tick_model(model);
    expect_eq(
        0u,
        model.row(0)->progress_permille(),
        "first row rolls with its own runtime"
    );
    expect_eq(
        0u,
        model.row(1)->progress_permille(),
        "second row rolls with its own runtime"
    );
}

// --- Form validation and edit state ---------------------------------------

void test_appmodel_account_form_validation() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model);

    model.open_add_account();
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "form open"
    );

    // Empty fields are rejected and state stays on the form.
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "empty account rejected"
    );
    expect(!model.error_message().empty(), "empty account shows error");
    expect_eq(0u, model.result_count(), "no account added on error");

    model.issuer_field()->insert_text("Acme");
    model.label_field()->insert_text("dev");
    model.secret_field()->insert_text("not-base32!");
    model.cycle_algorithm();
    expect(
        model.form_algorithm() == domain::TotpAlgorithm::Sha256,
        "algorithm toggles to SHA-256"
    );
    expect_eq(
        std::string_view("SHA-256"),
        model.algorithm_button()->label(),
        "algorithm button label updates"
    );
    model.cycle_algorithm();
    expect(
        model.form_algorithm() == domain::TotpAlgorithm::Sha512,
        "algorithm cycles to SHA-512"
    );
    expect_eq(
        std::string_view("SHA-512"),
        model.algorithm_button()->label(),
        "algorithm button label SHA-512"
    );
    model.cycle_algorithm();
    expect(
        model.form_algorithm() == domain::TotpAlgorithm::Sha1,
        "algorithm wraps to SHA-1"
    );
    expect_eq(
        std::string_view("SHA-1"),
        model.algorithm_button()->label(),
        "algorithm button label SHA-1"
    );
    model.cycle_algorithm();

    replace_text(model.digits_field(), "8");
    replace_text(model.period_field(), "60");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "invalid secret stays on form"
    );
    expect(
        model.error_message().find("Base32") != std::string::npos,
        "invalid secret error names Base32"
    );
    expect_eq(
        std::string_view("Acme"),
        model.issuer_field()->text(),
        "issuer retained on error"
    );
    expect_eq(
        std::string_view("dev"),
        model.label_field()->text(),
        "label retained on error"
    );
    expect_eq(
        std::string_view("not-base32!"),
        model.secret_field()->text(),
        "secret retained on error"
    );
    expect_eq(
        std::string_view("8"),
        model.digits_field()->text(),
        "digits retained on error"
    );
    expect_eq(
        std::string_view("60"),
        model.period_field()->text(),
        "period retained on error"
    );
    expect(
        model.form_algorithm() == domain::TotpAlgorithm::Sha256,
        "algorithm retained on error"
    );
    expect(model.secret_field()->masked(), "secret still masked on error");

    // Non-numeric digits and out-of-range digits are rejected inline.
    replace_text(model.digits_field(), "abc");
    model.submit_account_form();
    expect(
        model.error_message().find("Digits") != std::string::npos,
        "non-numeric digits error"
    );
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "non-numeric digits stays on form"
    );
    expect_eq(
        std::string_view("not-base32!"),
        model.secret_field()->text(),
        "secret kept after digits error"
    );
    replace_text(model.digits_field(), "5");
    model.submit_account_form();
    expect(
        model.error_message().find("Digits") != std::string::npos,
        "out-of-range digits error"
    );
    expect_eq(
        std::string_view("5"),
        model.digits_field()->text(),
        "out-of-range digits kept"
    );
    replace_text(model.digits_field(), "8");

    // Non-numeric, zero, and out-of-range periods are rejected.
    replace_text(model.period_field(), "abc");
    model.submit_account_form();
    expect(
        model.error_message().find("Period") != std::string::npos,
        "non-numeric period error"
    );
    replace_text(model.period_field(), "0");
    model.submit_account_form();
    expect(
        model.error_message().find("Period") != std::string::npos,
        "zero period error"
    );
    expect_eq(
        std::string_view("0"),
        model.period_field()->text(),
        "zero period kept"
    );
    replace_text(model.period_field(), "60");

    // Valid input saves.
    replace_text(model.secret_field(), "JBSWY3DPEHPK3PXP");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "valid account saves"
    );
    expect_eq(1u, model.result_count(), "account count is one");
    expect(model.error_message().empty(), "error cleared on success");
    expect(
        model.feedback_message().find("added") != std::string::npos,
        "add feedback after validation"
    );
    const domain::TotpAccount *account = find_in_vault_first(model);
    expect(account != nullptr, "valid account persisted");
    if (account == nullptr) {
        return;
    }
    const std::string account_id      = account->id;
    const std::string original_secret = secret_bytes(*account);
    expect(
        account->settings.algorithm == domain::TotpAlgorithm::Sha256,
        "saved algorithm SHA-256"
    );
    expect_eq(8u, account->settings.digits, "saved digits 8");
    expect_eq(60u, account->settings.period_seconds, "saved period 60");

    // List never exposes the secret.
    const std::string list_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        list_texts.find("JBSWY3DPEHPK3PXP") == std::string::npos,
        "secret not drawn on list"
    );
    expect(model.row(0)->code().size() == 8, "row code uses eight digits");

    // Edit with blank secret keeps the stored secret.
    model.open_edit_account(account_id);
    expect_eq(
        std::string_view(""),
        model.secret_field()->text(),
        "edit starts with empty secret"
    );
    replace_text(model.label_field(), "ops");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "edit with blank secret saves"
    );
    expect_eq(
        original_secret,
        secret_bytes(*find_in_vault(model, account_id)),
        "edit kept stored secret"
    );

    // Invalid Base32 on edit preserves the form and stored secret.
    model.open_edit_account(account_id);
    model.secret_field()->insert_text("bad secret!");
    replace_text(model.label_field(), "ops-draft");
    model.submit_account_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::EditAccount,
        "invalid edit secret stays on form"
    );
    expect(
        model.error_message().find("Base32") != std::string::npos,
        "edit invalid secret error"
    );
    expect_eq(
        std::string_view("bad secret!"),
        model.secret_field()->text(),
        "edit invalid secret retained"
    );
    expect_eq(
        std::string_view("ops-draft"),
        model.label_field()->text(),
        "edit label draft retained"
    );
    expect_eq(
        original_secret,
        secret_bytes(*find_in_vault(model, account_id)),
        "invalid edit did not change secret"
    );

    // Reveal applies to edit form as well.
    model.toggle_secret_reveal();
    const std::string edit_texts = draw_model_texts(model, 1024.0F, 720.0F);
    expect(
        edit_texts.find("bad secret!") != std::string::npos,
        "revealed edit secret drawn"
    );

    // Cancel discards the draft.
    model.router()->focus(ui::AppModel::kFormCancelId);
    send_key(model, ui::KeyCode::Space);
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "cancel button returns to list"
    );
    expect(model.error_message().empty(), "cancel clears error");
    expect_eq(
        std::string_view("ops"),
        std::string_view(find_in_vault(model, account_id)->label),
        "cancel discards draft label"
    );
}

// --- Keyboard, focus, and pointer flows -----------------------------------

void test_appmodel_keyboard_and_pointer_navigation() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    std::vector<std::string> clipboard;
    ui::AppModel model(
        vault,
        ui::ThemeMode::Light,
        {},
        {},
        [&clipboard](std::string_view text) {
            clipboard.emplace_back(text);
            return true;
        }
    );
    create_vault(model);
    expect_eq(
        ui::AppModel::kSearchId,
        model.router()->focused(),
        "list starts focused on search"
    );
    expect(model.search_field()->focused(), "search field marked focused");

    // Tab order: the top bar's theme and lock controls come first, then the
    // list header (Backup, auto-lock), then the search row. With an empty list
    // the paging buttons are disabled and skipped, so a forward Tab from Add
    // wraps to the top bar.
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kAddAccountId,
        model.router()->focused(),
        "Tab reaches Add button"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kThemeId,
        model.router()->focused(),
        "Tab wraps past disabled paging to the top-bar theme"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kLockId,
        model.router()->focused(),
        "Tab reaches the top-bar lock"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kBackupId,
        model.router()->focused(),
        "Tab reaches Backup"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kAutoLockId,
        model.router()->focused(),
        "Tab reaches auto-lock"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kSearchId,
        model.router()->focused(),
        "Tab wraps from auto-lock back to search"
    );
    send_key(model, ui::KeyCode::Tab, true);
    expect_eq(
        ui::AppModel::kAutoLockId,
        model.router()->focused(),
        "Shift+Tab goes backward"
    );

    // Space activates a focused button.
    model.router()->focus(ui::AppModel::kAddAccountId);
    send_key(model, ui::KeyCode::Space);
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "Space activates Add account"
    );
    expect_eq(
        ui::AppModel::kIssuerId,
        model.router()->focused(),
        "form starts focused on issuer"
    );
    expect(model.issuer_field()->focused(), "issuer field marked focused");

    // Type through routed TextInput and submit with Enter from a field.
    send_text(model, "Acme");
    expect_eq(
        std::string_view("Acme"),
        model.issuer_field()->text(),
        "text routed to issuer"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kLabelId,
        model.router()->focused(),
        "Tab moves to label field"
    );
    send_text(model, "work");
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kSecretId,
        model.router()->focused(),
        "Tab moves to secret field"
    );
    send_text(model, "JBSWY3DPEHPK3PXP");
    send_key(model, ui::KeyCode::Enter);
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "Enter in form field saves account"
    );
    expect_eq(1u, model.result_count(), "account saved via keyboard");
    expect_eq(
        ui::AppModel::kSearchId,
        model.router()->focused(),
        "list focus returns to search"
    );

    // Tab into row actions; Enter copies, then edits.
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kAddAccountId,
        model.router()->focused(),
        "Tab reaches Add with one row"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::row_action_id(0, ui::AppModel::kRowActionCopy),
        model.router()->focused(),
        "Tab reaches row Copy"
    );
    send_key(model, ui::KeyCode::Enter);
    expect_eq(1u, clipboard.size(), "row Copy activated by Enter");
    if (!clipboard.empty()) {
        expect_eq(
            std::string(model.row(0)->code()),
            clipboard[0],
            "row Copy copied the row code"
        );
    }
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::row_action_id(0, ui::AppModel::kRowActionEdit),
        model.router()->focused(),
        "Tab reaches row Edit"
    );
    send_key(model, ui::KeyCode::Enter);
    expect(
        model.account_view() == ui::AppModel::AccountView::EditAccount,
        "row Edit activated by Enter"
    );
    send_key(model, ui::KeyCode::Escape);
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "Escape cancels edit"
    );
    expect_eq(1u, model.result_count(), "cancel keeps account");

    // Space on row Delete opens confirmation; Enter on confirm deletes.
    model.router()->focus(
        ui::AppModel::row_action_id(0, ui::AppModel::kRowActionDelete)
    );
    send_key(model, ui::KeyCode::Space);
    expect(
        model.account_view() == ui::AppModel::AccountView::DeleteConfirm,
        "Space activates row Delete"
    );
    send_key(model, ui::KeyCode::Tab);
    expect_eq(
        ui::AppModel::kDeleteConfirmId,
        model.router()->focused(),
        "Tab reaches Delete confirm"
    );
    send_key(model, ui::KeyCode::Enter);
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "Delete confirm returns to list"
    );
    expect_eq(0u, model.result_count(), "account deleted via keyboard");

    // Pointer activation works on row buttons, text fields, and buttons.
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");
    model.arrange(1024.0F, 720.0F);
    const ui::Rect copy_bounds = model.row(0)->copy_button()->bounds();
    const ui::Vec2 copy_center{
        copy_bounds.x + copy_bounds.width / 2.0F,
        copy_bounds.y + copy_bounds.height / 2.0F
    };
    ui::InputEvent pointer_down{};
    pointer_down.kind     = ui::InputEvent::Kind::PointerDown;
    pointer_down.position = copy_center;
    model.handle_event(pointer_down);
    ui::InputEvent pointer_up = pointer_down;
    pointer_up.kind           = ui::InputEvent::Kind::PointerUp;
    model.handle_event(pointer_up);
    expect_eq(2u, clipboard.size(), "pointer click activates row Copy");

    model.router()->focus(ui::AppModel::kLockId);
    const ui::Rect search_bounds = model.search_field()->bounds();
    const ui::Vec2 search_center{
        search_bounds.x + search_bounds.width / 2.0F,
        search_bounds.y + search_bounds.height / 2.0F
    };
    pointer_down.position = search_center;
    model.handle_event(pointer_down);
    expect_eq(
        ui::AppModel::kSearchId,
        model.router()->focused(),
        "pointer down focuses search field"
    );
    expect(model.search_field()->focused(), "search field focus synced");

    const ui::Rect add_bounds = model.add_account_button()->bounds();
    const ui::Vec2 add_center{
        add_bounds.x + add_bounds.width / 2.0F,
        add_bounds.y + add_bounds.height / 2.0F
    };
    pointer_down.position = add_center;
    model.handle_event(pointer_down);
    pointer_up.position = add_center;
    model.handle_event(pointer_up);
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "pointer click activates Add account"
    );
    send_key(model, ui::KeyCode::Escape);
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "Escape closes add screen"
    );
}

// --- Feedback, clipboard availability, auto-lock --------------------------

void test_appmodel_feedback_and_auto_lock() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    TestClock vault_clock;
    vault_clock.time = std::chrono::steady_clock::now();
    app::VaultService vault(store, [&vault_clock] { return vault_clock.time; });
    // No clipboard writer injected: copy reports the platform is unavailable.
    ui::AppModel model(vault);
    create_vault(model, "secret pw");
    expect(
        vault.state() == app::VaultState::Unlocked,
        "vault unlocked for feedback test"
    );
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");
    expect_eq(1u, model.result_count(), "account exists for auto-lock");
    const domain::TotpAccount *account = find_in_vault_first(model);
    expect(account != nullptr, "auto-lock account found");
    if (account == nullptr) {
        return;
    }
    const std::string account_id = account->id;

    model.copy_account_code(account_id);
    expect(
        model.feedback_message().find("unavailable") != std::string::npos,
        "copy without clipboard reports unavailable"
    );

    // Typing in search clears transient feedback.
    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "Git");
    expect(model.feedback_message().empty(), "search clears feedback");
    expect_eq(1u, model.result_count(), "search filters to GitHub");
    erase_chars(model, 3);
    expect_eq(1u, model.result_count(), "clearing search restores list");

    // Lock through the lock button clears session state.
    model.router()->focus(ui::AppModel::kLockId);
    send_key(model, ui::KeyCode::Enter);
    expect(vault.state() == app::VaultState::Locked, "lock button locks");
    expect(model.password_field() != nullptr, "unlock screen restored");
    expect(model.search_field() == nullptr, "list screen removed");
    expect(model.result_count() == 0u, "results cleared on lock");
    expect(model.feedback_message().empty(), "feedback cleared on lock");
    expect(model.error_message().empty(), "error cleared on lock");
    expect(!model.check_auto_lock(), "locked vault does not auto-lock again");

    // Unlock again and leave a search and form draft open before auto-lock.
    model.password_field()->insert_text("secret pw");
    model.submit_primary();
    expect(
        vault.state() == app::VaultState::Unlocked,
        "unlock restores session"
    );
    expect_eq(1u, model.result_count(), "account persists across lock");
    expect_eq(1u, model.visible_row_count(), "row visible after unlock");

    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "Git");
    model.open_add_account();
    model.issuer_field()->insert_text("Draft Issuer");
    expect(
        model.account_view() == ui::AppModel::AccountView::AddAccount,
        "form open with draft"
    );

    vault_clock.time += std::chrono::seconds(10);
    expect(!model.check_auto_lock(), "no auto-lock before timeout");
    expect(
        vault.state() == app::VaultState::Unlocked,
        "still unlocked before timeout"
    );
    vault_clock.time += std::chrono::seconds(300);
    expect(model.check_auto_lock(), "auto-lock fires from account form");
    expect(vault.state() == app::VaultState::Locked, "auto-lock locks vault");
    expect(model.password_field() != nullptr, "unlock screen after auto-lock");
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "auto-lock resets account view"
    );
    expect(model.issuer_field() == nullptr, "form widgets torn down");
    expect(model.search_query().empty(), "auto-lock clears search query");
    expect_eq(0u, model.result_count(), "auto-lock clears results");
    expect_eq(0u, model.visible_row_count(), "auto-lock clears rows");
    expect(model.feedback_message().empty(), "auto-lock clears feedback");
    expect(model.error_message().empty(), "auto-lock clears error");

    model.password_field()->insert_text("secret pw");
    model.submit_primary();
    expect(
        vault.state() == app::VaultState::Unlocked,
        "unlock after auto-lock"
    );
    expect_eq(1u, model.result_count(), "account still stored");
    expect_eq(
        std::string_view(""),
        model.search_query(),
        "search starts empty after unlock"
    );
}

// --- Theme rebuild and window sizes ---------------------------------------

void test_appmodel_theme_and_window_fit() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault, ui::ThemeMode::Light);
    create_vault(model);
    expect(model.theme_mode() == ui::ThemeMode::Light, "model starts light");

    // Empty list fits the minimum window.
    const std::string empty_texts = draw_model_texts(model, 640.0F, 480.0F);
    expect(model.root() != nullptr, "empty list root exists");
    if (model.root() != nullptr) {
        const ui::Rect card = model.root()->bounds();
        expect(card.y >= 0.0F, "empty list card not above window");
        expect(card.bottom() <= 480.0F, "empty list card fits min height");
    }
    expect(
        empty_texts.find("No accounts yet.") != std::string::npos,
        "empty hint fits"
    );

    // Three long rows still fit 640x480 and stay within the draw budget.
    add_account_via_ui(
        model,
        "Very Long Issuer Name For Testing",
        "very-long-label@example.com",
        "JBSWY3DPEHPK3PXP"
    );
    add_account_via_ui(
        model,
        "GitHub",
        "alice@example.com",
        "GEZDGNBVGY3TQOJQ"
    );
    add_account_via_ui(model, "GitLab", "bob@example.com", "MFRGGZDFMZTWQ2LK");
    expect_eq(3u, model.visible_row_count(), "three rows on min window");
    std::size_t command_count = 0;
    bool full                 = false;
    const std::string small_texts =
        draw_model_texts(model, 640.0F, 480.0F, &command_count, &full);
    expect(command_count > 0, "list emits draw commands");
    expect(
        command_count < ui::AppModel::kDrawCommandCount,
        "draw list not full"
    );
    expect(!full, "draw list has headroom");
    expect(
        small_texts.find("\xE2\x80\xA6") != std::string::npos,
        "long issuer truncated with ellipsis"
    );
    const std::string code(model.row(0)->code());
    if (code.size() == 6) {
        const std::string formatted = code.substr(0, 3) + " " + code.substr(3);
        expect(
            small_texts.find(formatted) != std::string::npos,
            "min window draws formatted code"
        );
    }
    if (model.root() != nullptr) {
        const ui::Rect card = model.root()->bounds();
        // The card sits below the 56px top bar and still fits the 480px
        // minimum height: collapsed empty labels leave room for all rows and
        // the footer.
        expect(
            card.y >= ui::AppModel::top_bar_height(),
            "three-row card starts below the top bar"
        );
        expect(card.bottom() <= 480.0F, "three-row card fits min height");
        expect(card.x >= 0.0F && card.right() <= 640.0F, "card fits min width");
        expect(
            model.row(2) != nullptr &&
                model.row(2)->bounds().bottom() <= 480.0F,
            "last row stays reachable at min height"
        );
    }

    // 1280x1024 centers the list card and fits.
    model.arrange(1280.0F, 1024.0F);
    if (model.root() != nullptr) {
        const ui::Rect card = model.root()->bounds();
        expect(card.width <= 720.0F, "list card capped at its max width");
        expect(
            card.x + card.width / 2.0F > 639.0F &&
                card.x + card.width / 2.0F < 641.0F,
            "list card centered in large window"
        );
        expect(card.bottom() <= 1024.0F, "list card fits 1024 height");
    }

    // Form and delete screens also fit the minimum window.
    const domain::TotpAccount *first_account = find_in_vault_first(model);
    expect(first_account != nullptr, "account available for delete screen");
    if (first_account == nullptr) {
        return;
    }
    const std::string first_id = first_account->id;
    model.open_add_account();
    model.arrange(640.0F, 480.0F);
    if (model.root() != nullptr) {
        const ui::Rect card = model.root()->bounds();
        expect(card.y >= 0.0F, "form card starts inside min window");
        expect(card.bottom() <= 480.0F, "form card fits 480 height");
    }
    model.cancel_form();
    model.open_delete_account(first_id);
    model.arrange(640.0F, 480.0F);
    if (model.root() != nullptr) {
        const ui::Rect card = model.root()->bounds();
        expect(card.y >= 0.0F, "delete card starts inside min window");
        expect(card.bottom() <= 480.0F, "delete card fits 480 height");
    }
    model.cancel_form();

    // Search state survives a theme rebuild and switching to dark.
    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "Git");
    expect_eq(2u, model.result_count(), "search matches GitHub and GitLab");
    model.set_theme_mode(ui::ThemeMode::Dark);
    expect(
        model.theme_mode() == ui::ThemeMode::Dark,
        "theme mode switches to dark"
    );
    expect_eq(
        ui::theme_for(ui::ThemeMode::Dark).background,
        model.theme().background,
        "dark theme colors applied"
    );
    expect(
        vault.state() == app::VaultState::Unlocked,
        "theme switch keeps vault unlocked"
    );
    expect_eq(
        std::string_view("Git"),
        model.search_query(),
        "search query survives theme rebuild"
    );
    expect(
        model.search_field() != nullptr &&
            model.search_field()->text() == "Git",
        "search field text restored after rebuild"
    );
    expect_eq(2u, model.result_count(), "filtered results survive rebuild");
    expect_eq(2u, model.visible_row_count(), "filtered rows survive rebuild");

    ui::FrameArena arena(std::size_t{96} * 1024);
    model.arrange(1024.0F, 720.0F);
    ui::DrawList list(&arena, ui::AppModel::kDrawCommandCount);
    model.update(0.016, &arena);
    model.draw(&list);
    expect(!list.empty(), "dark screen draws commands");
    if (!list.empty()) {
        expect_eq(
            ui::theme_for(ui::ThemeMode::Dark).background,
            list.commands()[0].color,
            "dark background color drawn"
        );
    }

    // Lock screen obeys the dark theme too.
    model.lock_vault();
    expect(model.password_field() != nullptr, "unlock screen in dark");
    arena.reset();
    model.arrange(640.0F, 480.0F);
    ui::DrawList unlock_list_dark(&arena, ui::AppModel::kDrawCommandCount);
    model.update(0.016, &arena);
    model.draw(&unlock_list_dark);
    expect(!unlock_list_dark.empty(), "dark unlock screen draws");
    if (!unlock_list_dark.empty()) {
        expect_eq(
            ui::theme_for(ui::ThemeMode::Dark).background,
            unlock_list_dark.commands()[0].color,
            "dark unlock background drawn"
        );
    }

    model.password_field()->insert_text("pw");
    model.submit_primary();
    expect(
        vault.state() == app::VaultState::Unlocked,
        "unlock after theme test"
    );
    model.set_theme_mode(ui::ThemeMode::Light);
    expect(
        model.theme_mode() == ui::ThemeMode::Light,
        "theme switches back to light"
    );
    expect_eq(3u, model.result_count(), "all accounts after lock cycle");
}

// --- Backup export / import and auto-lock ----------------------------------

// Records the file-dialog requests the model issues so a test can drive the
// async result back through complete_file_dialog.
struct RecordingDialogLauncher {
    std::vector<std::pair<std::uint64_t, ui::FileDialogKind>> requests;

    ui::AppModel::FileDialogLauncher as_launcher() {
        return [this](std::uint64_t id, ui::FileDialogKind kind) {
            requests.emplace_back(id, kind);
        };
    }
};

ui::FileDialogResult make_dialog_result(
    ui::FileDialogResultKind kind,
    std::string path  = {},
    std::string error = {}
) {
    ui::FileDialogResult result;
    result.kind  = kind;
    result.path  = std::move(path);
    result.error = std::move(error);
    return result;
}

void test_appmodel_backup_export() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model);
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");

    RecordingDialogLauncher launcher;
    model.set_file_dialog_launcher(launcher.as_launcher());

    model.open_backup();
    expect(
        model.account_view() == ui::AppModel::AccountView::Backup,
        "backup menu opens"
    );
    expect(model.backup_export_button() != nullptr, "export button exists");
    expect(model.backup_import_button() != nullptr, "import button exists");

    // Requesting export launches a save dialog.
    model.request_backup_export();
    expect_eq(1u, launcher.requests.size(), "export requests one dialog");
    expect(
        !launcher.requests.empty() &&
            launcher.requests[0].second == ui::FileDialogKind::SaveBackup,
        "export requests a save dialog"
    );
    expect(model.file_dialog_pending(), "dialog is pending");
    expect(
        model.backup_export_button() != nullptr &&
            !model.backup_export_button()->enabled(),
        "export disabled while dialog pending"
    );

    // A stale result for an unknown id is ignored.
    model.complete_file_dialog(
        999999u,
        make_dialog_result(ui::FileDialogResultKind::Selected, "ignored.ausb")
    );
    expect(model.file_dialog_pending(), "unknown id keeps dialog pending");

    // Cancelling is not an error and stays on the backup menu.
    const std::uint64_t export_id = launcher.requests.back().first;
    model.complete_file_dialog(
        export_id,
        make_dialog_result(ui::FileDialogResultKind::Cancelled)
    );
    expect(!model.file_dialog_pending(), "cancel clears pending dialog");
    expect(
        model.account_view() == ui::AppModel::AccountView::Backup,
        "cancel stays on backup menu"
    );
    expect(model.error_message().empty(), "cancel is not an error");
    expect(
        model.backup_export_button() != nullptr &&
            model.backup_export_button()->enabled(),
        "export re-enabled after cancel"
    );

    // A failed dialog shows an inline error.
    model.request_backup_export();
    expect_eq(2u, launcher.requests.size(), "second export requests dialog");
    model.complete_file_dialog(
        launcher.requests.back().first,
        make_dialog_result(
            ui::FileDialogResultKind::Failed,
            {},
            "Platform refused the dialog."
        )
    );
    expect(
        model.error_message().find("Platform refused") != std::string::npos,
        "dialog failure shown inline"
    );
    expect(
        model.account_view() == ui::AppModel::AccountView::Backup,
        "dialog failure stays on backup menu"
    );

    // Selecting a file moves to the password form. Requesting a new dialog
    // clears the previous inline error on its own.
    const fs::path backup_path = dir.path("export.ausb");
    model.request_backup_export();
    model.complete_file_dialog(
        launcher.requests.back().first,
        make_dialog_result(
            ui::FileDialogResultKind::Selected,
            backup_path.string()
        )
    );
    expect(
        model.account_view() == ui::AppModel::AccountView::BackupExport,
        "selected file opens export form"
    );
    expect_eq(
        backup_path.string(),
        model.backup_path(),
        "selected path recorded"
    );
    expect_eq(
        ui::AppModel::kBackupPasswordId,
        model.router()->focused(),
        "export form focuses password"
    );

    // Empty and mismatched passwords are rejected without writing a file.
    model.submit_backup_export();
    expect(!model.error_message().empty(), "empty backup password rejected");
    expect(!fs::exists(backup_path), "no file written on empty password");
    model.backup_password_field()->insert_text("backup-pw");
    model.backup_confirm_field()->insert_text("mismatch");
    model.submit_backup_export();
    expect(
        model.error_message().find("match") != std::string::npos,
        "mismatched backup password rejected"
    );
    expect(!fs::exists(backup_path), "no file written on mismatch");

    // Matching passwords export a readable, encrypted backup.
    replace_text(model.backup_confirm_field(), "backup-pw");
    model.submit_backup_export();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "export returns to list"
    );
    expect(
        model.feedback_message().find("exported") != std::string::npos,
        "export feedback shown"
    );
    expect(fs::exists(backup_path), "backup file written");
    app::BackupService backup(vault);
    auto read_back = backup.read_file(backup_path, "backup-pw");
    expect(read_back.has_value(), "exported backup reads back");
    if (read_back.has_value()) {
        expect_eq(1u, read_back->accounts.size(), "backup holds one account");
        expect_eq(
            std::string_view("GitHub"),
            std::string_view(read_back->accounts[0].issuer),
            "backup issuer preserved"
        );
    }
    // Wrong backup password cannot read it.
    expect(
        !backup.read_file(backup_path, "wrong-pw").has_value(),
        "wrong backup password fails"
    );
}

void test_appmodel_backup_import() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model, "master-pw");
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");

    // Export a known-good backup through the service for import testing.
    const fs::path backup_path = dir.path("import.ausb");
    app::BackupService backup(vault);
    auto exported =
        backup.export_to_file(backup_path, "backup-pw", "backup-pw");
    expect(exported.has_value(), "setup export succeeds");
    expect(fs::exists(backup_path), "setup backup file exists");

    RecordingDialogLauncher launcher;
    model.set_file_dialog_launcher(launcher.as_launcher());

    // Drift the vault so a successful import is observable.
    add_account_via_ui(model, "GitLab", "bob", "MFRGGZDFMZTWQ2LK");
    expect_eq(2u, model.result_count(), "vault drifted to two accounts");

    // Open the import flow and select the backup file.
    model.open_backup();
    model.request_backup_import();
    expect_eq(1u, launcher.requests.size(), "import requests one dialog");
    expect(
        !launcher.requests.empty() &&
            launcher.requests[0].second == ui::FileDialogKind::OpenBackup,
        "import requests an open dialog"
    );
    model.complete_file_dialog(
        launcher.requests.back().first,
        make_dialog_result(
            ui::FileDialogResultKind::Selected,
            backup_path.string()
        )
    );
    expect(
        model.account_view() == ui::AppModel::AccountView::BackupImport,
        "selected file opens import form"
    );

    // A wrong password is rejected and leaves the vault unchanged.
    model.backup_password_field()->insert_text("wrong-pw");
    model.submit_backup_import();
    expect(
        model.account_view() == ui::AppModel::AccountView::BackupImport,
        "wrong password stays on import form"
    );
    expect(!model.error_message().empty(), "wrong password shows error");
    expect_eq(2u, model.result_count(), "wrong password leaves vault intact");
    expect_eq(
        std::string_view("wrong-pw"),
        model.backup_password_field()->text(),
        "wrong password draft preserved"
    );

    // A corrupt file is rejected and leaves the vault unchanged.
    const fs::path corrupt_path = dir.path("corrupt.ausb");
    {
        std::ofstream out(corrupt_path, std::ios::binary);
        out << "not a real backup";
    }
    model.open_backup();
    model.request_backup_import();
    model.complete_file_dialog(
        launcher.requests.back().first,
        make_dialog_result(
            ui::FileDialogResultKind::Selected,
            corrupt_path.string()
        )
    );
    model.backup_password_field()->insert_text("backup-pw");
    model.submit_backup_import();
    expect(
        model.account_view() == ui::AppModel::AccountView::BackupImport,
        "corrupt file stays on import form"
    );
    expect(!model.error_message().empty(), "corrupt file shows error");
    expect_eq(2u, model.result_count(), "corrupt file leaves vault intact");

    // Correct password reaches the replacement confirmation, and cancelling
    // leaves the vault unchanged.
    model.open_backup();
    model.request_backup_import();
    model.complete_file_dialog(
        launcher.requests.back().first,
        make_dialog_result(
            ui::FileDialogResultKind::Selected,
            backup_path.string()
        )
    );
    model.backup_password_field()->insert_text("backup-pw");
    model.submit_backup_import();
    expect(
        model.account_view() == ui::AppModel::AccountView::BackupImportConfirm,
        "correct password reaches confirmation"
    );
    expect_eq(
        ui::AppModel::kImportCancelId,
        model.router()->focused(),
        "confirmation focuses cancel by default"
    );
    model.cancel_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::Backup,
        "cancel confirmation returns to backup menu"
    );
    expect_eq(2u, model.result_count(), "cancel confirmation keeps vault");

    // Confirming replaces the vault with the backup contents.
    model.request_backup_import();
    model.complete_file_dialog(
        launcher.requests.back().first,
        make_dialog_result(
            ui::FileDialogResultKind::Selected,
            backup_path.string()
        )
    );
    model.backup_password_field()->insert_text("backup-pw");
    model.submit_backup_import();
    expect(
        model.account_view() == ui::AppModel::AccountView::BackupImportConfirm,
        "second import reaches confirmation"
    );
    model.confirm_backup_import();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "confirmed import returns to list"
    );
    expect(
        model.feedback_message().find("imported") != std::string::npos,
        "import feedback shown"
    );
    expect_eq(
        1u,
        model.result_count(),
        "import replaced vault with one account"
    );
    const domain::VaultData *imported = model.vault().data();
    expect(
        imported != nullptr && imported->accounts.size() == 1u,
        "imported vault holds one account"
    );
    if (imported != nullptr && imported->accounts.size() == 1u) {
        expect_eq(
            std::string_view("GitHub"),
            std::string_view(imported->accounts[0].issuer),
            "imported account is the backed-up GitHub"
        );
    }
}

void test_appmodel_backup_dialog_stale_result() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model);

    RecordingDialogLauncher launcher;
    model.set_file_dialog_launcher(launcher.as_launcher());

    model.open_backup();
    model.request_backup_export();
    expect_eq(1u, launcher.requests.size(), "dialog requested");
    const std::uint64_t request_id = launcher.requests.back().first;

    // Leaving the backup flow before the dialog answers must invalidate the
    // pending request so a late result cannot reopen the export form.
    model.cancel_form();
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "cancel returns to list"
    );
    model.complete_file_dialog(
        request_id,
        make_dialog_result(
            ui::FileDialogResultKind::Selected,
            dir.path("late.ausb").string()
        )
    );
    expect(
        model.account_view() == ui::AppModel::AccountView::List,
        "stale dialog result ignored after leaving flow"
    );
    expect(model.backup_path().empty(), "stale result does not record a path");
}

void test_appmodel_auto_lock_settings() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    TestClock vault_clock;
    vault_clock.time = std::chrono::steady_clock::now();
    app::VaultService vault(store, [&vault_clock] { return vault_clock.time; });
    ui::AppModel model(vault);
    create_vault(model);

    model.open_auto_lock_settings();
    expect(
        model.account_view() == ui::AppModel::AccountView::AutoLockSettings,
        "auto-lock settings open"
    );
    expect(model.auto_lock_back_button() != nullptr, "back button exists");

    const domain::VaultData *data = vault.data();
    expect(data != nullptr, "vault data available");
    if (data == nullptr) {
        return;
    }
    expect_eq(
        domain::kDefaultAutoLockSeconds,
        data->settings.auto_lock_seconds,
        "default auto-lock is 300s"
    );

    // Applying a preset commits the new value.
    model.apply_auto_lock_preset(60);
    expect_eq(60u, vault.data()->settings.auto_lock_seconds, "60s committed");
    model.apply_auto_lock_preset(0);
    expect_eq(0u, vault.data()->settings.auto_lock_seconds, "Never committed");

    // The committed setting drives auto-lock behaviour.
    model.apply_auto_lock_preset(60);
    expect_eq(
        60u,
        vault.data()->settings.auto_lock_seconds,
        "60s re-committed"
    );
    vault_clock.time += std::chrono::seconds(59);
    expect(!model.check_auto_lock(), "no lock before 60s idle");
    vault_clock.time += std::chrono::seconds(2);
    expect(model.check_auto_lock(), "locks after 60s idle");
    expect(
        vault.state() == app::VaultState::Locked,
        "vault locked by auto-lock"
    );

    // The setting persists across lock/unlock.
    model.password_field()->insert_text("pw");
    model.submit_primary();
    expect(
        vault.state() == app::VaultState::Unlocked,
        "unlock after auto-lock settings test"
    );
    expect_eq(
        60u,
        vault.data()->settings.auto_lock_seconds,
        "auto-lock setting persisted"
    );
}

void test_appmodel_theme_toggle() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault, ui::ThemeMode::Light);
    create_vault(model);
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");
    add_account_via_ui(model, "GitLab", "bob", "MFRGGZDFMZTWQ2LK");

    model.router()->focus(ui::AppModel::kSearchId);
    send_text(model, "Git");
    expect_eq(2u, model.result_count(), "search before toggle");
    expect(model.theme_button() != nullptr, "theme button exists");
    // The top-bar theme control is an icon button showing the mode a press
    // switches to: dark_mode while light.
    expect(model.theme_button()->has_icon(), "theme button shows an icon");
    expect_eq(
        vars::MaterialId::kIconDarkMode,
        model.theme_button()->icon(),
        "light theme offers Dark"
    );

    model.toggle_theme();
    expect(
        model.theme_mode() == ui::ThemeMode::Dark,
        "toggle switches to dark"
    );
    expect_eq(
        ui::theme_for(ui::ThemeMode::Dark).background,
        model.theme().background,
        "dark theme applied"
    );
    expect_eq(
        vars::MaterialId::kIconLightMode,
        model.theme_button()->icon(),
        "dark theme offers Light"
    );
    expect_eq(
        std::string_view("Git"),
        model.search_query(),
        "search query survives toggle"
    );
    expect_eq(2u, model.result_count(), "results survive toggle");
    expect_eq(2u, model.visible_row_count(), "rows survive toggle");

    model.toggle_theme();
    expect(
        model.theme_mode() == ui::ThemeMode::Light,
        "toggle switches back to light"
    );
    expect_eq(
        vars::MaterialId::kIconDarkMode,
        model.theme_button()->icon(),
        "light theme offers Dark again"
    );
}

void test_appmodel_backup_and_settings_window_fit() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault);
    create_vault(model, "distinctive-vault-secret");
    add_account_via_ui(model, "GitHub", "alice", "JBSWY3DPEHPK3PXP");

    struct ScreenCheck {
        ui::AppModel::AccountView view;
        const char *name;
    };
    const ScreenCheck screens[] = {
        {ui::AppModel::AccountView::Backup, "backup menu"},
        {ui::AppModel::AccountView::AutoLockSettings, "auto-lock settings"},
    };
    for (const ScreenCheck &screen : screens) {
        switch (screen.view) {
        case ui::AppModel::AccountView::Backup: model.open_backup(); break;
        case ui::AppModel::AccountView::AutoLockSettings:
            model.open_auto_lock_settings();
            break;
        default: break;
        }
        model.arrange(640.0F, 480.0F);
        expect(model.root() != nullptr, "screen root exists");
        if (model.root() != nullptr) {
            const ui::Rect card = model.root()->bounds();
            expect(card.y >= 0.0F, "card not above min window");
            expect(card.bottom() <= 480.0F, "card fits min height");
            expect(
                card.x >= 0.0F && card.right() <= 640.0F,
                "card fits min width"
            );
        }
        std::size_t command_count = 0;
        bool full                 = false;
        draw_model_texts(model, 640.0F, 480.0F, &command_count, &full);
        expect(
            command_count < ui::AppModel::kDrawCommandCount,
            "draw budget ok"
        );
        expect(!full, "draw list has headroom");
        model.arrange(1280.0F, 1024.0F);
        if (model.root() != nullptr) {
            const ui::Rect card = model.root()->bounds();
            expect(card.bottom() <= 1024.0F, "card fits large height");
        }
        model.cancel_form();
    }

    // The export form fits once a file is selected.
    RecordingDialogLauncher launcher;
    model.set_file_dialog_launcher(launcher.as_launcher());
    model.open_backup();
    model.request_backup_export();
    model.complete_file_dialog(
        launcher.requests.back().first,
        make_dialog_result(
            ui::FileDialogResultKind::Selected,
            dir.path("fit.ausb").string()
        )
    );
    model.arrange(640.0F, 480.0F);
    expect(model.root() != nullptr, "export form root exists");
    if (model.root() != nullptr) {
        const ui::Rect card = model.root()->bounds();
        expect(card.y >= 0.0F, "export card not above min window");
        expect(card.bottom() <= 480.0F, "export card fits min height");
    }
    // Type a backup password, then confirm neither it nor the vault password
    // ever reaches the draw list (the field masks its value).
    model.backup_password_field()->insert_text("backup-secret");
    const std::string texts = draw_model_texts(model, 640.0F, 480.0F);
    expect(
        texts.find("backup-secret") == std::string::npos,
        "backup password masked in draw text"
    );
    expect(
        texts.find("distinctive-vault-secret") == std::string::npos,
        "vault password never drawn"
    );
    expect(
        texts.find("JBSWY3DPEHPK3PXP") == std::string::npos,
        "TOTP secret never drawn"
    );
}

} // namespace

void test_appmodel_top_bar() {
    TempDir dir;
    app::FileVaultStore store(dir.path("vault.aus"));
    app::VaultService vault(store);
    ui::AppModel model(vault, ui::ThemeMode::Light);

    // The host handler records the window commands the model requests.
    std::vector<ui::WindowControlCommand> commands;
    model.set_window_control_handler([&commands](
                                         ui::WindowControlCommand command
                                     ) { commands.push_back(command); });

    // The top bar is always present and carries the fixed prototype height.
    expect_eq(56.0F, ui::AppModel::top_bar_height(), "top bar height is 56px");
    model.arrange(1024.0F, 720.0F);
    expect(
        model.theme_button() != nullptr,
        "theme control on the creation screen"
    );
    expect(
        model.lock_button() != nullptr,
        "lock control on the creation screen"
    );
    expect(
        !model.lock_button()->enabled(),
        "lock disabled while the vault does not exist"
    );
    const ui::Skin &lock_normal =
        model.lock_button()->skins().resolve(ui::VisualState::Normal);
    const ui::Skin &lock_disabled =
        model.lock_button()->skins().resolve(ui::VisualState::Disabled);
    expect(
        lock_disabled.foreground != lock_normal.foreground,
        "disabled lock icon is visibly muted"
    );
    expect(
        lock_disabled.background.alpha == 0,
        "disabled lock keeps the transparent icon-button background"
    );
    expect(model.minimize_button() != nullptr, "minimize control present");
    expect(model.close_button() != nullptr, "close control present");

    // The theme toggle works through the top bar control.
    model.router()->focus(ui::AppModel::kThemeId);
    send_key(model, ui::KeyCode::Space);
    expect(
        model.theme_mode() == ui::ThemeMode::Dark,
        "top bar toggles the theme"
    );
    model.arrange(1024.0F, 720.0F);

    // is_top_bar_control marks the four controls and nothing else.
    const ui::Rect theme = model.theme_button()->bounds();
    const ui::Rect close = model.close_button()->bounds();
    expect(
        model.is_top_bar_control(
            ui::Vec2{
                theme.x + theme.width / 2.0F,
                theme.y + theme.height / 2.0F
            }
        ),
        "theme control is a control point"
    );
    expect(
        model.is_top_bar_control(
            ui::Vec2{
                close.x + close.width / 2.0F,
                close.y + close.height / 2.0F
            }
        ),
        "close control is a control point"
    );
    expect(
        !model.is_top_bar_control(ui::Vec2{500.0F, 28.0F}),
        "mid top bar is draggable, not a control"
    );
    expect(
        !model.is_top_bar_control(ui::Vec2{512.0F, 400.0F}),
        "content area is not a control"
    );

    // Minimize and close route to the host handler as window commands.
    const ui::Rect minimize = model.minimize_button()->bounds();
    const ui::Vec2 minimize_center{
        minimize.x + minimize.width / 2.0F,
        minimize.y + minimize.height / 2.0F
    };
    send_pointer(model, minimize_center, ui::InputEvent::Kind::PointerDown);
    send_pointer(model, minimize_center, ui::InputEvent::Kind::PointerUp);
    expect_eq(1u, commands.size(), "minimize click records one command");
    expect(
        !commands.empty() && commands[0] == ui::WindowControlCommand::Minimize,
        "minimize click routes Minimize"
    );

    const ui::Vec2 close_center{
        close.x + close.width / 2.0F,
        close.y + close.height / 2.0F
    };
    send_pointer(model, close_center, ui::InputEvent::Kind::PointerDown);
    send_pointer(model, close_center, ui::InputEvent::Kind::PointerUp);
    expect_eq(2u, commands.size(), "close click records another command");
    expect(
        commands.size() == 2 && commands[1] == ui::WindowControlCommand::Close,
        "close click routes Close"
    );

    // The list screen keeps the top bar and enables the lock control.
    create_vault(model);
    model.arrange(1024.0F, 720.0F);
    expect(
        model.lock_button() != nullptr && model.lock_button()->enabled(),
        "lock enabled when unlocked"
    );
    expect(
        model.theme_button() != nullptr,
        "top bar persists on the list screen"
    );

    // Locking disables the lock control again on the unlock screen.
    model.lock_vault();
    model.arrange(1024.0F, 720.0F);
    expect(vault.state() == app::VaultState::Locked, "lock locks the vault");
    expect(
        model.lock_button() != nullptr && !model.lock_button()->enabled(),
        "lock disabled on the unlock screen"
    );
}

int main() {
    try {
        test_theme_colors();
        test_palette_tokens_parse();
        test_theme_contrast();
        test_text_field_editing();
        test_text_field_draw();
        test_text_field_selection();
        test_appmodel_create_validation();
        test_appmodel_create_and_lock_unlock();
        test_appmodel_text_routing();
        test_appmodel_text_selection_routing();
        test_appmodel_clipboard_editing();
        test_appmodel_clipboard_write_failure();
        test_appmodel_text_composition();
        test_appmodel_caret_overlay_and_pointer();
        test_appmodel_auto_lock();
        test_appmodel_draw_emits_screen();
        test_appmodel_account_list_and_crud();
        test_appmodel_totp_rollover();
        test_appmodel_account_form_validation();
        test_appmodel_keyboard_and_pointer_navigation();
        test_appmodel_feedback_and_auto_lock();
        test_appmodel_theme_and_window_fit();
        test_appmodel_backup_export();
        test_appmodel_backup_import();
        test_appmodel_backup_dialog_stale_result();
        test_appmodel_auto_lock_settings();
        test_appmodel_theme_toggle();
        test_appmodel_backup_and_settings_window_fit();
        test_appmodel_top_bar();
    } catch (const std::exception &error) {
        std::fprintf(stderr, "EXCEPTION: %s\n", error.what());
        return 1;
    } catch (...) {
        std::fprintf(stderr, "EXCEPTION: unknown\n");
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}