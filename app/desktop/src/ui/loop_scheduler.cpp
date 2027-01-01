#include <aus/desktop/ui/loop_scheduler.hpp>

#include <utility>

namespace aus::desktop::ui {

LoopScheduler::LoopScheduler(Clock clock)
    : clock_(std::move(clock)) {}

std::int64_t LoopScheduler::next_timeout_ms() const {
    const std::int64_t now = clock_ ? clock_() : 0;
    // Time from `now` to the next multiple of the refresh interval.
    std::int64_t timeout =
        (now / kRefreshIntervalMs + 1) * kRefreshIntervalMs - now;
    if (timeout < 1) {
        timeout = 1;
    }
    if (timeout > kRefreshIntervalMs) {
        timeout = kRefreshIntervalMs;
    }
    return timeout;
}

} // namespace aus::desktop::ui