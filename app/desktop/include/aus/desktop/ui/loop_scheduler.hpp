#pragma once

#include <cstdint>
#include <functional>

namespace aus::desktop::ui {

/// Computes when the desktop event loop should next wake. SDL-free with an
/// injected monotonic clock, so the deadline arithmetic is unit-testable
/// without a window system.
///
/// The UI refreshes its TOTP countdown and checks the vault auto-lock on a
/// 1 Hz cadence while the vault is unlocked; keyboard, pointer, window, and
/// dialog events wake the loop immediately between those. The cadence is a
/// bounded timeout rather than an infinite wait so the loop can never miss a
/// wake and stay blocked (for example on a dropped window event) and so idle
/// behaviour stays observable to the measurement harness. A wake that finds
/// nothing scheduled renders nothing — see the render decision in the host
/// loop — so the 1 Hz boundary costs no drawing while the UI is idle.
class LoopScheduler {
public:
    /// Monotonic clock source in milliseconds (SDL_GetTicks by default).
    using Clock = std::function<std::int64_t()>;

    /// The refresh / safety cadence in milliseconds.
    static constexpr std::int64_t kRefreshIntervalMs = 1000;

    explicit LoopScheduler(Clock clock = {});

    LoopScheduler(const LoopScheduler &)            = delete;
    LoopScheduler &operator=(const LoopScheduler &) = delete;

    /// Milliseconds until the next scheduled wake, always in
    /// [1, kRefreshIntervalMs]: the time from now to the next 1 Hz boundary.
    [[nodiscard]] std::int64_t next_timeout_ms() const;

private:
    Clock clock_;
};

} // namespace aus::desktop::ui