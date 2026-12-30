#include <aus/desktop/application/vault_service.hpp>

#include <aus/desktop/application/vault_codec.hpp>

#include <string>
#include <utility>

namespace aus::desktop::application {

namespace {

VaultError make_error(VaultErrorCode code, std::string message) {
    return VaultError{code, std::move(message)};
}

} // namespace

VaultService::VaultService(FileVaultStore &store, MonotonicClock clock)
    : store_{store}
    , clock_{std::move(clock)} {
    state_ = store_.exists() ? VaultState::Locked : VaultState::Empty;
}

VaultResult<void> VaultService::create(
    std::string_view master_password,
    domain::VaultData initial_data
) {
    if (master_password.empty()) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Master password must not be empty."
        ));
    }
    if (state_ != VaultState::Empty || store_.exists()) {
        return std::unexpected(make_error(
            VaultErrorCode::VaultAlreadyExists,
            "A vault already exists at this location."
        ));
    }

    auto payload = serialize_vault_data(initial_data);
    if (!payload) {
        return std::unexpected(payload.error());
    }

    auto material = create_key_material(master_password);
    if (!material) {
        return std::unexpected(material.error());
    }

    auto sealed =
        seal_container(ContainerKind::Vault, payload->bytes(), *material);
    if (!sealed) {
        return std::unexpected(sealed.error());
    }

    auto written = store_.write_atomic(*sealed);
    if (!written) {
        return std::unexpected(written.error());
    }

    material_      = std::move(*material);
    data_          = std::move(initial_data);
    state_         = VaultState::Unlocked;
    last_activity_ = now();
    return {};
}

VaultResult<void> VaultService::unlock(std::string_view master_password) {
    if (state_ == VaultState::Unlocked) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Vault is already unlocked."
        ));
    }

    auto file_bytes = store_.read();
    if (!file_bytes) {
        return std::unexpected(file_bytes.error());
    }

    auto opened =
        open_container(ContainerKind::Vault, *file_bytes, master_password);
    if (!opened) {
        return std::unexpected(opened.error());
    }

    auto decoded = deserialize_vault_data(opened->plaintext.bytes());
    if (!decoded) {
        return std::unexpected(decoded.error());
    }

    material_      = std::move(opened->material);
    data_          = std::move(*decoded);
    state_         = VaultState::Unlocked;
    last_activity_ = now();
    return {};
}

void VaultService::lock() noexcept {
    material_.reset();
    data_          = domain::VaultData{};
    last_activity_ = {};
    if (state_ == VaultState::Unlocked) {
        state_ = VaultState::Locked;
    }
}

VaultResult<void> VaultService::save() {
    if (state_ != VaultState::Unlocked || !material_.has_value()) {
        return std::unexpected(
            make_error(VaultErrorCode::Locked, "Vault is locked.")
        );
    }

    auto persisted = persist(data_);
    if (!persisted) {
        return persisted;
    }
    last_activity_ = now();
    return {};
}

VaultResult<void> VaultService::commit(domain::VaultData next_data) {
    if (state_ != VaultState::Unlocked || !material_.has_value()) {
        return std::unexpected(
            make_error(VaultErrorCode::Locked, "Vault is locked.")
        );
    }

    auto persisted = persist(next_data);
    if (!persisted) {
        return persisted;
    }

    data_          = std::move(next_data);
    last_activity_ = now();
    return {};
}

VaultResult<void> VaultService::persist(const domain::VaultData &candidate) {
    if (!material_.has_value()) {
        return std::unexpected(
            make_error(VaultErrorCode::Locked, "Vault is locked.")
        );
    }

    auto payload = serialize_vault_data(candidate);
    if (!payload) {
        return std::unexpected(payload.error());
    }

    auto sealed =
        seal_container(ContainerKind::Vault, payload->bytes(), *material_);
    if (!sealed) {
        return std::unexpected(sealed.error());
    }

    return store_.write_atomic(*sealed);
}

const domain::VaultData *VaultService::data() const noexcept {
    return state_ == VaultState::Unlocked ? &data_ : nullptr;
}

domain::VaultData *VaultService::mutable_data() noexcept {
    return state_ == VaultState::Unlocked ? &data_ : nullptr;
}

void VaultService::record_activity() {
    if (state_ == VaultState::Unlocked) {
        last_activity_ = now();
    }
}

bool VaultService::auto_lock_if_idle() {
    if (state_ != VaultState::Unlocked) {
        return false;
    }
    const std::uint32_t timeout = data_.settings.auto_lock_seconds;
    if (timeout == 0) {
        return false;
    }

    const auto current = now();
    if (current < last_activity_) {
        last_activity_ = current;
        return false;
    }
    if (current - last_activity_ >= std::chrono::seconds(timeout)) {
        lock();
        return true;
    }
    return false;
}

std::chrono::steady_clock::time_point VaultService::now() const {
    if (clock_) {
        return clock_();
    }
    return std::chrono::steady_clock::now();
}

} // namespace aus::desktop::application
