#pragma once

#include <aus/desktop/domain/secure_bytes.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>

namespace aus::desktop::application {

enum class Base32ErrorCode : std::uint8_t {
    Empty,
    InvalidCharacter,
    InvalidPadding,
    InvalidLength,
    NonZeroTrailingBits,
    TooLong,
};

struct Base32Error {
    Base32ErrorCode code{Base32ErrorCode::Empty};
    /// One-based position in the original input, or zero when not applicable.
    std::size_t position{0};
    std::string message;
};

using Base32Result = std::expected<domain::SecureBytes, Base32Error>;

[[nodiscard]] const char *base32_error_code_name(Base32ErrorCode code) noexcept;

/// Decodes a TOTP Base32 secret into a secure buffer.
///
/// Input is case-insensitive, ASCII spaces are ignored, and optional RFC 4648
/// padding is accepted when it matches the encoded length. Invalid characters,
/// malformed padding, non-zero trailing bits, and decoded lengths outside
/// 1-64 bytes are rejected with a descriptive error.
[[nodiscard]] Base32Result decode_base32_secret(std::string_view input);

} // namespace aus::desktop::application
