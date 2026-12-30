#pragma once

#include <aus/desktop/ui/draw_list.hpp>

#include <span>

namespace aus::desktop::ui {

/// Executes a batched draw list against a rendering backend.
///
/// Implementations (such as the SDL3 renderer) resolve `MaterialId` and
/// `TextStyleId` handles to backend resources and issue one backend call per
/// batch rather than one per widget or command. This header stays free of any
/// backend or windowing types so the widget layer never depends on a renderer;
/// the SDL adapter lives behind this interface in the UI target.
class Renderer {
public:
    Renderer(const Renderer &)            = delete;
    Renderer &operator=(const Renderer &) = delete;

    virtual ~Renderer() = default;

    /// Renders every batch produced for a draw list. Batches reference their
    /// commands, so per-command geometry and text remain available here.
    virtual void render(std::span<const DrawBatch> batches) = 0;

protected:
    Renderer() = default;
};

} // namespace aus::desktop::ui