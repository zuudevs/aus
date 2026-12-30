#pragma once

#include <aus/desktop/application/vault_error.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <vector>

namespace aus::desktop::application {

enum class WriteFaultPoint : std::uint8_t {
    AfterTempWrite,
};

using WriteFaultInjector = std::function<bool(WriteFaultPoint)>;

class FileVaultStore {
public:
    explicit FileVaultStore(
        std::filesystem::path path,
        WriteFaultInjector fault_injector = {}
    );

    [[nodiscard]] const std::filesystem::path &path() const noexcept {
        return path_;
    }

    [[nodiscard]] bool exists() const noexcept;
    [[nodiscard]] VaultResult<std::vector<std::uint8_t>> read() const;
    [[nodiscard]] VaultResult<void>
    write_atomic(std::span<const std::uint8_t> bytes) const;

private:
    std::filesystem::path path_;
    WriteFaultInjector fault_injector_;
};

} // namespace aus::desktop::application
