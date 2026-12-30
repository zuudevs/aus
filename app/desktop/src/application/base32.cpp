#include <aus/desktop/application/base32.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include <sodium.h>

namespace aus::desktop::application {

namespace {

constexpr std::size_t kMaxDecodedBytes   = 64;
constexpr std::size_t kMaxDataCharacters = 103;

Base32Error
make_error(Base32ErrorCode code, std::size_t position, std::string message) {
    return Base32Error{code, position, std::move(message)};
}

int base32_value(unsigned char character) noexcept {
    if (character >= 'A' && character <= 'Z') {
        return static_cast<int>(character - 'A');
    }
    if (character >= 'a' && character <= 'z') {
        return static_cast<int>(character - 'a');
    }
    if (character >= '2' && character <= '7') {
        return static_cast<int>(character - '2') + 26;
    }
    return -1;
}

std::string describe_character(unsigned char value) {
    if (value >= 0x20U && value <= 0x7EU) {
        return "'" + std::string(1, static_cast<char>(value)) + "'";
    }
    constexpr char kHexDigits[] = "0123456789ABCDEF";
    std::string text            = "byte 0x";
    text.push_back(kHexDigits[(value >> 4U) & 0x0FU]);
    text.push_back(kHexDigits[value & 0x0FU]);
    return text;
}

std::uint8_t trailing_bits_mask(std::size_t data_characters) noexcept {
    switch (data_characters % 8U) {
    case 2:  return 0x03U;
    case 4:  return 0x0FU;
    case 5:  return 0x01U;
    case 7:  return 0x07U;
    default: return 0x00U;
    }
}

bool valid_data_length(std::size_t data_characters) noexcept {
    switch (data_characters % 8U) {
    case 0:
    case 2:
    case 4:
    case 5:
    case 7:  return true;
    default: return false;
    }
}

} // namespace

const char *base32_error_code_name(Base32ErrorCode code) noexcept {
    switch (code) {
    case Base32ErrorCode::Empty:               return "Empty";
    case Base32ErrorCode::InvalidCharacter:    return "InvalidCharacter";
    case Base32ErrorCode::InvalidPadding:      return "InvalidPadding";
    case Base32ErrorCode::InvalidLength:       return "InvalidLength";
    case Base32ErrorCode::NonZeroTrailingBits: return "NonZeroTrailingBits";
    case Base32ErrorCode::TooLong:             return "TooLong";
    }
    return "Unknown";
}

Base32Result decode_base32_secret(std::string_view input) {
    if (input.empty()) {
        return std::unexpected(make_error(
            Base32ErrorCode::Empty,
            0,
            "Base32 secret is empty. Enter a secret."
        ));
    }

    std::size_t data_characters        = 0;
    std::size_t padding_characters     = 0;
    bool seen_padding                  = false;
    std::size_t first_padding_position = 0;
    std::size_t last_data_position     = 0;
    unsigned char last_value           = 0;

    for (std::size_t index = 0; index < input.size(); ++index) {
        const auto character = static_cast<unsigned char>(input[index]);
        if (character == ' ') {
            continue;
        }
        const std::size_t position = index + 1U;
        if (character == '=') {
            if (!seen_padding) {
                seen_padding           = true;
                first_padding_position = position;
            }
            ++padding_characters;
            continue;
        }

        const int value = base32_value(character);
        if (value < 0) {
            return std::unexpected(make_error(
                Base32ErrorCode::InvalidCharacter,
                position,
                "Invalid Base32 character " + describe_character(character) +
                    " at position " + std::to_string(position) +
                    ". Use letters A-Z, digits 2-7, spaces, and '=' padding."
            ));
        }
        if (seen_padding) {
            return std::unexpected(make_error(
                Base32ErrorCode::InvalidPadding,
                position,
                "Invalid Base32 padding at position " +
                    std::to_string(position) +
                    ": data characters cannot follow '='."
            ));
        }

        ++data_characters;
        if (data_characters > kMaxDataCharacters) {
            return std::unexpected(make_error(
                Base32ErrorCode::TooLong,
                position,
                "Base32 secret is too long: decoded secret exceeds the maximum "
                "of " +
                    std::to_string(kMaxDecodedBytes) + " bytes."
            ));
        }
        last_data_position = position;
        last_value         = static_cast<unsigned char>(value);
    }

    if (data_characters == 0) {
        if (padding_characters != 0) {
            return std::unexpected(make_error(
                Base32ErrorCode::InvalidPadding,
                first_padding_position,
                "Invalid Base32 padding: the secret cannot contain only '=' "
                "characters."
            ));
        }
        return std::unexpected(make_error(
            Base32ErrorCode::Empty,
            0,
            "Base32 secret is empty. Enter a secret."
        ));
    }

    if (!valid_data_length(data_characters)) {
        return std::unexpected(make_error(
            Base32ErrorCode::InvalidLength,
            last_data_position,
            "Invalid Base32 secret length: " + std::to_string(data_characters) +
                " data characters cannot encode whole bytes."
        ));
    }

    if (seen_padding) {
        const std::size_t remainder = data_characters % 8U;
        const std::size_t expected_padding =
            remainder == 0 ? 0U : 8U - remainder;
        if (padding_characters != expected_padding) {
            std::string message;
            if (expected_padding == 0) {
                message =
                    "Invalid Base32 padding: unexpected '=' characters because "
                    "the data length is already a multiple of 8.";
            } else {
                message = "Invalid Base32 padding: expected " +
                          std::to_string(expected_padding) +
                          " '=' characters, found " +
                          std::to_string(padding_characters) + ".";
            }
            return std::unexpected(make_error(
                Base32ErrorCode::InvalidPadding,
                first_padding_position,
                std::move(message)
            ));
        }
    }

    const std::uint8_t mask = trailing_bits_mask(data_characters);
    if ((last_value & mask) != 0U) {
        return std::unexpected(make_error(
            Base32ErrorCode::NonZeroTrailingBits,
            last_data_position,
            "Invalid Base32 secret: non-zero trailing bits at position " +
                std::to_string(last_data_position) +
                ". Check the final character of the secret."
        ));
    }

    const std::size_t decoded_size = (data_characters * 5U) / 8U;
    if (decoded_size > kMaxDecodedBytes) {
        return std::unexpected(make_error(
            Base32ErrorCode::TooLong,
            last_data_position,
            "Base32 secret is too long: decoded secret exceeds the maximum "
            "of " +
                std::to_string(kMaxDecodedBytes) + " bytes."
        ));
    }

    std::array<std::uint8_t, kMaxDecodedBytes> decoded{};
    std::uint32_t bit_buffer = 0;
    unsigned bit_count       = 0;
    std::size_t decoded_len  = 0;

    for (const char raw_character : input) {
        const auto character = static_cast<unsigned char>(raw_character);
        if (character == ' ') {
            continue;
        }
        if (character == '=') {
            break;
        }
        const int value = base32_value(character);
        bit_buffer  = (bit_buffer << 5U) | static_cast<std::uint32_t>(value);
        bit_count  += 5U;
        while (bit_count >= 8U) {
            bit_count -= 8U;
            decoded[decoded_len] =
                static_cast<std::uint8_t>((bit_buffer >> bit_count) & 0xFFU);
            ++decoded_len;
        }
    }

    domain::SecureBytes secret(
        std::span<const std::uint8_t>(decoded.data(), decoded_len)
    );
    sodium_memzero(decoded.data(), decoded.size());
    return secret;
}

} // namespace aus::desktop::application
