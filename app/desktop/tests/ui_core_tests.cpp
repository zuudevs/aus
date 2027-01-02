// Tests for the SDL-independent UI foundation: widget contract, interaction
// states and skins, arenas, draw list + batching, the input router, and the
// bounded text cache. This target links aus_desktop_ui but includes only the
// renderer-independent headers, so it also guards against SDL leaking into the
// widget layer.

#include <aus/desktop/ui/arenas.hpp>
#include <aus/desktop/ui/color.hpp>
#include <aus/desktop/ui/draw_list.hpp>
#include <aus/desktop/ui/event_loop_measurement.hpp>
#include <aus/desktop/ui/geometry.hpp>
#include <aus/desktop/ui/input.hpp>
#include <aus/desktop/ui/loop_scheduler.hpp>
#include <aus/desktop/ui/resources.hpp>
#include <aus/desktop/ui/skins.hpp>
#include <aus/desktop/ui/theme.hpp>
#include <aus/desktop/ui/widget.hpp>
#include <aus/desktop/ui/widgets.hpp>

#include <cstdio>
#include <sstream>
#include <string>
#include <string_view>

// The tests build events and contexts with partial designated initializers for
// readability, relying on the members' default values for the rest.
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#endif

namespace ui = aus::desktop::ui;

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

constexpr ui::Color kRed{255, 0, 0, 255};
constexpr ui::Color kGreen{0, 255, 0, 255};
constexpr ui::Color kBlue{0, 0, 255, 255};

// --- Color parsing --------------------------------------------------------

void test_color_parsing() {
    // The parser is usable in constant expressions (design tokens are static).
    static_assert(ui::parse_hex_color("#005C55").has_value());
    static_assert(
        ui::parse_hex_color("#005C55") == ui::Color{0x00, 0x5C, 0x55, 255}
    );
    static_assert(!ui::parse_hex_color("#GGGGGG").has_value());

    struct ValidCase {
        std::string_view text;
        ui::Color expected;
    };
    constexpr ValidCase kValidCases[] = {
        {"#005C55", {0x00, 0x5C, 0x55, 255}},
        {"005C55", {0x00, 0x5C, 0x55, 255}},
        {"#005C5580", {0x00, 0x5C, 0x55, 0x80}},
        {"005C5580", {0x00, 0x5C, 0x55, 0x80}},
        {"#aBcDeF", {0xAB, 0xCD, 0xEF, 255}},
        {"AbCdEf12", {0xAB, 0xCD, 0xEF, 0x12}},
        {"#FFFFFF", {255, 255, 255, 255}},
        {"#00000000", {0, 0, 0, 0}},
    };
    for (const ValidCase &entry : kValidCases) {
        const auto parsed = ui::parse_hex_color(entry.text);
        expect(parsed.has_value(), "valid hex color parses");
        if (parsed.has_value()) {
            expect_eq(entry.expected, *parsed, "parsed hex color matches");
        }
    }

    constexpr std::string_view kInvalidCases[] = {
        "",
        "#",
        "#FFF",
        "FFF",
        "#FF000",
        "FF000",
        "FF00001",
        "#FF00001",
        "##FF0000",
        "xFF0000",
        "#GG0000",
        "#FF00G0",
        " #FF0000",
        "#FF0000 ",
        std::string_view(
            "#FF\0"
            "000",
            7
        ),
    };
    for (const std::string_view text : kInvalidCases) {
        expect(
            !ui::parse_hex_color(text).has_value(),
            "malformed hex color rejected"
        );
    }
}

// --- InteractionFlags -----------------------------------------------------

void test_interaction_flags() {
    ui::InteractionFlags flags;
    expect(!flags.has(ui::InteractionFlag::Hoverable), "empty flags empty");

    flags.set(ui::InteractionFlag::Hoverable);
    flags.set(ui::InteractionFlag::Pressable);
    expect(flags.has(ui::InteractionFlag::Hoverable), "hoverable set");
    expect(flags.has(ui::InteractionFlag::Pressable), "pressable set");
    expect(!flags.has(ui::InteractionFlag::Draggable), "draggable not set");

    flags.set(ui::InteractionFlag::Pressable, false);
    expect(!flags.has(ui::InteractionFlag::Pressable), "pressable cleared");
    expect(flags.has(ui::InteractionFlag::Hoverable), "hoverable retained");

    const auto combined =
        flags | ui::InteractionFlag::Focusable | ui::InteractionFlag::Draggable;
    expect(combined.has(ui::InteractionFlag::Focusable), "or adds focusable");
    expect(combined.has(ui::InteractionFlag::Draggable), "or adds draggable");
    expect(combined.has(ui::InteractionFlag::Hoverable), "or keeps hoverable");

    const auto masked =
        combined & ui::InteractionFlags{ui::InteractionFlag::Focusable} |
        ui::InteractionFlag::Hoverable;
    expect(masked.has(ui::InteractionFlag::Focusable), "mask keeps focusable");
    expect(!masked.has(ui::InteractionFlag::Draggable), "mask drops draggable");
}

// --- StateSkins and FocusRing --------------------------------------------

void test_state_skins() {
    ui::StateSkins<ui::VisualState> skins;

    ui::Skin normal;
    normal.background = kRed;
    ui::Skin hovered;
    hovered.background = kGreen;
    skins.set(ui::VisualState::Normal, normal);
    skins.set(ui::VisualState::Hovered, hovered);

    expect_eq(
        kRed,
        skins.resolve(ui::VisualState::Normal).background,
        "normal skin resolves"
    );
    expect_eq(
        kGreen,
        skins.resolve(ui::VisualState::Hovered).background,
        "hovered skin resolves"
    );
    // Unset states keep the default-constructed skin (transparent).
    expect(
        skins.resolve(ui::VisualState::Pressed).background.alpha == 0,
        "unset state is transparent"
    );
    // The Count sentinel sits past the table, so lookups fall back to the
    // default state instead of reading out of bounds.
    expect_eq(
        kRed,
        skins.resolve(ui::VisualState::Count).background,
        "past-the-end state falls back to default"
    );
    expect_eq(skins.size(), 5u, "skin table sized by Count");

    // Setting a past-the-end state is ignored, not out-of-bounds.
    skins.set(ui::VisualState::Count, hovered);
    expect_eq(
        kRed,
        skins.resolve(ui::VisualState::Normal).background,
        "past-the-end set ignored"
    );
}

void test_focus_ring() {
    ui::FocusRing ring;
    ring.color   = kBlue;
    ring.width   = 2.0F;
    ring.padding = 3.0F;

    const ui::Rect bounds{10.0F, 20.0F, 100.0F, 50.0F};
    const ui::Rect overlay = ring.overlay_rect(bounds);
    expect_eq(7.0F, overlay.x, "focus ring x expands by padding");
    expect_eq(17.0F, overlay.y, "focus ring y expands by padding");
    expect_eq(106.0F, overlay.width, "focus ring width expands by 2*padding");
    expect_eq(56.0F, overlay.height, "focus ring height expands by 2*padding");

    ring.width              = 0.0F;
    const ui::Rect disabled = ring.overlay_rect(bounds);
    expect(
        disabled.width == 0.0F && disabled.height == 0.0F,
        "zero-width focus ring draws nothing"
    );
}

// --- Arenas ---------------------------------------------------------------

void test_arena_allocate_and_reset() {
    ui::BumpArena arena(64);
    expect_eq(0u, arena.used(), "fresh arena empty");
    expect_eq(64u, arena.capacity(), "arena capacity");

    void *first = arena.allocate(16, alignof(double));
    expect(first != nullptr, "first allocate succeeds");
    expect_eq(16u, arena.used(), "used after first allocate");

    void *second = arena.allocate(16, alignof(double));
    expect(second != nullptr, "second allocate succeeds");
    expect(first != second, "allocations are distinct");

    // 64 - 32 = 32 bytes remain; a 48-byte request must fail without moving the
    // offset.
    void *overflow = arena.allocate(48, alignof(double));
    expect(overflow == nullptr, "overflow allocate returns nullptr");
    expect_eq(32u, arena.used(), "failed allocate does not advance offset");

    arena.reset();
    expect(arena.empty(), "reset empties arena");
    void *reused = arena.allocate(16, alignof(double));
    expect(reused == first, "reset reuses the same memory");
}

void test_arena_make_widget() {
    ui::ScreenArena arena(4096);
    ui::InteractiveWidget *widget = arena.make<ui::InteractiveWidget>();
    expect(widget != nullptr, "make<InteractiveWidget> succeeds");
    if (widget == nullptr) {
        return;
    }
    widget->set_id(7);
    widget->set_flag(ui::InteractionFlag::Pressable);
    widget->set_preferred_size({120.0F, 40.0F});
    expect_eq(7u, widget->id(), "widget id stored");
    expect(widget->has_flag(ui::InteractionFlag::Pressable), "flag stored");

    // Rebuilding the screen resets the arena; the widget is gone and a new one
    // can be constructed in the same memory.
    arena.reset();
    ui::InteractiveWidget *rebuilt = arena.make<ui::InteractiveWidget>();
    expect(rebuilt != nullptr, "rebuild after reset succeeds");
    expect_eq(0u, rebuilt->id(), "rebuilt widget starts fresh");
}

void test_arena_lifetimes() {
    ui::ResourceArena resources(1024);
    ui::ScreenArena screen(4096);
    ui::FrameArena frame(2048);

    // ResourceArena survives screen and frame churn.
    expect(resources.allocate(32) != nullptr, "resource allocate");
    expect(screen.allocate(64) != nullptr, "screen allocate");
    expect(frame.allocate(16) != nullptr, "frame allocate");

    frame.reset();
    expect(frame.empty(), "frame arena resets per frame");
    screen.reset();
    expect(screen.empty(), "screen arena resets on rebuild");
    expect_eq(32u, resources.used(), "resource arena persists");
}

// --- DrawList and DrawBatcher --------------------------------------------

void test_draw_list_emission() {
    ui::FrameArena arena(8192);
    ui::DrawList list(&arena, 3);

    expect(list.add_solid_rect({0, 0, 10, 10}, kRed, 4.0F), "rect added");
    expect(
        list.add_icon({0, 0, 24, 24}, vars::MaterialId::kIconAdd, kGreen),
        "icon added"
    );
    expect(
        list.add_text({0, 0, 40, 16}, vars::TextStyleId::kBodyMd, "Hi", kBlue),
        "text added"
    );
    expect_eq(3u, list.size(), "three commands emitted");

    const auto commands = list.commands();
    expect_eq(ui::DrawCommandKind::SolidRect, commands[0].kind, "rect kind");
    expect_eq(ui::DrawCommandKind::Icon, commands[1].kind, "icon kind");
    expect_eq(ui::DrawCommandKind::Text, commands[2].kind, "text kind");
    expect_eq(4.0F, commands[0].corner_radius, "corner radius stored");
    expect_eq(
        vars::MaterialId::kIconAdd,
        commands[1].material,
        "material stored"
    );
    expect_eq(std::string_view("Hi"), commands[2].text, "text stored");

    // The list is full; further commands are dropped, not overflowed.
    expect(!list.add_solid_rect({0, 0, 1, 1}, kRed), "full list drops command");
    expect_eq(3u, list.size(), "size unchanged after drop");

    list.reset();
    expect(list.empty(), "reset clears commands");
    expect(list.add_solid_rect({0, 0, 1, 1}, kRed), "space freed after reset");
}

void test_draw_batcher() {
    ui::FrameArena arena(8192);
    ui::DrawList list(&arena, 16);

    list.add_solid_rect({0, 0, 10, 10}, kRed, 0.0F);
    list.add_solid_rect({0, 0, 10, 10}, kRed, 0.0F); // same state: batches
    list.add_solid_rect({0, 0, 10, 10}, kRed, 5.0F); // different radius: new
    list.add_icon({0, 0, 8, 8}, vars::MaterialId::kIconClose, kGreen);
    list.add_icon({0, 0, 8, 8}, vars::MaterialId::kIconClose, kGreen); // same

    ui::DrawBatcher batcher(&arena);
    const auto batches = batcher.batch(list);
    expect_eq(3u, batches.size(), "three batches");

    expect_eq(2u, batches[0].commands.size(), "first batch groups two rects");
    expect_eq(kRed, batches[0].color, "first batch color");
    expect_eq(0.0F, batches[0].corner_radius, "first batch radius");
    expect_eq(1u, batches[1].commands.size(), "second batch is one rect");
    expect_eq(5.0F, batches[1].corner_radius, "second batch radius differs");
    expect_eq(2u, batches[2].commands.size(), "third batch groups two icons");
    expect_eq(
        vars::MaterialId::kIconClose,
        batches[2].material,
        "third batch material"
    );

    // Batched commands still reference the original geometry.
    expect_eq(10.0F, batches[0].commands[0].dest.width, "batch keeps geometry");
}

// --- Widget tree ----------------------------------------------------------

void test_container_layout_and_draw() {
    ui::ScreenArena arena(8192);

    ui::Container *root      = arena.make<ui::Container>();
    ui::StaticWidget *first  = arena.make<ui::StaticWidget>();
    ui::StaticWidget *second = arena.make<ui::StaticWidget>();
    expect(
        root != nullptr && first != nullptr && second != nullptr,
        "widgets allocated"
    );
    if (root == nullptr || first == nullptr || second == nullptr) {
        return;
    }

    first->set_preferred_size({100.0F, 30.0F});
    first->set_background(kRed);
    second->set_preferred_size({100.0F, 20.0F});
    root->add_child(first);
    root->add_child(second);
    expect_eq(2u, root->child_count(), "container holds two children");

    const ui::Vec2 measured = root->measure({-1.0F, -1.0F});
    expect_eq(100.0F, measured.x, "container width is widest child");
    expect_eq(50.0F, measured.y, "container height stacks children");

    root->arrange({0.0F, 0.0F, 100.0F, 50.0F});
    expect_eq(30.0F, first->bounds().height, "first child height");
    expect_eq(0.0F, first->bounds().y, "first child at top");
    expect_eq(30.0F, second->bounds().y, "second child below first");
    expect_eq(20.0F, second->bounds().height, "second child height");

    ui::FrameArena frame(4096);
    ui::DrawList list(&frame, 8);
    root->draw(ui::DrawContext{.draw_list = &list});
    // Only the first child has a visible background.
    expect_eq(1u, list.size(), "container draws child backgrounds");
}

void test_container_collapses_zero_height_children() {
    ui::ScreenArena arena(8192);

    ui::Container *root      = arena.make<ui::Container>();
    ui::StaticWidget *header = arena.make<ui::StaticWidget>();
    ui::StaticWidget *empty  = arena.make<ui::StaticWidget>();
    ui::StaticWidget *footer = arena.make<ui::StaticWidget>();
    expect(
        root != nullptr && header != nullptr && empty != nullptr &&
            footer != nullptr,
        "collapse widgets allocated"
    );
    if (root == nullptr || header == nullptr || empty == nullptr ||
        footer == nullptr) {
        return;
    }

    header->set_preferred_size({100.0F, 20.0F});
    empty->set_preferred_size({100.0F, 0.0F});
    footer->set_preferred_size({100.0F, 20.0F});
    root->set_padding(10.0F);
    root->set_gap(8.0F);
    root->add_child(header);
    root->add_child(empty);
    root->add_child(footer);

    // Two visible 20px children plus one 8px gap and 10px padding on both
    // sides; the zero-height child must not add another gap.
    const ui::Vec2 measured = root->measure({-1.0F, -1.0F});
    expect_eq(68.0F, measured.y, "zero-height child reserves no gap");
    root->arrange({0.0F, 0.0F, 100.0F, 68.0F});
    expect_eq(10.0F, header->bounds().y, "first visible child after padding");
    expect_eq(30.0F, empty->bounds().y, "zero-height child stays collapsed");
    expect_eq(0.0F, empty->bounds().height, "zero-height child keeps height 0");
    expect_eq(
        38.0F,
        footer->bounds().y,
        "next visible child skips no extra gap"
    );
}

void test_interactive_widget_skin_draw() {
    ui::ScreenArena arena(4096);
    ui::InteractiveWidget *widget = arena.make<ui::InteractiveWidget>();
    expect(widget != nullptr, "interactive widget allocated");
    if (widget == nullptr) {
        return;
    }

    ui::Skin hovered;
    hovered.background    = kGreen;
    hovered.corner_radius = 8.0F;
    widget->skins().set(ui::VisualState::Hovered, hovered);
    widget->set_state(ui::VisualState::Hovered);
    widget->arrange({0.0F, 0.0F, 80.0F, 32.0F});

    ui::FrameArena frame(4096);
    ui::DrawList list(&frame, 4);
    widget->draw(ui::DrawContext{.draw_list = &list});
    expect_eq(1u, list.size(), "widget draws its skin");
    if (list.size() == 1) {
        const ui::DrawCommand &command = list.commands()[0];
        expect_eq(kGreen, command.color, "hovered skin color drawn");
        expect_eq(8.0F, command.corner_radius, "hovered corner radius drawn");
    }

    // A disabled widget draws the Disabled skin even if state says otherwise.
    widget->set_enabled(false);
    list.reset();
    widget->draw(ui::DrawContext{.draw_list = &list});
    expect_eq(
        0u,
        list.size(),
        "disabled widget with no disabled skin draws "
        "nothing"
    );
}

// --- InputRouter ----------------------------------------------------------

ui::InteractiveWidget *make_button(
    ui::ScreenArena &arena,
    ui::WidgetId id,
    ui::Rect bounds,
    ui::InteractionFlags flags
) {
    ui::InteractiveWidget *widget = arena.make<ui::InteractiveWidget>();
    if (widget == nullptr) {
        return nullptr;
    }
    widget->set_id(id);
    widget->set_flags(flags);
    widget->set_preferred_size({bounds.width, bounds.height});
    widget->arrange(bounds);
    return widget;
}

void test_input_hover_press_activate() {
    ui::ScreenArena arena(8192);
    // Not Focusable here so a press emits only Pressed/Activated; focus and Tab
    // are covered by test_input_focus_and_tab.
    ui::InteractiveWidget *button = make_button(
        arena,
        1,
        {0, 0, 100, 50},
        ui::InteractionFlag::Hoverable | ui::InteractionFlag::Pressable
    );
    expect(button != nullptr, "button allocated");
    if (button == nullptr) {
        return;
    }

    ui::InputRouter router(button);

    router.handle(
        {.kind = ui::InputEvent::Kind::PointerMove, .position = {50, 25}}
    );
    expect_eq(1u, router.hovered(), "hover resolves to button");
    expect_eq(ui::VisualState::Hovered, button->state(), "hover state");

    router.handle(
        {.kind = ui::InputEvent::Kind::PointerDown, .position = {50, 25}}
    );
    expect_eq(1u, router.captured(), "press captures pointer");
    expect_eq(ui::VisualState::Pressed, button->state(), "pressed state");

    router.handle(
        {.kind = ui::InputEvent::Kind::PointerUp, .position = {50, 25}}
    );
    expect_eq(ui::kNoWidget, router.captured(), "release clears capture");
    expect_eq(
        ui::VisualState::Hovered,
        button->state(),
        "still hovered after release"
    );

    // Pressed then Activated were emitted, in order.
    ui::UiAction action{};
    expect(router.commands().pop(action), "first action popped");
    expect_eq(ui::UiActionKind::Pressed, action.kind, "Pressed emitted");
    expect_eq(1u, action.widget, "Pressed carries widget id");
    expect(router.commands().pop(action), "second action popped");
    expect_eq(ui::UiActionKind::Activated, action.kind, "Activated emitted");
    expect(router.commands().empty(), "queue drained");

    // Moving off the widget clears hover.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerMove, .position = {500, 500}}
    );
    expect_eq(ui::kNoWidget, router.hovered(), "hover cleared off-widget");
    expect_eq(ui::VisualState::Normal, button->state(), "normal off-widget");
}

void test_input_drag() {
    ui::ScreenArena arena(8192);
    ui::InteractiveWidget *handle = make_button(
        arena,
        2,
        {0, 0, 100, 50},
        ui::InteractionFlag::Pressable | ui::InteractionFlag::Draggable
    );
    expect(handle != nullptr, "drag handle allocated");
    if (handle == nullptr) {
        return;
    }

    ui::InputRouter router(handle);
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerDown, .position = {10, 25}}
    );
    expect_eq(ui::VisualState::Pressed, handle->state(), "pressed before drag");

    ui::UiAction action{};
    expect(router.commands().pop(action), "pressed action popped");
    expect_eq(ui::UiActionKind::Pressed, action.kind, "Pressed emitted");

    router.handle(
        {.kind = ui::InputEvent::Kind::PointerMove, .position = {60, 25}}
    );
    expect_eq(ui::VisualState::Dragging, handle->state(), "dragging state");
    expect(router.commands().pop(action), "drag action popped");
    expect_eq(ui::UiActionKind::Dragged, action.kind, "Dragged emitted");
    expect_eq(60.0F, action.position.x, "Dragged carries position");

    // Releasing after a drag does not count as a click.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerUp, .position = {60, 25}}
    );
    expect(router.commands().empty(), "no Activated after drag");
    expect_eq(ui::kNoWidget, router.captured(), "capture cleared after drag");
}

void test_input_focus_and_tab() {
    ui::ScreenArena arena(8192);
    ui::Container *root          = arena.make<ui::Container>();
    ui::InteractiveWidget *first = make_button(
        arena,
        10,
        {0, 0, 100, 40},
        ui::InteractionFlag::Focusable | ui::InteractionFlag::Pressable
    );
    ui::InteractiveWidget *second = make_button(
        arena,
        11,
        {0, 40, 100, 40},
        ui::InteractionFlag::Focusable | ui::InteractionFlag::Pressable
    );
    expect(
        root != nullptr && first != nullptr && second != nullptr,
        "focus widgets allocated"
    );
    if (root == nullptr || first == nullptr || second == nullptr) {
        return;
    }
    root->add_child(first);
    root->add_child(second);

    ui::InputRouter router(root);
    expect_eq(ui::kNoWidget, router.focused(), "nothing focused initially");

    router.focus_next();
    expect_eq(10u, router.focused(), "focus_next lands on first");
    router.focus_next();
    expect_eq(11u, router.focused(), "focus_next lands on second");
    router.focus_next();
    expect_eq(10u, router.focused(), "focus_next wraps to first");
    router.focus_previous();
    expect_eq(11u, router.focused(), "focus_previous wraps to last");

    // Tab key moves focus forward; Shift+Tab backward.
    router.commands().clear();
    router.handle(
        {.kind = ui::InputEvent::Kind::KeyDown, .key = ui::KeyCode::Tab}
    );
    expect_eq(10u, router.focused(), "Tab moves focus forward");
    router.handle(
        {.kind  = ui::InputEvent::Kind::KeyDown,
         .key   = ui::KeyCode::Tab,
         .shift = true}
    );
    expect_eq(11u, router.focused(), "Shift+Tab moves focus backward");

    // FocusChanged actions were emitted for each move.
    bool saw_focus_change = false;
    ui::UiAction action{};
    while (router.commands().pop(action)) {
        if (action.kind == ui::UiActionKind::FocusChanged) {
            saw_focus_change = true;
        }
    }
    expect(saw_focus_change, "FocusChanged emitted");
}

void test_input_keyboard_and_text() {
    ui::ScreenArena arena(8192);
    ui::InteractiveWidget *field =
        make_button(arena, 20, {0, 0, 200, 32}, ui::InteractionFlag::Focusable);
    expect(field != nullptr, "text field allocated");
    if (field == nullptr) {
        return;
    }

    ui::InputRouter router(field);

    // Without focus, key and text events emit nothing.
    router.handle(
        {.kind = ui::InputEvent::Kind::KeyDown, .key = ui::KeyCode::Enter}
    );
    expect(router.commands().empty(), "no key action without focus");

    router.focus_next();
    expect_eq(20u, router.focused(), "field focused");
    router.commands().clear(); // drop the FocusChanged from focusing

    router.handle(
        {.kind = ui::InputEvent::Kind::KeyDown, .key = ui::KeyCode::Enter}
    );
    ui::UiAction action{};
    expect(router.commands().pop(action), "key action popped");
    expect_eq(ui::UiActionKind::KeyPressed, action.kind, "KeyPressed emitted");
    expect_eq(20u, action.widget, "key action targets focused widget");
    expect_eq(ui::KeyCode::Enter, action.key, "key code carried");

    router.handle({.kind = ui::InputEvent::Kind::TextInput, .text = "hi"});
    expect(router.commands().pop(action), "text action popped");
    expect_eq(ui::UiActionKind::TextInput, action.kind, "TextInput emitted");
    expect_eq(std::string_view("hi"), action.text, "text carried");
}

void test_input_modifiers_and_composition() {
    ui::ScreenArena arena(8192);
    ui::InteractiveWidget *field =
        make_button(arena, 21, {0, 0, 200, 32}, ui::InteractionFlag::Focusable);
    expect(field != nullptr, "modifier field allocated");
    if (field == nullptr) {
        return;
    }

    ui::InputRouter router(field);
    router.focus_next();
    router.commands().clear();

    // Key actions carry the modifier and repeat state of the event.
    router.handle(
        {.kind   = ui::InputEvent::Kind::KeyDown,
         .key    = ui::KeyCode::Left,
         .shift  = true,
         .ctrl   = true,
         .alt    = true,
         .repeat = true}
    );
    ui::UiAction action{};
    expect(router.commands().pop(action), "key action popped");
    expect_eq(ui::UiActionKind::KeyPressed, action.kind, "KeyPressed emitted");
    expect_eq(ui::KeyCode::Left, action.key, "key code carried");
    expect(action.shift, "shift forwarded");
    expect(action.ctrl, "ctrl forwarded");
    expect(action.alt, "alt forwarded");
    expect(action.repeat, "repeat forwarded");

    // Text editing events are routed to the focused widget like text input.
    router.handle(
        {.kind = ui::InputEvent::Kind::TextEditing, .text = "\xE3\x81\x8B"}
    );
    expect(router.commands().pop(action), "editing action popped");
    expect_eq(
        ui::UiActionKind::TextEditing,
        action.kind,
        "TextEditing emitted"
    );
    expect_eq(
        std::string_view("\xE3\x81\x8B"),
        action.text,
        "composition text carried"
    );
}

void test_input_tab_repeat_ignored() {
    ui::ScreenArena arena(8192);
    ui::Container *root          = arena.make<ui::Container>();
    ui::InteractiveWidget *first = make_button(
        arena,
        1,
        {0, 0, 100, 40},
        ui::InteractionFlag::Focusable | ui::InteractionFlag::Pressable
    );
    ui::InteractiveWidget *second = make_button(
        arena,
        2,
        {0, 40, 100, 40},
        ui::InteractionFlag::Focusable | ui::InteractionFlag::Pressable
    );
    expect(
        root != nullptr && first != nullptr && second != nullptr,
        "tab repeat widgets allocated"
    );
    if (root == nullptr || first == nullptr || second == nullptr) {
        return;
    }
    root->add_child(first);
    root->add_child(second);

    ui::InputRouter router(root);
    router.focus_next();
    expect_eq(1u, router.focused(), "first widget focused");

    // Auto-repeat must not race through the focusable widgets.
    router.handle(
        {.kind   = ui::InputEvent::Kind::KeyDown,
         .key    = ui::KeyCode::Tab,
         .repeat = true}
    );
    expect_eq(1u, router.focused(), "Tab repeat does not move focus");

    router.handle(
        {.kind = ui::InputEvent::Kind::KeyDown, .key = ui::KeyCode::Tab}
    );
    expect_eq(2u, router.focused(), "Tab press moves focus");
}

void test_input_draggable_capture() {
    ui::ScreenArena arena(8192);
    // Text-field-like: focusable and draggable, but not pressable.
    ui::InteractiveWidget *field = make_button(
        arena,
        40,
        {0, 0, 200, 40},
        ui::InteractionFlag::Focusable | ui::InteractionFlag::Draggable
    );
    expect(field != nullptr, "draggable field allocated");
    if (field == nullptr) {
        return;
    }

    ui::InputRouter router(field);
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerDown, .position = {30, 20}}
    );
    expect_eq(40u, router.focused(), "pointer focuses the field");
    expect_eq(40u, router.captured(), "pointer captures the field");

    bool saw_pressed = false;
    ui::UiAction action{};
    while (router.commands().pop(action)) {
        if (action.kind == ui::UiActionKind::Pressed) {
            saw_pressed = true;
            expect_eq(30.0F, action.position.x, "Pressed carries position");
        }
    }
    expect(saw_pressed, "Pressed emitted for draggable field");

    // Moves while captured keep reaching the widget for drag selection.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerMove, .position = {90, 20}}
    );
    expect_eq(ui::VisualState::Dragging, field->state(), "dragging state");
    expect(router.commands().pop(action), "drag action popped");
    expect_eq(ui::UiActionKind::Dragged, action.kind, "Dragged emitted");
    expect_eq(90.0F, action.position.x, "Dragged carries position");

    // Releasing after a drag does not activate the field.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerUp, .position = {90, 20}}
    );
    bool saw_activated = false;
    while (router.commands().pop(action)) {
        if (action.kind == ui::UiActionKind::Activated) {
            saw_activated = true;
        }
    }
    expect(!saw_activated, "no Activated after drag on field");
    expect_eq(ui::kNoWidget, router.captured(), "capture cleared after drag");

    // A plain click on the field also never activates it.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerDown, .position = {30, 20}}
    );
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerUp, .position = {30, 20}}
    );
    saw_activated = false;
    while (router.commands().pop(action)) {
        if (action.kind == ui::UiActionKind::Activated) {
            saw_activated = true;
        }
    }
    expect(!saw_activated, "click does not activate draggable field");
}

void test_input_focus_cleared_on_empty_click() {
    ui::ScreenArena arena(8192);
    ui::InteractiveWidget *field =
        make_button(arena, 50, {0, 0, 100, 40}, ui::InteractionFlag::Focusable);
    expect(field != nullptr, "focus-drop field allocated");
    if (field == nullptr) {
        return;
    }

    ui::InputRouter router(field);
    router.focus_next();
    expect_eq(50u, router.focused(), "field focused");
    router.commands().clear();

    // Clicking empty space drops focus and announces it, so owners can clean
    // up focus-scoped state.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerDown, .position = {500, 500}}
    );
    expect_eq(ui::kNoWidget, router.focused(), "focus cleared on empty click");
    bool saw_focus_change = false;
    ui::UiAction action{};
    while (router.commands().pop(action)) {
        if (action.kind == ui::UiActionKind::FocusChanged) {
            saw_focus_change = true;
            expect_eq(
                ui::kNoWidget,
                action.widget,
                "FocusChanged carries no widget"
            );
        }
    }
    expect(saw_focus_change, "FocusChanged emitted when focus is cleared");

    // Clicking empty space again with no focus emits nothing.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerDown, .position = {500, 500}}
    );
    expect(router.commands().empty(), "no action when focus already cleared");
}

void test_input_disabled_state() {
    ui::ScreenArena arena(8192);
    ui::InteractiveWidget *button = make_button(
        arena,
        30,
        {0, 0, 100, 50},
        ui::InteractionFlag::Hoverable | ui::InteractionFlag::Pressable
    );
    expect(button != nullptr, "disabled-candidate allocated");
    if (button == nullptr) {
        return;
    }
    button->set_enabled(false);

    ui::InputRouter router(button);
    router.handle({.kind = ui::InputEvent::Kind::Tick});
    expect_eq(
        ui::VisualState::Disabled,
        button->state(),
        "disabled widget resolves Disabled state"
    );

    // A disabled widget still cannot be pressed.
    router.handle(
        {.kind = ui::InputEvent::Kind::PointerDown, .position = {50, 25}}
    );
    expect_eq(
        ui::kNoWidget,
        router.captured(),
        "disabled widget does not capture"
    );
}

// --- TextCache ------------------------------------------------------------

void test_text_cache() {
    ui::TextCache cache(64, 4);
    expect_eq(64u, cache.capacity_bytes(), "cache capacity");
    expect_eq(4u, cache.max_entries(), "cache max entries");

    const std::string_view first = cache.intern("alpha");
    expect_eq(std::string_view("alpha"), first, "intern returns text");
    const std::string_view again = cache.intern("alpha");
    expect_eq(first.data(), again.data(), "intern hits return same storage");
    expect_eq(1u, cache.entry_count(), "duplicate intern does not grow");

    (void)cache.intern("beta");
    (void)cache.intern("gamma");
    (void)cache.intern("delta");
    expect_eq(4u, cache.entry_count(), "entry count at max");

    // A fifth entry evicts the oldest instead of growing past the limit.
    (void)cache.intern("epsilon");
    expect_eq(4u, cache.entry_count(), "eviction keeps entry count bounded");
    expect(cache.used_bytes() <= cache.capacity_bytes(), "bytes stay bounded");

    // Text larger than the whole buffer is not stored.
    const std::string oversized(128, 'x');
    expect(cache.intern(oversized).empty(), "oversized text rejected");

    cache.reset();
    expect_eq(0u, cache.entry_count(), "reset clears entries");
    expect_eq(0u, cache.used_bytes(), "reset rewinds buffer");
}

// --- HorizontalContainer --------------------------------------------------

void test_horizontal_container_layout() {
    ui::ScreenArena arena(8192);
    ui::HorizontalContainer *row = arena.make<ui::HorizontalContainer>();
    ui::StaticWidget *fixed      = arena.make<ui::StaticWidget>();
    ui::StaticWidget *stretch_a  = arena.make<ui::StaticWidget>();
    ui::StaticWidget *stretch_b  = arena.make<ui::StaticWidget>();
    expect(
        row != nullptr && fixed != nullptr && stretch_a != nullptr &&
            stretch_b != nullptr,
        "horizontal widgets allocated"
    );
    if (row == nullptr || fixed == nullptr || stretch_a == nullptr ||
        stretch_b == nullptr) {
        return;
    }
    fixed->set_preferred_size({100.0F, 30.0F});
    stretch_a->set_preferred_size({50.0F, 20.0F});
    stretch_b->set_preferred_size({50.0F, 24.0F});
    row->set_padding(10.0F);
    row->set_gap(4.0F);
    row->add_child(fixed, false);
    row->add_child(stretch_a, true);
    row->add_child(stretch_b, true);
    expect_eq(3u, row->child_count(), "horizontal row holds children");

    const ui::Vec2 measured = row->measure({-1.0F, -1.0F});
    expect_eq(128.0F, measured.x, "measure counts padding, gap, fixed only");
    expect_eq(50.0F, measured.y, "measure uses tallest child plus padding");

    row->arrange({0.0F, 0.0F, 300.0F, 60.0F});
    expect_eq(100.0F, fixed->bounds().width, "fixed child keeps its width");
    expect_eq(86.0F, stretch_a->bounds().width, "stretch shares remaining");
    expect_eq(86.0F, stretch_b->bounds().width, "stretch shares equally");
    expect_eq(10.0F, fixed->bounds().x, "first child starts after padding");
    expect_eq(114.0F, stretch_a->bounds().x, "gap applied between children");
    expect_eq(204.0F, stretch_b->bounds().x, "third child follows second");
    expect_eq(10.0F, fixed->bounds().y, "children aligned to content top");
    expect_eq(40.0F, fixed->bounds().height, "children take content height");

    // A row narrower than its fixed children does not give negative widths.
    row->arrange({0.0F, 0.0F, 60.0F, 60.0F});
    expect(stretch_a->bounds().width >= 0.0F, "stretch width never negative");
    expect(stretch_b->bounds().width >= 0.0F, "stretch width never negative");
}

void test_container_clear_children() {
    ui::ScreenArena arena(4096);
    ui::Container *root      = arena.make<ui::Container>();
    ui::StaticWidget *first  = arena.make<ui::StaticWidget>();
    ui::StaticWidget *second = arena.make<ui::StaticWidget>();
    expect(
        root != nullptr && first != nullptr && second != nullptr,
        "clear-children widgets allocated"
    );
    if (root == nullptr || first == nullptr || second == nullptr) {
        return;
    }
    first->set_preferred_size({10.0F, 10.0F});
    second->set_preferred_size({10.0F, 10.0F});
    root->add_child(first);
    root->add_child(second);
    expect_eq(2u, root->child_count(), "two children added");
    root->clear_children();
    expect_eq(0u, root->child_count(), "clear_children empties container");
    expect_eq(0.0F, root->measure({-1.0F, -1.0F}).y, "empty measures zero");
}

// --- Disabled focus handling ---------------------------------------------

void test_input_disabled_skipped_in_focus() {
    ui::ScreenArena arena(8192);
    ui::InteractiveWidget *first =
        make_button(arena, 40, {0, 0, 100, 30}, ui::InteractionFlag::Focusable);
    ui::InteractiveWidget *disabled =
        make_button(arena, 41, {0, 0, 100, 30}, ui::InteractionFlag::Focusable);
    ui::InteractiveWidget *last =
        make_button(arena, 42, {0, 0, 100, 30}, ui::InteractionFlag::Focusable);
    expect(
        first != nullptr && disabled != nullptr && last != nullptr,
        "focus widgets allocated"
    );
    if (first == nullptr || disabled == nullptr || last == nullptr) {
        return;
    }
    disabled->set_enabled(false);

    ui::Container *root = arena.make<ui::Container>();
    expect(root != nullptr, "focus root allocated");
    if (root == nullptr) {
        return;
    }
    root->add_child(first);
    root->add_child(disabled);
    root->add_child(last);

    ui::InputRouter router(root);
    router.focus_next();
    expect_eq(40u, router.focused(), "first focusable focused");
    router.focus_next();
    expect_eq(42u, router.focused(), "disabled widget skipped by Tab");
    router.focus_next();
    expect_eq(40u, router.focused(), "wrap skips disabled widget");

    // Direct focus refuses disabled targets.
    expect(!router.focus(41), "focus(id) rejects disabled widget");
    expect_eq(40u, router.focused(), "focus unchanged after rejection");
    expect(router.focus(42), "focus(id) accepts enabled widget");
    expect_eq(42u, router.focused(), "direct focus moved");

    // Keys and text are not routed while the focused widget is disabled.
    router.commands().clear();
    last->set_enabled(false);
    router.handle(
        {.kind = ui::InputEvent::Kind::KeyDown, .key = ui::KeyCode::Enter}
    );
    router.handle({.kind = ui::InputEvent::Kind::TextInput, .text = "x"});
    expect(router.commands().empty(), "disabled focus receives no actions");
}

// --- AccountRow and countdown --------------------------------------------

void test_countdown_material_mapping() {
    expect_eq(
        vars::MaterialId::kTimerFrame60,
        ui::countdown_material(0),
        "start of step shows frame 60"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame60,
        ui::countdown_material(16),
        "frame 60 covers first ~1/60 of step"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame59,
        ui::countdown_material(17),
        "next tick drops to frame 59"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame30,
        ui::countdown_material(500),
        "halfway shows frame 30"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame02,
        ui::countdown_material(983),
        "near rollover shows frame 2"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame01,
        ui::countdown_material(984),
        "last slice shows frame 1"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame01,
        ui::countdown_material(999),
        "end of step shows frame 1"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame01,
        ui::countdown_material(5000),
        "out-of-range progress clamps to frame 1"
    );
}

void test_account_row_widget() {
    const ui::Theme theme = ui::theme_for(ui::ThemeMode::Light);
    ui::ScreenArena arena(8192);
    ui::AccountRow *row = arena.make<ui::AccountRow>();
    expect(row != nullptr, "account row allocated");
    if (row == nullptr) {
        return;
    }
    row->set_theme(theme);

    // Inactive rows take no space and expose no children.
    expect_eq(0.0F, row->measure({-1.0F, -1.0F}).y, "inactive row measures 0");
    expect(row->children_span().empty(), "inactive row has no children");
    expect(!row->copy_button()->enabled(), "inactive row buttons disabled");

    row->set_active(true);
    expect_eq(
        ui::AccountRow::kPreferredHeight,
        row->measure({-1.0F, -1.0F}).y,
        "active row preferred height"
    );
    row->arrange({0.0F, 0.0F, 600.0F, ui::AccountRow::kPreferredHeight});
    expect_eq(3u, row->children_span().size(), "active row exposes buttons");
    expect(row->copy_button()->enabled(), "active row buttons enabled");

    const ui::Rect copy   = row->copy_button()->bounds();
    const ui::Rect edit   = row->edit_button()->bounds();
    const ui::Rect remove = row->delete_button()->bounds();
    expect(copy.x < edit.x && edit.x < remove.x, "buttons left to right");
    expect(remove.right() <= 600.0F, "buttons stay inside row");
    expect(remove.bottom() <= ui::AccountRow::kPreferredHeight, "inside row");
    expect(remove.right() == 590.0F, "buttons keep right padding");

    row->set_code("123456");
    expect_eq(std::string_view("123456"), row->code(), "raw code retained");
    row->set_code("12345678");
    expect_eq(
        std::string_view("12345678"),
        row->code(),
        "eight-digit raw code retained"
    );
    row->set_code("1234567");
    row->set_account("Very long issuer name that gets clipped", "label");
    row->set_progress_permille(500);

    ui::FrameArena frame(8192);
    ui::DrawList list(&frame, 32);
    row->draw(ui::DrawContext{.draw_list = &list});
    expect(list.size() > 0, "active row draws commands");

    std::string texts;
    vars::MaterialId timer_material = vars::MaterialId::kIconAdd;
    bool saw_timer                  = false;
    for (const ui::DrawCommand &command : list.commands()) {
        if (command.kind == ui::DrawCommandKind::Text) {
            texts.append(command.text);
        } else if (command.kind == ui::DrawCommandKind::Icon) {
            saw_timer      = true;
            timer_material = command.material;
        }
    }
    expect(
        texts.find("1234567") != std::string::npos,
        "seven-digit code drawn without grouping"
    );
    expect(
        texts.find("Very long issuer name") != std::string::npos,
        "issuer drawn"
    );
    expect(
        texts.find("\xE2\x80\xA6") != std::string::npos,
        "overlong issuer truncated with ellipsis"
    );
    expect(saw_timer, "row draws countdown timer icon");
    expect_eq(
        vars::MaterialId::kTimerFrame30,
        timer_material,
        "timer icon follows progress permille"
    );

    // Grouping and UTF-8 safe truncation.
    ui::DrawList grouped(&frame, 32);
    row->set_code("12345678");
    const std::string long_label =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    row->set_account("issuer", long_label);
    row->set_progress_permille(999);
    row->draw(ui::DrawContext{.draw_list = &grouped});
    std::string grouped_text;
    vars::MaterialId last_timer = vars::MaterialId::kIconAdd;
    for (const ui::DrawCommand &command : grouped.commands()) {
        if (command.kind == ui::DrawCommandKind::Text) {
            grouped_text.append(command.text);
        } else if (command.kind == ui::DrawCommandKind::Icon) {
            last_timer = command.material;
        }
    }
    expect(
        grouped_text.find("1234 5678") != std::string::npos,
        "eight-digit code groups at the midpoint"
    );
    expect(
        grouped_text.find("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN") !=
            std::string::npos,
        "label keeps first 40 code points"
    );
    expect(
        grouped_text.find("OPQRSTUVWXYZ") == std::string::npos,
        "label tail is truncated"
    );
    expect_eq(
        vars::MaterialId::kTimerFrame01,
        last_timer,
        "timer reaches the last frame before rollover"
    );

    row->set_active(false);
    grouped.reset();
    row->draw(ui::DrawContext{.draw_list = &grouped});
    expect_eq(0u, grouped.size(), "inactive row draws nothing");
}

// --- Event loop measurement -------------------------------------------------

// Counts how many times `needle` appears in `text`.
std::size_t count_occurrences(std::string_view text, std::string_view needle) {
    std::size_t count = 0;
    std::size_t pos   = 0;
    while ((pos = text.find(needle, pos)) != std::string_view::npos) {
        ++count;
        pos += needle.size();
    }
    return count;
}

void test_event_loop_measurement_sequence() {
    std::int64_t now   = 0;
    int poster_calls   = 0;
    bool probe_pending = false;
    int cpu_calls      = 0;

    ui::EventLoopMeasurement::Config config;
    config.warmup_ms                  = 100;
    config.idle_window_ms             = 100;
    config.inter_sample_gap_ms        = 50;
    config.latency_inject_interval_ms = 50;
    config.latency_timeout_ms         = 100;
    config.sample_count               = 2;
    config.max_latency_attempts       = 10;

    ui::EventLoopMeasurement measurement(
        config,
        [&now] { return now; },
        [&] {
            ++poster_calls;
            probe_pending = true;
        },
        [&cpu_calls] {
            // Each call advances process CPU by 1 ms so every idle window sees
            // a deterministic, non-zero CPU delta.
            return static_cast<double>(cpu_calls++) * 0.001;
        }
    );

    bool done = false;
    for (int iter = 0; iter < 2000 && !done; ++iter) {
        now  += 10;
        done  = measurement.tick(now);
        if (probe_pending) {
            // Simulate the loop dequeuing the probe and presenting a frame in
            // the same step; latency 0 is fine for a mechanism test.
            measurement.note_input(now);
            measurement.note_frame(now);
            probe_pending = false;
        }
    }

    expect(done, "measurement sequence completes");
    expect(measurement.complete(), "complete() is true after the sequence");
    expect(poster_calls >= 2, "a probe was injected per latency sample");

    std::ostringstream out;
    measurement.write(out);
    const std::string text = out.str();
    expect(
        text.find("\"complete\":true") != std::string::npos,
        "meta line reports complete"
    );
    expect_eq(
        std::size_t{2},
        count_occurrences(text, "\"metric\":\"idle_cpu\""),
        "idle_cpu has one sample per window"
    );
    expect_eq(
        std::size_t{2},
        count_occurrences(text, "\"metric\":\"wakeups\""),
        "wakeups has one sample per window"
    );
    expect_eq(
        std::size_t{2},
        count_occurrences(text, "\"metric\":\"input_frame_latency\""),
        "one latency sample per injection"
    );
}

void test_event_loop_measurement_latency_timeout() {
    std::int64_t now = 0;
    int poster_calls = 0;

    ui::EventLoopMeasurement::Config config;
    config.warmup_ms                  = 50;
    config.idle_window_ms             = 50;
    config.inter_sample_gap_ms        = 10;
    config.latency_inject_interval_ms = 10;
    config.latency_timeout_ms         = 100;
    config.sample_count               = 3;
    config.max_latency_attempts       = 4;

    ui::EventLoopMeasurement measurement(
        config,
        [&now] { return now; },
        [&] { ++poster_calls; }, // never respond: every sample times out
        [] { return 0.0; }
    );

    bool done = false;
    for (int iter = 0; iter < 5000 && !done; ++iter) {
        now  += 10;
        done  = measurement.tick(now);
    }

    expect(done, "sequence ends when the retry budget is spent");
    expect_eq(
        std::size_t{4},
        std::size_t(poster_calls),
        "attempt budget spent"
    );

    std::ostringstream out;
    measurement.write(out);
    const std::string text = out.str();
    expect_eq(
        std::size_t{0},
        count_occurrences(text, "\"metric\":\"input_frame_latency\""),
        "no latency sample survives when every frame times out"
    );
    expect_eq(
        std::size_t{3},
        count_occurrences(text, "\"metric\":\"idle_cpu\""),
        "idle windows still complete without probes"
    );
}

// --- Loop scheduler ---------------------------------------------------------

void test_loop_scheduler() {
    std::int64_t now = 0;
    ui::LoopScheduler scheduler([&now] { return now; });

    // The timeout is the distance to the next 1 Hz boundary, always in
    // [1, kRefreshIntervalMs].
    now = 0;
    expect_eq(
        std::int64_t{1000},
        scheduler.next_timeout_ms(),
        "on a boundary waits a full interval"
    );
    now = 250;
    expect_eq(
        std::int64_t{750},
        scheduler.next_timeout_ms(),
        "quarter into the interval waits 750 ms"
    );
    now = 999;
    expect_eq(
        std::int64_t{1},
        scheduler.next_timeout_ms(),
        "just before a boundary waits 1 ms"
    );
    now = 1000;
    expect_eq(
        std::int64_t{1000},
        scheduler.next_timeout_ms(),
        "re-aligns on the next boundary"
    );
    now = 1500;
    expect_eq(
        std::int64_t{500},
        scheduler.next_timeout_ms(),
        "mid interval waits half"
    );
    now = 5050;
    expect_eq(
        std::int64_t{950},
        scheduler.next_timeout_ms(),
        "arbitrary time rounds to the next boundary"
    );

    // The result never leaves the valid wait range.
    for (std::int64_t sample = 0; sample < 5000; sample += 137) {
        now                        = sample;
        const std::int64_t timeout = scheduler.next_timeout_ms();
        expect(
            timeout >= 1 && timeout <= ui::LoopScheduler::kRefreshIntervalMs,
            "timeout stays within [1, interval]"
        );
    }
}

} // namespace

int main() {
    try {
        test_color_parsing();
        test_interaction_flags();
        test_state_skins();
        test_focus_ring();
        test_arena_allocate_and_reset();
        test_arena_make_widget();
        test_arena_lifetimes();
        test_draw_list_emission();
        test_draw_batcher();
        test_container_layout_and_draw();
        test_container_collapses_zero_height_children();
        test_interactive_widget_skin_draw();
        test_input_hover_press_activate();
        test_input_drag();
        test_input_focus_and_tab();
        test_input_keyboard_and_text();
        test_input_modifiers_and_composition();
        test_input_tab_repeat_ignored();
        test_input_draggable_capture();
        test_input_focus_cleared_on_empty_click();
        test_input_disabled_state();
        test_text_cache();
        test_horizontal_container_layout();
        test_container_clear_children();
        test_input_disabled_skipped_in_focus();
        test_countdown_material_mapping();
        test_account_row_widget();
        test_event_loop_measurement_sequence();
        test_event_loop_measurement_latency_timeout();
        test_loop_scheduler();
    } catch (...) {
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}