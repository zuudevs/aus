#pragma once

#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

namespace aus::desktop::application {

/// Encrypted backup export and import on the `AUSB` container format.
///
/// Exports use an independent backup password, confirmed by the caller, and a
/// fresh random salt and nonce. Imports are decrypted and fully validated
/// before the current unlocked vault is atomically replaced under its existing
/// master key; failures leave vault memory and disk unchanged.
class BackupService {
public:
    explicit BackupService(VaultService &vault) noexcept;

    [[nodiscard]] VaultResult<std::vector<std::uint8_t>> export_bytes(
        std::string_view backup_password,
        std::string_view confirmation
    ) const;

    [[nodiscard]] VaultResult<void> export_to_file(
        const std::filesystem::path &destination,
        std::string_view backup_password,
        std::string_view confirmation
    ) const;

    /// Decrypts and validates a backup without changing the current vault.
    [[nodiscard]] VaultResult<domain::VaultData> read_bytes(
        std::span<const std::uint8_t> backup,
        std::string_view backup_password
    ) const;

    [[nodiscard]] VaultResult<domain::VaultData> read_file(
        const std::filesystem::path &source,
        std::string_view backup_password
    ) const;

    [[nodiscard]] VaultResult<void> import_bytes(
        std::span<const std::uint8_t> backup,
        std::string_view backup_password
    );

    [[nodiscard]] VaultResult<void> import_from_file(
        const std::filesystem::path &source,
        std::string_view backup_password
    );

private:
    VaultService &vault_;
};

} // namespace aus::desktop::application
