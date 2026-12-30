#pragma once

#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/vault_crypto.hpp>
#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

namespace aus::desktop::application {

enum class VaultState : std::uint8_t {
    Empty,
    Locked,
    Unlocked,
};

class VaultService {
public:
    using MonotonicClock =
        std::function<std::chrono::steady_clock::time_point()>;

    explicit VaultService(FileVaultStore &store, MonotonicClock clock = {});

    [[nodiscard]] VaultState state() const noexcept { return state_; }
    [[nodiscard]] bool unlocked() const noexcept {
        return state_ == VaultState::Unlocked;
    }

    [[nodiscard]] VaultResult<void> create(
        std::string_view master_password,
        domain::VaultData initial_data = {}
    );
    [[nodiscard]] VaultResult<void> unlock(std::string_view master_password);
    void lock() noexcept;

    /// Re-encrypts the current data in a fresh container and replaces the file.
    [[nodiscard]] VaultResult<void> save();

    /// Persists candidate vault data atomically and adopts it only on success.
    [[nodiscard]] VaultResult<void> commit(domain::VaultData next_data);

    /// Null while locked or empty.
    [[nodiscard]] const domain::VaultData *data() const noexcept;

    /// Null while locked or empty. Call save() to persist changes.
    [[nodiscard]] domain::VaultData *mutable_data() noexcept;

    void record_activity();
    [[nodiscard]] bool auto_lock_if_idle();

private:
    [[nodiscard]] std::chrono::steady_clock::time_point now() const;
    [[nodiscard]] VaultResult<void> persist(const domain::VaultData &candidate);

    FileVaultStore &store_;
    MonotonicClock clock_;
    VaultState state_{VaultState::Empty};
    std::optional<VaultKeyMaterial> material_;
    domain::VaultData data_{};
    std::chrono::steady_clock::time_point last_activity_{};
};

} // namespace aus::desktop::application
