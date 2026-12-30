#include <aus/desktop/application/backup_service.hpp>

#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/vault_codec.hpp>
#include <aus/desktop/application/vault_crypto.hpp>

#include "vault_validation.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aus::desktop::application {

namespace {

VaultError make_error(VaultErrorCode code, std::string message) {
    return VaultError{code, std::move(message)};
}

VaultError locked_error() {
    return make_error(VaultErrorCode::Locked, "Vault is locked.");
}

VaultError invalid_export_error(const VaultError &error) {
    return make_error(
        VaultErrorCode::SerializationError,
        "Vault data cannot be exported: " + error.message
    );
}

VaultError invalid_backup_error(const VaultError &error) {
    return make_error(
        VaultErrorCode::SerializationError,
        "Backup contains invalid vault data: " + error.message
    );
}

} // namespace

BackupService::BackupService(VaultService &vault) noexcept
    : vault_{vault} {}

VaultResult<std::vector<std::uint8_t>> BackupService::export_bytes(
    std::string_view backup_password,
    std::string_view confirmation
) const {
    if (!vault_.unlocked() || vault_.data() == nullptr) {
        return std::unexpected(locked_error());
    }
    if (backup_password.empty()) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Backup password must not be empty."
        ));
    }
    if (backup_password != confirmation) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Backup password confirmation does not match."
        ));
    }

    auto valid = detail::validate_vault_data(*vault_.data());
    if (!valid) {
        return std::unexpected(invalid_export_error(valid.error()));
    }

    auto payload = serialize_vault_data(*vault_.data());
    if (!payload) {
        return std::unexpected(payload.error());
    }

    auto material = create_key_material(backup_password);
    if (!material) {
        return std::unexpected(material.error());
    }

    auto sealed =
        seal_container(ContainerKind::Backup, payload->bytes(), *material);
    if (!sealed) {
        return std::unexpected(sealed.error());
    }
    return std::move(*sealed);
}

VaultResult<void> BackupService::export_to_file(
    const std::filesystem::path &destination,
    std::string_view backup_password,
    std::string_view confirmation
) const {
    auto bytes = export_bytes(backup_password, confirmation);
    if (!bytes) {
        return std::unexpected(bytes.error());
    }

    FileVaultStore destination_store(destination);
    return destination_store.write_atomic(*bytes);
}

VaultResult<domain::VaultData> BackupService::read_bytes(
    std::span<const std::uint8_t> backup,
    std::string_view backup_password
) const {
    if (backup_password.empty()) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Backup password must not be empty."
        ));
    }

    auto opened =
        open_container(ContainerKind::Backup, backup, backup_password);
    if (!opened) {
        return std::unexpected(opened.error());
    }

    auto decoded = deserialize_vault_data(opened->plaintext.bytes());
    if (!decoded) {
        return std::unexpected(decoded.error());
    }

    auto valid = detail::validate_vault_data(*decoded);
    if (!valid) {
        return std::unexpected(invalid_backup_error(valid.error()));
    }
    return std::move(*decoded);
}

VaultResult<domain::VaultData> BackupService::read_file(
    const std::filesystem::path &source,
    std::string_view backup_password
) const {
    FileVaultStore source_store(source);
    auto bytes = source_store.read();
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    return read_bytes(*bytes, backup_password);
}

VaultResult<void> BackupService::import_bytes(
    std::span<const std::uint8_t> backup,
    std::string_view backup_password
) {
    if (!vault_.unlocked() || vault_.data() == nullptr) {
        return std::unexpected(locked_error());
    }

    auto imported = read_bytes(backup, backup_password);
    if (!imported) {
        return std::unexpected(imported.error());
    }
    return vault_.commit(std::move(*imported));
}

VaultResult<void> BackupService::import_from_file(
    const std::filesystem::path &source,
    std::string_view backup_password
) {
    if (!vault_.unlocked() || vault_.data() == nullptr) {
        return std::unexpected(locked_error());
    }

    FileVaultStore source_store(source);
    auto bytes = source_store.read();
    if (!bytes) {
        return std::unexpected(bytes.error());
    }
    return import_bytes(*bytes, backup_password);
}

} // namespace aus::desktop::application
