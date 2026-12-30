#pragma once

#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/domain/secure_bytes.hpp>
#include <aus/desktop/domain/totp_account.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>

namespace aus::desktop::application {

struct TotpView {
    std::string code;
    std::uint64_t step_index{0};
    std::uint32_t period_seconds{30};
    std::uint32_t digits{6};
    /// Remaining whole seconds in the current time step (1..period_seconds).
    std::uint32_t remaining_seconds{0};
    /// Elapsed fraction of the current time step in permille (0..999).
    std::uint32_t progress_permille{0};
};

/// Deterministic TOTP runtime for UI and application layers.
///
/// The first evaluation for an account anchors the wall clock. Subsequent
/// evaluations advance that anchor with the injected monotonic clock, so
/// countdowns and rollovers stay smooth and deterministic even if the wall
/// clock is adjusted mid-step. Forward wall-clock jumps re-anchor immediately.
/// Switching accounts, changing the account secret/settings, or calling
/// reset() re-anchors from the current wall and monotonic clocks.
class TotpRuntime {
public:
    using WallClock = std::function<std::chrono::system_clock::time_point()>;
    using MonotonicClock =
        std::function<std::chrono::steady_clock::time_point()>;

    explicit TotpRuntime(
        WallClock wall_clock           = {},
        MonotonicClock monotonic_clock = {}
    );

    TotpRuntime(const TotpRuntime &)                = delete;
    TotpRuntime &operator=(const TotpRuntime &)     = delete;
    TotpRuntime(TotpRuntime &&) noexcept            = default;
    TotpRuntime &operator=(TotpRuntime &&) noexcept = default;

    [[nodiscard]] VaultResult<TotpView>
    evaluate(const domain::TotpAccount &account);

    void reset() noexcept;

private:
    [[nodiscard]] std::chrono::system_clock::time_point wall_now() const;
    [[nodiscard]] std::chrono::steady_clock::time_point monotonic_now() const;
    [[nodiscard]] bool
    matches_account(const domain::TotpAccount &account) const noexcept;
    void anchor(
        const domain::TotpAccount &account,
        std::int64_t wall_ms,
        std::chrono::steady_clock::time_point monotonic
    );

    WallClock wall_clock_;
    MonotonicClock monotonic_clock_;

    bool active_{false};
    std::string account_id_;
    domain::TotpSettings settings_{};
    domain::SecureBytes secret_;

    std::int64_t anchor_wall_ms_{0};
    std::chrono::steady_clock::time_point anchor_monotonic_{};

    bool has_cached_step_{false};
    std::uint64_t cached_step_{0};
    std::string cached_code_;
};

} // namespace aus::desktop::application
