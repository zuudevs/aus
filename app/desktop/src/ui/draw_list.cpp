#include <aus/desktop/ui/draw_list.hpp>

#include <new>
#include <utility>

namespace aus::desktop::ui {

namespace {

/// Two commands can share a batch when they have the same kind and the same
/// rendering state for that kind.
bool same_batch_state(const DrawCommand &lhs, const DrawCommand &rhs) {
    if (lhs.kind != rhs.kind || lhs.color != rhs.color) {
        return false;
    }
    switch (lhs.kind) {
    case DrawCommandKind::SolidRect:
        return lhs.corner_radius == rhs.corner_radius;
    case DrawCommandKind::Icon: return lhs.material == rhs.material;
    case DrawCommandKind::Text: return lhs.text_style == rhs.text_style;
    }
    return false;
}

} // namespace

DrawList::DrawList(FrameArena *arena, std::size_t command_capacity) noexcept
    : arena_(arena)
    , capacity_(command_capacity) {
    if (arena_ != nullptr && command_capacity > 0) {
        commands_ = static_cast<DrawCommand *>(arena_->allocate(
            sizeof(DrawCommand) * command_capacity,
            alignof(DrawCommand)
        ));
        if (commands_ == nullptr) {
            capacity_ = 0;
        }
    } else {
        capacity_ = 0;
    }
}

bool DrawList::add(const DrawCommand &command) {
    if (commands_ == nullptr || count_ >= capacity_) {
        return false;
    }
    ::new (commands_ + count_) DrawCommand(command);
    ++count_;
    return true;
}

bool DrawList::add_solid_rect(Rect dest, Color color, float corner_radius) {
    DrawCommand command{};
    command.kind          = DrawCommandKind::SolidRect;
    command.dest          = dest;
    command.color         = color;
    command.corner_radius = corner_radius;
    return add(command);
}

bool DrawList::add_icon(Rect dest, vars::MaterialId material, Color tint) {
    DrawCommand command{};
    command.kind     = DrawCommandKind::Icon;
    command.dest     = dest;
    command.color    = tint;
    command.material = material;
    return add(command);
}

bool DrawList::add_text(
    Rect dest,
    vars::TextStyleId text_style,
    std::string_view text,
    Color color,
    TextAlign align
) {
    DrawCommand command{};
    command.kind       = DrawCommandKind::Text;
    command.dest       = dest;
    command.color      = color;
    command.text_style = text_style;
    command.text       = text;
    command.text_align = align;
    return add(command);
}

std::span<const DrawBatch> DrawBatcher::batch(const DrawList &list) {
    const auto commands = list.commands();
    if (commands.empty() || arena_ == nullptr) {
        return {};
    }

    DrawBatch *batches = static_cast<DrawBatch *>(arena_->allocate(
        sizeof(DrawBatch) * commands.size(),
        alignof(DrawBatch)
    ));
    if (batches == nullptr) {
        return {};
    }

    std::size_t batch_count = 0;
    std::size_t index       = 0;
    while (index < commands.size()) {
        DrawBatch &current       = batches[batch_count];
        const DrawCommand &first = commands[index];
        current.kind             = first.kind;
        current.color            = first.color;
        current.corner_radius    = first.corner_radius;
        current.material         = first.material;
        current.text_style       = first.text_style;

        std::size_t run_start = index;
        ++index;
        while (index < commands.size() &&
               same_batch_state(commands[run_start], commands[index])) {
            ++index;
        }
        current.commands = commands.subspan(run_start, index - run_start);
        ++batch_count;
    }

    return {batches, batch_count};
}

} // namespace aus::desktop::ui