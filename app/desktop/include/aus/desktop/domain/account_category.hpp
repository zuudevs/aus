#pragma once

#include <cstdint>

namespace aus::desktop::domain {

/// An account's category, used to group and filter accounts in the UI. The
/// prototype's Kerja / Keuangan / Pribadi map to Work / Finance / Personal;
/// the UI copy stays English.
enum class AccountCategory : std::uint8_t {
    Work,
    Finance,
    Personal,
};

/// Category given to accounts whose stored data predates categories (or that
/// do not specify one). Personal is the neutral default for existing data.
inline constexpr AccountCategory kDefaultAccountCategory =
    AccountCategory::Personal;

[[nodiscard]] constexpr bool
is_valid_category(AccountCategory category) noexcept {
    switch (category) {
    case AccountCategory::Work:
    case AccountCategory::Finance:
    case AccountCategory::Personal: return true;
    }
    return false;
}

} // namespace aus::desktop::domain