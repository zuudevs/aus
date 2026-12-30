#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace aus::desktop::domain {

/// Wipes its storage before releasing it. Move-only to avoid accidental copies.
class SecureBytes {
public:
    SecureBytes() noexcept = default;
    explicit SecureBytes(std::span<const std::uint8_t> bytes);
    ~SecureBytes();

    SecureBytes(const SecureBytes &)            = delete;
    SecureBytes &operator=(const SecureBytes &) = delete;
    SecureBytes(SecureBytes &&other) noexcept;
    SecureBytes &operator=(SecureBytes &&other) noexcept;

    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    [[nodiscard]] std::span<const std::uint8_t> bytes() const noexcept {
        return {data_, size_};
    }

    [[nodiscard]] std::span<std::uint8_t> mutable_bytes() noexcept {
        return {data_, size_};
    }

    /// Explicit deep copy into another secure buffer (for transactional edits).
    [[nodiscard]] SecureBytes clone() const;

    void assign(std::span<const std::uint8_t> bytes);
    void clear() noexcept;

private:
    void wipe() noexcept;

    std::uint8_t *data_{nullptr};
    std::size_t size_{0};
};

} // namespace aus::desktop::domain
