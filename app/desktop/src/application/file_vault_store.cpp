#include <aus/desktop/application/file_vault_store.hpp>

#include <aus/desktop/application/vault_crypto.hpp>

#include <fstream>
#include <string>
#include <system_error>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace aus::desktop::application {

namespace {

VaultError make_error(VaultErrorCode code, std::string message) {
    return VaultError{code, std::move(message)};
}

void remove_quietly(const std::filesystem::path &path) noexcept {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}

} // namespace

FileVaultStore::FileVaultStore(
    std::filesystem::path path,
    WriteFaultInjector fault_injector
)
    : path_{std::move(path)}
    , fault_injector_{std::move(fault_injector)} {}

bool FileVaultStore::exists() const noexcept {
    std::error_code error;
    const bool present = std::filesystem::exists(path_, error);
    return !error && present;
}

VaultResult<std::vector<std::uint8_t>> FileVaultStore::read() const {
    std::error_code error;
    if (!std::filesystem::exists(path_, error)) {
        if (error) {
            return std::unexpected(make_error(
                VaultErrorCode::IoError,
                "Failed to inspect vault path: " + error.message()
            ));
        }
        return std::unexpected(make_error(
            VaultErrorCode::VaultNotFound,
            "Vault file does not exist."
        ));
    }
    if (error) {
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Failed to inspect vault path: " + error.message()
        ));
    }

    std::ifstream input(path_, std::ios::binary | std::ios::ate);
    if (!input.is_open()) {
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Failed to open vault file for reading."
        ));
    }

    const std::streampos end_position = input.tellg();
    if (end_position < 0) {
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Failed to read vault file size."
        ));
    }
    const auto size = static_cast<std::uintmax_t>(end_position);
    if (size > kMaxContainerBytes) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidFormat,
            "Vault file is larger than the supported maximum."
        ));
    }

    input.seekg(0, std::ios::beg);
    if (!input) {
        return std::unexpected(
            make_error(VaultErrorCode::IoError, "Failed to seek vault file.")
        );
    }

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char *>(bytes.data()),
            static_cast<std::streamsize>(bytes.size())
        );
        if (!input ||
            input.gcount() != static_cast<std::streamsize>(bytes.size())) {
            return std::unexpected(make_error(
                VaultErrorCode::IoError,
                "Failed to read the complete vault file."
            ));
        }
    }
    return bytes;
}

VaultResult<void>
FileVaultStore::write_atomic(std::span<const std::uint8_t> bytes) const {
    if (path_.empty()) {
        return std::unexpected(
            make_error(VaultErrorCode::InvalidArgument, "Vault path is empty.")
        );
    }
    if (bytes.size() > kMaxContainerBytes) {
        return std::unexpected(make_error(
            VaultErrorCode::InvalidArgument,
            "Vault data is larger than the supported maximum."
        ));
    }

    if (path_.has_parent_path()) {
        std::error_code directory_error;
        std::filesystem::create_directories(
            path_.parent_path(),
            directory_error
        );
        if (directory_error) {
            return std::unexpected(make_error(
                VaultErrorCode::IoError,
                "Failed to create vault directory: " + directory_error.message()
            ));
        }
    }

    std::filesystem::path temp_path  = path_;
    temp_path                       += ".tmp";

    std::ofstream output(temp_path, std::ios::binary | std::ios::trunc);
    if (!output.is_open()) {
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Failed to open temporary vault file for writing."
        ));
    }
    if (!bytes.empty()) {
        output.write(
            reinterpret_cast<const char *>(bytes.data()),
            static_cast<std::streamsize>(bytes.size())
        );
    }
    output.flush();
    output.close();
    if (!output) {
        remove_quietly(temp_path);
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Failed to write temporary vault file."
        ));
    }

    if (fault_injector_ && fault_injector_(WriteFaultPoint::AfterTempWrite)) {
        remove_quietly(temp_path);
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Simulated write failure after temporary file creation."
        ));
    }

#if defined(_WIN32)
    if (!MoveFileExW(
            temp_path.c_str(),
            path_.c_str(),
            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH
        )) {
        const unsigned long error_code = GetLastError();
        remove_quietly(temp_path);
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Failed to replace vault file (Windows error " +
                std::to_string(error_code) + ")."
        ));
    }
#else
    std::error_code rename_error;
    std::filesystem::rename(temp_path, path_, rename_error);
    if (rename_error) {
        remove_quietly(temp_path);
        return std::unexpected(make_error(
            VaultErrorCode::IoError,
            "Failed to replace vault file: " + rename_error.message()
        ));
    }
#endif

    return {};
}

} // namespace aus::desktop::application
