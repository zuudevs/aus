#pragma once

#if defined(__wasm__) || defined(__wasm32__) || defined(__wasm64__)
#define TOTP_API extern "C" __attribute__((visibility("default")))
#elif defined(_WIN32) || defined(_WIN64)
#if defined(TOTP_BUILD_SHARED)
#define TOTP_API extern "C" __declspec(dllexport)
#else
#define TOTP_API extern "C" __declspec(dllimport)
#endif
#else
#define TOTP_API extern "C" __attribute__((visibility("default")))
#endif

using size_t   = __SIZE_TYPE__;
using byte_t   = unsigned char;
using uint32_t = unsigned int;
using uint64_t = unsigned long long;

constexpr size_t kMaxRawKeySize  = 64;
constexpr size_t kMaxBase32Size  = ((kMaxRawKeySize + 4) / 5) * 8;
constexpr uint32_t kMinOTPDigits = 6U;
constexpr uint32_t kMaxOTPDigits = 8U;

constexpr uint32_t kStatusOK              = 0U;
constexpr uint32_t kStatusErrInvalidLen   = 1U;
constexpr uint32_t kStatusErrInvalidParam = 2U;

struct TOTPSlot {
    byte_t raw_secret[kMaxRawKeySize];
    byte_t b32_out[kMaxBase32Size];
    byte_t otp_out[kMaxOTPDigits];
    uint32_t b32_len;
    uint32_t status;
};

/**
 * @brief Single-pass Base32 encoding and TOTP-SHA1 generation using a strict
 * slot contract.
 *
 * Reads raw secret bytes from `slot->raw_secret[0..secret_len)` and writes:
 * - Padded RFC 4648 Base32 ASCII to `slot->b32_out[0..slot->b32_len)`
 * - Zero-padded ASCII OTP digits to `slot->otp_out[0..digits)`
 * - Status code to `slot->status` (`kStatusOK`, `kStatusErrInvalidLen`, or
 * `kStatusErrInvalidParam`)
 *
 * Thread-safe when each concurrent caller operates on a distinct `TOTPSlot`.
 *
 * @param slot       Pointer to caller-owned `TOTPSlot`. Ignored if `nullptr`.
 * @param secret_len Number of valid raw bytes in `slot->raw_secret` (`[1,
 * kMaxRawKeySize]`).
 * @param unix_time  Current Unix timestamp in seconds.
 * @param time_step  Time step period in seconds (must be non-zero; RFC 6238
 * default is `30`).
 * @param digits     Number of OTP digits (`kMinOTPDigits`..`kMaxOTPDigits`).
 */
TOTP_API void ProcessTOTP_SHA1(
    TOTPSlot *slot,
    size_t secret_len,
    uint64_t unix_time,
    uint32_t time_step,
    uint32_t digits
) noexcept;

/**
 * @brief Single-pass Base32 encoding and TOTP-SHA256 generation using a strict
 * slot contract.
 *
 * Reads raw secret bytes from `slot->raw_secret[0..secret_len)` and writes:
 * - Padded RFC 4648 Base32 ASCII to `slot->b32_out[0..slot->b32_len)`
 * - Zero-padded ASCII OTP digits to `slot->otp_out[0..digits)`
 * - Status code to `slot->status` (`kStatusOK`, `kStatusErrInvalidLen`, or
 * `kStatusErrInvalidParam`)
 *
 * Thread-safe when each concurrent caller operates on a distinct `TOTPSlot`.
 *
 * @param slot       Pointer to caller-owned `TOTPSlot`. Ignored if `nullptr`.
 * @param secret_len Number of valid raw bytes in `slot->raw_secret` (`[1,
 * kMaxRawKeySize]`).
 * @param unix_time  Current Unix timestamp in seconds.
 * @param time_step  Time step period in seconds (must be non-zero; RFC 6238
 * default is `30`).
 * @param digits     Number of OTP digits (`kMinOTPDigits`..`kMaxOTPDigits`).
 */
TOTP_API void ProcessTOTP_SHA256(
    TOTPSlot *slot,
    size_t secret_len,
    uint64_t unix_time,
    uint32_t time_step,
    uint32_t digits
) noexcept;

/**
 * @brief Single-pass Base32 encoding and TOTP-SHA512 generation using a strict
 * slot contract.
 */
TOTP_API void ProcessTOTP_SHA512(
    TOTPSlot *slot,
    size_t secret_len,
    uint64_t unix_time,
    uint32_t time_step,
    uint32_t digits
) noexcept;

/**
 * @brief Returns a pointer to the default single-slot linear memory buffer.
 *
 * @return Pointer to `__linear_memory__`.
 */
TOTP_API TOTPSlot *GetLinearMemoryPtr() noexcept;

/**
 * @brief Returns the byte size of one `TOTPSlot` contract instance.
 *
 * @return `sizeof(TOTPSlot)` (184 bytes).
 */
TOTP_API size_t GetLinearMemorySize() noexcept;