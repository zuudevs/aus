#pragma once

#include <aus/desktop/ui/geometry.hpp>

#include <array>
#include <concepts>
#include <cstddef>
#include <type_traits>

namespace aus::desktop::ui {

/// The visual appearance of a widget in one state. Colors plus the geometry the
/// renderer needs to draw the widget's background and border. The background
/// defaults to transparent so a state whose skin was never set draws nothing
/// instead of an opaque placeholder.
struct Skin {
    Color background{0, 0, 0, 0};
    Color foreground{};
    Color border{};
    float border_width  = 0.0F;
    float corner_radius = 0.0F;
};

/// Focus indicator drawn as an overlay around the focused widget, separate from
/// the widget's own skin so focus never has to be baked into every state.
struct FocusRing {
    Color color{};
    float width   = 0.0F;
    float padding = 0.0F;

    /// The rectangle the focus ring stroke should occupy, expanded around
    /// `bounds` by `padding`. Returns an empty rect when the ring is disabled.
    [[nodiscard]] constexpr Rect
    overlay_rect(const Rect &bounds) const noexcept {
        if (width <= 0.0F) {
            return {};
        }
        return Rect{
            bounds.x - padding,
            bounds.y - padding,
            bounds.width + padding * 2.0F,
            bounds.height + padding * 2.0F,
        };
    }
};

/// A state-indexed skin lookup table.
///
/// `StateEnum` must be an enum with a `Count` enumerator sizing the table and a
/// default state at index 0 (by convention `Normal`). Lookups for out-of-range
/// states fall back to the default, and `set` ignores out-of-range states, so a
/// bad state can never read or write out of bounds.
template <typename StateEnum>
    requires std::is_enum_v<StateEnum>
class StateSkins {
public:
    static constexpr std::size_t kStateCount =
        static_cast<std::size_t>(StateEnum::Count);

    StateSkins() = default;

    /// Sets the skin for `state`; out-of-range states are ignored.
    void set(StateEnum state, const Skin &skin) noexcept {
        const std::size_t index = static_cast<std::size_t>(state);
        if (index < kStateCount) {
            skins_[index] = skin;
        }
    }

    /// Returns the skin for `state`, falling back to the default (index 0) for
    /// out-of-range states.
    [[nodiscard]] const Skin &resolve(StateEnum state) const noexcept {
        const std::size_t index = static_cast<std::size_t>(state);
        return index < kStateCount ? skins_[index] : skins_[0];
    }

    [[nodiscard]] constexpr std::size_t size() const noexcept {
        return kStateCount;
    }

private:
    std::array<Skin, kStateCount> skins_{};
};

} // namespace aus::desktop::ui