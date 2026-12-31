#pragma once

#include <aus/desktop/ui/arenas.hpp>
#include <aus/desktop/ui/geometry.hpp>

#include <vars/atlas.hpp>
#include <vars/typography.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace aus::desktop::ui {

/// The kind of primitive a draw command describes.
enum class DrawCommandKind : std::uint8_t {
    SolidRect,
    Icon,
    Text,
};

/// Horizontal alignment the renderer applies when placing text inside a
/// command's `dest` rectangle. Text is vertically centered within `dest`.
enum class TextAlign : std::uint8_t {
    Left,
    Center,
    Right,
};

/// One renderer-agnostic draw primitive. Commands are emitted by widgets in
/// paint order and later grouped into batches by `DrawBatcher`. Text and icon
/// references use the generated `MaterialId` / `TextStyleId` handles; the text
/// view points into arena- or cache-owned storage and must outlive the command.
struct DrawCommand {
    DrawCommandKind kind = DrawCommandKind::SolidRect;
    Rect dest{};
    Color color{};
    float corner_radius = 0.0F;
    vars::MaterialId material{};
    vars::TextStyleId text_style{};
    std::string_view text;
    TextAlign text_align = TextAlign::Left;
};

/// An ordered list of draw commands backed by a `FrameArena`.
///
/// The command buffer is borrowed from the arena, so a `DrawList` must be
/// constructed after the arena is reset and must not outlive that reset. The
/// usual per-frame pattern is: reset the `FrameArena`, construct a `DrawList`,
/// let widgets emit commands, then batch and render.
class DrawList {
public:
    DrawList(FrameArena *arena, std::size_t command_capacity) noexcept;

    /// Appends a copy of `command`. Returns false when the list is full, in
    /// which case the command is dropped rather than overflowing.
    bool add(const DrawCommand &command);

    /// Convenience emitters for the three command kinds.
    bool add_solid_rect(Rect dest, Color color, float corner_radius = 0.0F);
    bool add_icon(Rect dest, vars::MaterialId material, Color tint);
    bool add_text(
        Rect dest,
        vars::TextStyleId text_style,
        std::string_view text,
        Color color,
        TextAlign align = TextAlign::Left
    );

    /// Drops every command but keeps the buffer; the arena is untouched.
    void reset() noexcept { count_ = 0; }

    [[nodiscard]] std::span<const DrawCommand> commands() const noexcept {
        return {commands_, count_};
    }
    [[nodiscard]] std::size_t size() const noexcept { return count_; }
    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0; }
    [[nodiscard]] bool full() const noexcept { return count_ >= capacity_; }

private:
    FrameArena *arena_;
    DrawCommand *commands_ = nullptr;
    std::size_t capacity_  = 0;
    std::size_t count_     = 0;
};

/// A run of consecutive draw commands that share rendering state (kind, color,
/// corner radius, material, text style) and can be issued to the renderer with
/// a single state change instead of one per command.
struct DrawBatch {
    DrawCommandKind kind = DrawCommandKind::SolidRect;
    Color color{};
    float corner_radius = 0.0F;
    vars::MaterialId material{};
    vars::TextStyleId text_style{};
    std::span<const DrawCommand> commands;
};

/// Groups a `DrawList`'s commands into `DrawBatch`es. Batches reference the
/// draw list's commands (no copying); the batch array itself is allocated from
/// a `FrameArena`.
class DrawBatcher {
public:
    explicit DrawBatcher(FrameArena *arena) noexcept
        : arena_(arena) {}

    /// Returns a span of batches covering every command in `list`, or an empty
    /// span when `list` is empty or the arena cannot hold the batch array.
    [[nodiscard]] std::span<const DrawBatch> batch(const DrawList &list);

private:
    FrameArena *arena_;
};

} // namespace aus::desktop::ui