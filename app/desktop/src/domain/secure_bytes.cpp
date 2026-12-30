#include <aus/desktop/domain/secure_bytes.hpp>

#include <algorithm>
#include <memory>

#include <sodium.h>

namespace aus::desktop::domain {

SecureBytes::SecureBytes(std::span<const std::uint8_t> bytes) {
    assign(bytes);
}

SecureBytes::~SecureBytes() {
    wipe();
}

SecureBytes::SecureBytes(SecureBytes &&other) noexcept
    : data_{other.data_}
    , size_{other.size_} {
    other.data_ = nullptr;
    other.size_ = 0;
}

SecureBytes &SecureBytes::operator=(SecureBytes &&other) noexcept {
    if (this != &other) {
        wipe();
        data_       = other.data_;
        size_       = other.size_;
        other.data_ = nullptr;
        other.size_ = 0;
    }
    return *this;
}

SecureBytes SecureBytes::clone() const {
    return SecureBytes(bytes());
}

void SecureBytes::assign(std::span<const std::uint8_t> bytes) {
    if (bytes.empty()) {
        clear();
        return;
    }

    auto next = std::make_unique<std::uint8_t[]>(bytes.size());
    std::copy(bytes.begin(), bytes.end(), next.get());

    wipe();
    data_ = next.release();
    size_ = bytes.size();
}

void SecureBytes::clear() noexcept {
    wipe();
}

void SecureBytes::wipe() noexcept {
    if (data_ != nullptr) {
        if (size_ != 0) {
            sodium_memzero(data_, size_);
        }
        delete[] data_;
        data_ = nullptr;
        size_ = 0;
    }
}

} // namespace aus::desktop::domain
