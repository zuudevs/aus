#include <aus/desktop/application/totp_runtime.hpp>

#include <aus/desktop/application/generate_totp.hpp>
#include <aus/desktop/domain/totp_algorithm.hpp>

#include <chrono>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

#include <sodium.h>

namespace aus::desktop::application {

namespace {

constexpr std::size_t kMaxSecretLength = 64;
constexpr std::uint32_t kMinDigits     = 6;
constexpr std::uint32_t kMaxDigits     = 8;

VaultError make_error(VaultErrorCode code, std::string message) {
    return VaultError{code, std::move(message)};
}

bool secret_matches(
    const domain::SecureBytes &lhs,
    const domain::SecureBytes &rhs
) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    if (lhs.empty()) {
        return true;
    }
    return sodium_memcmp(lhs.bytes().data(), rhs.bytes().data(), lhs.size()) ==
           0;
}

} // namespace

TotpRuntime::TotpRuntime(WallClock wall_clock, MonotonicClock monotonic_clock)
    : wall_clock_{std::move(wall_clock)}
    , monotonic_clock_{std::move(monotonic_clock)} {
    if (!wall_clock_) {
        wall_clock_ = [] { return std::chrono::system_clock::now(); };
    }
    if (!monotonic_clock_) {
        monotonic_clock_ = [] { return std::chrono::steady_clock::now(); };
    }
}

std::chrono::system_clock::time_point TotpRuntime::wall_now() const {
    return wall_clock_();
}

std::chrono::steady_clock::time_point TotpRuntime::monotonic_now() const {
    return monotonic_clock_();
}

bool TotpRuntime::matches_account(
    const domain::TotpAccount &account
) const noexcept {
    return active_ && account_id_ == account.id &&
           settings_ == account.settings &&
           secret_matches(secret_, account.secret);
}

void TotpRuntime::anchor(
    const domain::TotpAccount &account,
    std::int64_t wall_ms,
    std::chrono::steady_clock::time_point monotonic
) {
    active_           = true;
    account_id_       = account.id;
    settings_         = account.settings;
    secret_           = account.secret.clone();
    anchor_wall_ms_   = wall_ms;
    anchor_monotonic_ = monotonic;
    has_cached_step_  = false;
    cached_step_      = 0;
    cached_code_.clear();
}

void TotpRuntime::reset() noexcept {
    active_ = false;
    account_id_.clear();
    settings_ = {};
    secret_.clear();
    anchor_wall_ms_   = 0;
    anchor_monotonic_ = {};
    has_cached_step_  = false;
    cached_step_      = 0;
    cached_code_.clear();
}

VaultResult<TotpView>
TotpRuntime::evaluate(const domain::TotpAccount &account) {
    if (!domain::is_valid_algorithm(account.settings.algorithm)) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Unsupported TOTP algorithm."
        ));
    }
    if (account.settings.digits < kMinDigits ||
        account.settings.digits > kMaxDigits) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "TOTP digits must be between 6 and 8."
        ));
    }
    if (account.settings.period_seconds == 0) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "TOTP period must be at least 1 second."
        ));
    }
    if (account.secret.empty() || account.secret.size() > kMaxSecretLength) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "TOTP secret length is invalid."
        ));
    }

    const auto wall_time = wall_now();
    const auto monotonic = monotonic_now();
    const auto wall_ms   = std::chrono::floor<std::chrono::milliseconds>(
                               wall_time.time_since_epoch()
    )
                               .count();
    if (wall_ms < 0) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "System wall clock is before the Unix epoch."
        ));
    }

    bool reset_anchor = !matches_account(account);
    if (reset_anchor) {
        anchor(account, wall_ms, monotonic);
    }

    std::int64_t planned_ms = wall_ms;
    if (!reset_anchor) {
        const auto delta_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                monotonic - anchor_monotonic_
            )
                .count();
        const auto reanchor_now = [&] {
            anchor_wall_ms_   = wall_ms;
            anchor_monotonic_ = monotonic;
            planned_ms        = wall_ms;
        };
        if (delta_ms < 0 ||
            delta_ms >
                std::numeric_limits<std::int64_t>::max() - anchor_wall_ms_) {
            reanchor_now();
        } else {
            const std::int64_t projected_ms = anchor_wall_ms_ + delta_ms;
            if (wall_ms > projected_ms) {
                reanchor_now();
            } else {
                planned_ms = projected_ms;
            }
        }
    }

    const auto period_ms =
        static_cast<std::int64_t>(settings_.period_seconds) * 1000;
    const auto step_index = static_cast<std::uint64_t>(planned_ms / period_ms);
    const std::int64_t elapsed_ms = planned_ms % period_ms;

    if (!has_cached_step_ || cached_step_ != step_index) {
        const auto unix_seconds = static_cast<std::uint64_t>(planned_ms / 1000);
        auto generated =
            generate_totp(secret_.bytes(), unix_seconds, settings_);
        if (!generated.ok()) {
            if (generated.status == TotpStatus::InvalidSecretLength) {
                return std::unexpected(make_error(
                    VaultErrorCode::InvalidArgument,
                    "TOTP secret length is invalid."
                ));
            }
            return std::unexpected(make_error(
                VaultErrorCode::InvalidArgument,
                "TOTP settings are invalid."
            ));
        }
        cached_code_     = std::move(generated.otp);
        cached_step_     = step_index;
        has_cached_step_ = true;
    }

    const std::int64_t remaining_ms = period_ms - elapsed_ms;
    TotpView view;
    view.code           = cached_code_;
    view.step_index     = step_index;
    view.period_seconds = settings_.period_seconds;
    view.digits         = settings_.digits;
    view.remaining_seconds =
        static_cast<std::uint32_t>((remaining_ms + 999) / 1000);
    view.progress_permille =
        static_cast<std::uint32_t>((elapsed_ms * 1000) / period_ms);
    return view;
}

} // namespace aus::desktop::application
