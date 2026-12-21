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

/**
 * @file totp.cpp
 * @brief Freestanding, zero-dependency Base32 (RFC 4648), SHA-1/SHA-256/SHA-512
 * (FIPS 180-4), HMAC-SHA1/HMAC-SHA256/HMAC-SHA512 (RFC 2104), and TOTP (RFC
 * 6238) implementation using a strict fixed-layout memory slot contract.
 */

using size_t   = __SIZE_TYPE__;
using byte_t   = unsigned char;
using uint32_t = unsigned int;
using uint64_t = unsigned long long;

#if TOTP >= 20261221

/* ============================================================================
 * Common Bitwise & Endianness Helpers
 * ========================================================================= */

/** @brief Number of bytes per 32-bit word. */
constexpr size_t kWordBytes32 = 4;

/** @brief Number of bits per 32-bit word. */
constexpr unsigned kWordBits32 = 32U;

/** @brief Number of bits per byte. */
constexpr size_t kBitsPerByte = 8;

/** @brief Bitmask to extract a single byte (8 bits). */
constexpr uint32_t kByteMask = 0xFFU;

/**
 * @brief Performs a 32-bit circular left rotation.
 *
 * @param x Value to rotate.
 * @param n Number of bit positions to rotate left (must be in `[1, 31]`).
 * @return Rotated 32-bit unsigned integer.
 */
static constexpr uint32_t rotl32(uint32_t x, unsigned n) noexcept {
    return (x << n) | (x >> (kWordBits32 - n));
}

/**
 * @brief Performs a 32-bit circular right rotation.
 *
 * @param x Value to rotate.
 * @param n Number of bit positions to rotate right (must be in `[1, 31]`).
 * @return Rotated 32-bit unsigned integer.
 */
static constexpr uint32_t rotr32(uint32_t x, unsigned n) noexcept {
    return (x >> n) | (x << (kWordBits32 - n));
}

/**
 * @brief Reads a 32-bit unsigned integer in big-endian byte order.
 *
 * @param p Pointer to at least `kWordBytes32` bytes.
 * @return Decoded 32-bit unsigned integer.
 */
static constexpr uint32_t read_be32(const byte_t *p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

/**
 * @brief Writes a 32-bit unsigned integer in big-endian byte order.
 *
 * @param p Pointer to destination buffer of at least `kWordBytes32` bytes.
 * @param v 32-bit unsigned integer to serialize.
 */
static constexpr void write_be32(byte_t *p, uint32_t v) noexcept {
    p[0] = static_cast<byte_t>((v >> 24) & kByteMask);
    p[1] = static_cast<byte_t>((v >> 16) & kByteMask);
    p[2] = static_cast<byte_t>((v >> 8) & kByteMask);
    p[3] = static_cast<byte_t>(v & kByteMask);
}

/**
 * @brief Serializes a 64-bit unsigned integer into big-endian byte order.
 *
 * @param p Pointer to destination buffer of at least 8 bytes.
 * @param v 64-bit unsigned integer to serialize.
 */
static constexpr void write_be64(byte_t *p, uint64_t v) noexcept {
    p[0] = static_cast<byte_t>((v >> 56) & kByteMask);
    p[1] = static_cast<byte_t>((v >> 48) & kByteMask);
    p[2] = static_cast<byte_t>((v >> 40) & kByteMask);
    p[3] = static_cast<byte_t>((v >> 32) & kByteMask);
    p[4] = static_cast<byte_t>((v >> 24) & kByteMask);
    p[5] = static_cast<byte_t>((v >> 16) & kByteMask);
    p[6] = static_cast<byte_t>((v >> 8) & kByteMask);
    p[7] = static_cast<byte_t>(v & kByteMask);
}

/* ============================================================================
 * Linear Memory Slot Contract
 * ========================================================================= */

/** @brief Maximum raw secret, key, or digest size in bytes (accommodates SHA-1,
 * SHA-256, and SHA-512). */
constexpr size_t kMaxRawKeySize = 64;

/** @brief Maximum padded Base32 length in bytes for `kMaxRawKeySize` (104
 * bytes). */
constexpr size_t kMaxBase32Size = ((kMaxRawKeySize + 4) / 5) * 8;

/** @brief Minimum supported TOTP output digits (RFC 4226). */
constexpr uint32_t kMinOTPDigits = 6U;

/** @brief Maximum supported TOTP output digits (RFC 4226). */
constexpr uint32_t kMaxOTPDigits = 8U;

/** @brief Status codes written to `TOTPSlot::status`. */
constexpr uint32_t kStatusOK              = 0U;
constexpr uint32_t kStatusErrInvalidLen   = 1U;
constexpr uint32_t kStatusErrInvalidParam = 2U;

/**
 * @brief Fixed-size per-slot memory contract for single-pass Base32 + TOTP
 * execution.
 *
 * Layout (184 bytes, zero padding):
 * - `[0,   64)`  : `raw_secret` (input, up to 64 bytes)
 * - `[64,  168)` : `b32_out` (output, padded RFC 4648 Base32 ASCII, up to 104
 * bytes)
 * - `[168, 176)` : `otp_out` (output, zero-padded ASCII OTP digits, 6..8 bytes)
 * - `[176, 180)` : `b32_len` (output, valid byte count in `b32_out`)
 * - `[180, 184)` : `status` (output, `kStatusOK` or error code)
 *
 * Multi-threaded callers scale this contract by passing distinct pointers into
 * a contiguous `TOTPSlot[]` array (`slot_ptr + thread_idx`).
 */
struct TOTPSlot {
    byte_t raw_secret[kMaxRawKeySize];
    byte_t b32_out[kMaxBase32Size];
    byte_t otp_out[kMaxOTPDigits];
    uint32_t b32_len;
    uint32_t status;
};

static_assert(
    sizeof(TOTPSlot) ==
        kMaxRawKeySize + kMaxBase32Size + kMaxOTPDigits + (2 * kWordBytes32),
    "Unexpected padding in TOTPSlot"
);

/** @brief Default single-slot linear memory instance for single-threaded/WASM
 * callers.
 */
static inline TOTPSlot
    __linear_memory__{}; // NOLINT(bugprone-reserved-identifier)

/* ============================================================================
 * Base32 (RFC 4648)
 * ========================================================================= */

/** @brief Bitmask to extract a 5-bit Base32 symbol value. */
constexpr uint64_t kBase32Mask = 0x1FULL;

/** @brief Padding character used in RFC 4648 Base32. */
constexpr byte_t kBase32PadChar = '=';

/**
 * @brief Converts a 5-bit value to its corresponding RFC 4648 Base32 ASCII
 * character.
 *
 * Uses branchless arithmetic to avoid lookup table memory loads:
 * - Values `[0, 25]` map to `'A'`–`'Z'`.
 * - Values `[26, 31]` map to `'2'`–`'7'`.
 *
 * @param v 5-bit unsigned value in the range `[0, 31]`.
 * @return Corresponding Base32 ASCII character.
 */
static constexpr byte_t to_b32(byte_t v) noexcept {
    return static_cast<byte_t>(v + 'A' - (v > 25 ? 41 : 0));
}

/**
 * @brief Encodes raw bytes into padded RFC 4648 Base32.
 *
 * Output is always padded with `kBase32PadChar` (`'='`) to a multiple of 8
 * bytes.
 *
 * Common TOTP secret sizes:
 * - SHA-1 (20 bytes)   -> 32 output bytes (no padding)
 * - SHA-256 (32 bytes) -> 56 output bytes (4 `'='` padding bytes)
 * - SHA-512 (64 bytes) -> 104 output bytes (1 `'='` padding byte)
 *
 * @param in     Pointer to raw input bytes.
 * @param in_len Number of input bytes to encode. Must be in `[1,
 * kMaxRawKeySize]`.
 * @param out    Destination buffer of at least `kMaxBase32Size` bytes.
 * @return Number of Base32 bytes written to @p out, or `0` on invalid @p
 * in_len.
 */
static constexpr size_t
encode_base32_raw(const byte_t *in, size_t in_len, byte_t *out) noexcept {
    if (in_len == 0 || in_len > kMaxRawKeySize)
        return 0;

    size_t i = 0;
    size_t o = 0;

    // 1. Hot loop: encode each full 5-byte (40-bit) block into 8 Base32
    // characters.
    while (i + 5 <= in_len) {
        const uint64_t block = (static_cast<uint64_t>(in[i]) << 32) |
                               (static_cast<uint64_t>(in[i + 1]) << 24) |
                               (static_cast<uint64_t>(in[i + 2]) << 16) |
                               (static_cast<uint64_t>(in[i + 3]) << 8) |
                               static_cast<uint64_t>(in[i + 4]);

        out[o + 0] = to_b32(static_cast<byte_t>((block >> 35) & kBase32Mask));
        out[o + 1] = to_b32(static_cast<byte_t>((block >> 30) & kBase32Mask));
        out[o + 2] = to_b32(static_cast<byte_t>((block >> 25) & kBase32Mask));
        out[o + 3] = to_b32(static_cast<byte_t>((block >> 20) & kBase32Mask));
        out[o + 4] = to_b32(static_cast<byte_t>((block >> 15) & kBase32Mask));
        out[o + 5] = to_b32(static_cast<byte_t>((block >> 10) & kBase32Mask));
        out[o + 6] = to_b32(static_cast<byte_t>((block >> 5) & kBase32Mask));
        out[o + 7] = to_b32(static_cast<byte_t>(block & kBase32Mask));

        i += 5;
        o += 8;
    }

    // 2. Trailing bytes (1..4 bytes) with '=' padding to fill an 8-character
    // block.
    const size_t rem = in_len - i;
    if (rem > 0) {
        uint64_t block = static_cast<uint64_t>(in[i]) << 32;
        if (rem >= 2)
            block |= static_cast<uint64_t>(in[i + 1]) << 24;
        if (rem >= 3)
            block |= static_cast<uint64_t>(in[i + 2]) << 16;
        if (rem >= 4)
            block |= static_cast<uint64_t>(in[i + 3]) << 8;

        out[o + 0] = to_b32(static_cast<byte_t>((block >> 35) & kBase32Mask));
        out[o + 1] = to_b32(static_cast<byte_t>((block >> 30) & kBase32Mask));

        if (rem == 1) {
            out[o + 2] = out[o + 3] = out[o + 4] = out[o + 5] = out[o + 6] =
                out[o + 7]                                    = kBase32PadChar;
        } else if (rem == 2) {
            out[o + 2] =
                to_b32(static_cast<byte_t>((block >> 25) & kBase32Mask));
            out[o + 3] =
                to_b32(static_cast<byte_t>((block >> 20) & kBase32Mask));
            out[o + 4] = out[o + 5] = out[o + 6] = out[o + 7] = kBase32PadChar;
        } else if (rem == 3) {
            out[o + 2] =
                to_b32(static_cast<byte_t>((block >> 25) & kBase32Mask));
            out[o + 3] =
                to_b32(static_cast<byte_t>((block >> 20) & kBase32Mask));
            out[o + 4] =
                to_b32(static_cast<byte_t>((block >> 15) & kBase32Mask));
            out[o + 5] = out[o + 6] = out[o + 7] = kBase32PadChar;
        } else { // rem == 4
            out[o + 2] =
                to_b32(static_cast<byte_t>((block >> 25) & kBase32Mask));
            out[o + 3] =
                to_b32(static_cast<byte_t>((block >> 20) & kBase32Mask));
            out[o + 4] =
                to_b32(static_cast<byte_t>((block >> 15) & kBase32Mask));
            out[o + 5] =
                to_b32(static_cast<byte_t>((block >> 10) & kBase32Mask));
            out[o + 6] =
                to_b32(static_cast<byte_t>((block >> 5) & kBase32Mask));
            out[o + 7] = kBase32PadChar;
        }

        o += 8;
    }

    return o;
}

/* ============================================================================
 * SHA-1 (FIPS 180-4)
 * ========================================================================= */

/** @brief Number of 32-bit words in the SHA-1 internal state. */
constexpr size_t kSHA1StateWords = 5;

/** @brief SHA-1 input block size in bytes (512 bits). */
constexpr size_t kSHA1BlockSize = 64;

/** @brief SHA-1 message digest output size in bytes (160 bits). */
constexpr size_t kSHA1DigestSize = 20;

/** @brief Byte threshold in the final block requiring an extra padding block
 * (64 - 8). */
constexpr size_t kSHA1PaddingThreshold = 56;

/** @brief SHA-1 initial padding byte marker (`10000000` in binary). */
constexpr byte_t kSHA1PadMarker = 0x80;

/** @brief Initial SHA-1 hash state registers (FIPS 180-4). */
constexpr uint32_t kSHA1Register[kSHA1StateWords] = {
    0x67452301U,
    0xEFCDAB89U,
    0x98BADCFEU,
    0x10325476U,
    0xC3D2E1F0U,
};

/** @brief SHA-1 round constant for rounds 0..19. */
constexpr uint32_t kSHA1RoundConst0 = 0x5A827999U;

/** @brief SHA-1 round constant for rounds 20..39. */
constexpr uint32_t kSHA1RoundConst1 = 0x6ED9EBA1U;

/** @brief SHA-1 round constant for rounds 40..59. */
constexpr uint32_t kSHA1RoundConst2 = 0x8F1BBCDCU;

/** @brief SHA-1 round constant for rounds 60..79. */
constexpr uint32_t kSHA1RoundConst3 = 0xCA62C1D6U;

/** @brief Bit widths used for 32-bit left rotations in SHA-1. */
constexpr unsigned kSHA1RotSchedule = 1U;
constexpr unsigned kSHA1RotA        = 5U;
constexpr unsigned kSHA1RotB        = 30U;

/**
 * @brief Processes a single 64-byte block and updates the SHA-1 state registers
 * (5x unrolled).
 *
 * Uses a 16-word rolling message schedule and unrolls 5 rounds per iteration
 * to match the 5-word state rotation cycle without register shuffling or
 * per-round branches.
 *
 * @param h     Mutable SHA-1 state array of length `kSHA1StateWords`.
 * @param block Input message block of length `kSHA1BlockSize`.
 */
static void sha1_process_block(
    uint32_t h[kSHA1StateWords],
    const byte_t block[kSHA1BlockSize]
) noexcept {
    constexpr size_t kWindowWords = kSHA1BlockSize / kWordBytes32; // 16
    uint32_t w[kWindowWords]{};

    for (size_t i = 0; i < kWindowWords; ++i) {
        w[i] = read_be32(block + i * kWordBytes32);
    }

    auto expand = [&w](size_t i) noexcept -> uint32_t {
        return w[i] = rotl32(
                   w[(i + 13U) & 15U] ^ w[(i + 8U) & 15U] ^ w[(i + 2U) & 15U] ^
                       w[i],
                   kSHA1RotSchedule
               );
    };

    auto round_ch = [](uint32_t a,
                       uint32_t &b,
                       uint32_t c,
                       uint32_t d,
                       uint32_t &e,
                       uint32_t wt) noexcept {
        e += rotl32(a, kSHA1RotA) + ((b & c) | ((~b) & d)) + kSHA1RoundConst0 +
             wt;
        b  = rotl32(b, kSHA1RotB);
    };

    auto round_par = [](uint32_t a,
                        uint32_t &b,
                        uint32_t c,
                        uint32_t d,
                        uint32_t &e,
                        uint32_t k,
                        uint32_t wt) noexcept {
        e += rotl32(a, kSHA1RotA) + (b ^ c ^ d) + k + wt;
        b  = rotl32(b, kSHA1RotB);
    };

    auto round_maj = [](uint32_t a,
                        uint32_t &b,
                        uint32_t c,
                        uint32_t d,
                        uint32_t &e,
                        uint32_t wt) noexcept {
        e += rotl32(a, kSHA1RotA) + ((b & c) | (b & d) | (c & d)) +
             kSHA1RoundConst2 + wt;
        b  = rotl32(b, kSHA1RotB);
    };

    uint32_t a = h[0];
    uint32_t b = h[1];
    uint32_t c = h[2];
    uint32_t d = h[3];
    uint32_t e = h[4];

    // Rounds 0..14
    for (size_t t = 0; t < 15; t += 5) {
        round_ch(a, b, c, d, e, w[t + 0]);
        round_ch(e, a, b, c, d, w[t + 1]);
        round_ch(d, e, a, b, c, w[t + 2]);
        round_ch(c, d, e, a, b, w[t + 3]);
        round_ch(b, c, d, e, a, w[t + 4]);
    }

    // Rounds 15..19 (transitions from loaded window to rolling schedule)
    round_ch(a, b, c, d, e, w[15]);
    round_ch(e, a, b, c, d, expand(0U));
    round_ch(d, e, a, b, c, expand(1U));
    round_ch(c, d, e, a, b, expand(2U));
    round_ch(b, c, d, e, a, expand(3U));

    // Rounds 20..39
    for (size_t t = 20; t < 40; t += 5) {
        round_par(a, b, c, d, e, kSHA1RoundConst1, expand((t + 0) & 15U));
        round_par(e, a, b, c, d, kSHA1RoundConst1, expand((t + 1) & 15U));
        round_par(d, e, a, b, c, kSHA1RoundConst1, expand((t + 2) & 15U));
        round_par(c, d, e, a, b, kSHA1RoundConst1, expand((t + 3) & 15U));
        round_par(b, c, d, e, a, kSHA1RoundConst1, expand((t + 4) & 15U));
    }

    // Rounds 40..59
    for (size_t t = 40; t < 60; t += 5) {
        round_maj(a, b, c, d, e, expand((t + 0) & 15U));
        round_maj(e, a, b, c, d, expand((t + 1) & 15U));
        round_maj(d, e, a, b, c, expand((t + 2) & 15U));
        round_maj(c, d, e, a, b, expand((t + 3) & 15U));
        round_maj(b, c, d, e, a, expand((t + 4) & 15U));
    }

    // Rounds 60..79
    for (size_t t = 60; t < 80; t += 5) {
        round_par(a, b, c, d, e, kSHA1RoundConst3, expand((t + 0) & 15U));
        round_par(e, a, b, c, d, kSHA1RoundConst3, expand((t + 1) & 15U));
        round_par(d, e, a, b, c, kSHA1RoundConst3, expand((t + 2) & 15U));
        round_par(c, d, e, a, b, kSHA1RoundConst3, expand((t + 3) & 15U));
        round_par(b, c, d, e, a, kSHA1RoundConst3, expand((t + 4) & 15U));
    }

    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

/**
 * @brief Computes the SHA-1 (FIPS 180-4) message digest of an input byte
 * buffer.
 *
 * Pure and thread-safe: operates solely on caller-provided buffers with no
 * dynamic allocation or global mutable state.
 *
 * @param data Pointer to the input byte sequence.
 * @param len  Length of the input byte sequence in bytes.
 * @param out  Destination buffer of length `kSHA1DigestSize` (20 bytes).
 */
static void hash_sha1(
    const byte_t *data,
    size_t len,
    byte_t out[kSHA1DigestSize]
) noexcept {
    uint32_t h[kSHA1StateWords] = {
        kSHA1Register[0],
        kSHA1Register[1],
        kSHA1Register[2],
        kSHA1Register[3],
        kSHA1Register[4],
    };

    size_t i = 0;
    while (i + kSHA1BlockSize <= len) {
        sha1_process_block(h, data + i);
        i += kSHA1BlockSize;
    }

    byte_t tail[kSHA1BlockSize]{};
    const size_t rem = len - i;
    for (size_t j = 0; j < rem; ++j) {
        tail[j] = data[i + j];
    }
    tail[rem] = kSHA1PadMarker;

    if (rem >= kSHA1PaddingThreshold) {
        sha1_process_block(h, tail);
        for (size_t j = 0; j < kSHA1PaddingThreshold; ++j) {
            tail[j] = 0;
        }
    }

    const uint64_t bit_len = static_cast<uint64_t>(len) * kBitsPerByte;
    write_be64(tail + kSHA1PaddingThreshold, bit_len);
    sha1_process_block(h, tail);

    for (size_t j = 0; j < kSHA1StateWords; ++j) {
        write_be32(out + j * kWordBytes32, h[j]);
    }
}

/* ============================================================================
 * SHA-256 (FIPS 180-4)
 * ========================================================================= */

/** @brief Number of 32-bit words in the SHA-256 internal state. */
constexpr size_t kSHA256StateWords = 8;

/** @brief SHA-256 input block size in bytes (512 bits). */
constexpr size_t kSHA256BlockSize = 64;

/** @brief SHA-256 message digest output size in bytes (256 bits). */
constexpr size_t kSHA256DigestSize = 32;

/** @brief Number of compression rounds in SHA-256. */
constexpr size_t kSHA256Rounds = 64;

/** @brief Byte threshold in the final block requiring an extra padding block
 * (64 - 8). */
constexpr size_t kSHA256PaddingThreshold = 56;

/** @brief SHA-256 initial padding byte marker (`10000000` in binary). */
constexpr byte_t kSHA256PadMarker = 0x80;

/** @brief Minimal 128-bit unsigned integer for compile-time cube-root
 * derivation. */
struct U128 {
    uint64_t hi;
    uint64_t lo;
};

static constexpr U128 u128_add(U128 a, U128 b) noexcept {
    const uint64_t lo    = a.lo + b.lo;
    const uint64_t carry = (lo < a.lo) ? 1ULL : 0ULL;
    return {a.hi + b.hi + carry, lo};
}

static constexpr U128 u128_sub(U128 a, U128 b) noexcept {
    const uint64_t borrow = (a.lo < b.lo) ? 1ULL : 0ULL;
    return {a.hi - b.hi - borrow, a.lo - b.lo};
}

static constexpr U128 u128_shl(U128 a, unsigned s) noexcept {
    return {(a.hi << s) | (a.lo >> (64U - s)), a.lo << s};
}

static constexpr bool u128_ge(U128 a, U128 b) noexcept {
    return (a.hi > b.hi) || (a.hi == b.hi && a.lo >= b.lo);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
static constexpr U128 u128_mul_u64(uint64_t a, uint64_t b) noexcept {
    const uint64_t a_lo = a & 0xFFFFFFFFULL;
    const uint64_t a_hi = a >> 32U;
    const uint64_t b_lo = b & 0xFFFFFFFFULL;
    const uint64_t b_hi = b >> 32U;

    const uint64_t p0 = a_lo * b_lo;
    const uint64_t p1 = a_lo * b_hi;
    const uint64_t p2 = a_hi * b_lo;
    const uint64_t p3 = a_hi * b_hi;

    const uint64_t mid =
        (p0 >> 32U) + (p1 & 0xFFFFFFFFULL) + (p2 & 0xFFFFFFFFULL);
    const uint64_t lo = (mid << 32U) | (p0 & 0xFFFFFFFFULL);
    const uint64_t hi = p3 + (p1 >> 32U) + (p2 >> 32U) + (mid >> 32U);
    return {hi, lo};
}

static constexpr bool is_prime(uint32_t n) noexcept {
    if (n < 2U)
        return false;
    for (uint32_t d = 2U; d * d <= n; ++d) {
        if ((n % d) == 0U)
            return false;
    }
    return true;
}

/**
 * @brief Computes the first 32 fractional bits of sqrt(n) using exact integer
 * arithmetic.
 *
 * @param n Positive integer operand.
 * @return Truncated 32-bit fractional part of sqrt(n).
 */
static constexpr uint32_t frac_sqrt_u32(uint32_t n) noexcept {
    uint64_t r = 0;
    while ((r + 1ULL) * (r + 1ULL) <= n) {
        ++r;
    }
    uint64_t rem  = n - (r * r);
    uint64_t root = r;

    for (unsigned i = 0; i < kWordBits32; ++i) {
        rem                  <<= 2U;
        const uint64_t trial   = (root << 2U) + 1ULL;
        root                 <<= 1U;
        if (rem >= trial) {
            rem  -= trial;
            root |= 1ULL;
        }
    }
    return static_cast<uint32_t>(root);
}

/**
 * @brief Computes the first 32 fractional bits of cbrt(n) using exact integer
 * arithmetic.
 *
 * @param n Positive integer operand.
 * @return Truncated 32-bit fractional part of cbrt(n).
 */
static constexpr uint32_t frac_cbrt_u32(uint32_t n) noexcept {
    uint64_t r = 0;
    while ((r + 1ULL) * (r + 1ULL) * (r + 1ULL) <= n) {
        ++r;
    }
    U128 rem{0ULL, static_cast<uint64_t>(n) - (r * r * r)};
    uint64_t root = r;

    for (unsigned i = 0; i < kWordBits32; ++i) {
        rem = u128_shl(rem, 3U);

        const U128 r2    = u128_mul_u64(root, root);
        const U128 t12   = u128_add(u128_shl(r2, 3U), u128_shl(r2, 2U));
        const U128 t6    = {0ULL, (root << 2U) + (root << 1U)};
        const U128 trial = u128_add(u128_add(t12, t6), {0ULL, 1ULL});

        root <<= 1U;
        if (u128_ge(rem, trial)) {
            rem   = u128_sub(rem, trial);
            root |= 1ULL;
        }
    }
    return static_cast<uint32_t>(root);
}

/** @brief Container for initial SHA-256 hash state words. */
struct SHA256StateInit {
    uint32_t v[kSHA256StateWords];
};

/** @brief Container for SHA-256 per-round constants. */
struct SHA256RoundConsts {
    uint32_t v[kSHA256Rounds];
};

/** @brief Derives initial SHA-256 state words from the first 8 primes at
 * compile time. */
static constexpr SHA256StateInit make_sha256_init_state() noexcept {
    SHA256StateInit out{};
    size_t idx = 0;
    for (uint32_t n = 2U; idx < kSHA256StateWords; ++n) {
        if (is_prime(n)) {
            out.v[idx++] = frac_sqrt_u32(n);
        }
    }
    return out;
}

/** @brief Derives SHA-256 round constants from the first 64 primes at compile
 * time. */
static constexpr SHA256RoundConsts make_sha256_round_consts() noexcept {
    SHA256RoundConsts out{};
    size_t idx = 0;
    for (uint32_t n = 2U; idx < kSHA256Rounds; ++n) {
        if (is_prime(n)) {
            out.v[idx++] = frac_cbrt_u32(n);
        }
    }
    return out;
}

/** @brief Initial SHA-256 state registers (evaluated at compile time). */
constexpr SHA256StateInit kSHA256Register = make_sha256_init_state();

/** @brief SHA-256 round constants for rounds 0..63 (evaluated at compile time).
 */
constexpr SHA256RoundConsts kSHA256RoundConst = make_sha256_round_consts();

/**
 * @brief Processes a single 64-byte block and updates the SHA-256 state
 * registers (8x unrolled).
 *
 * Uses a 16-word rolling message schedule and unrolls 8 rounds per iteration
 * to match the 8-word state rotation cycle without register shuffling.
 *
 * @param h     Mutable SHA-256 state array of length `kSHA256StateWords`.
 * @param block Input message block of length `kSHA256BlockSize`.
 */
static void sha256_process_block(
    uint32_t h[kSHA256StateWords],
    const byte_t block[kSHA256BlockSize]
) noexcept {
    constexpr size_t kWindowWords = kSHA256BlockSize / kWordBytes32; // 16
    uint32_t w[kWindowWords]{};

    for (size_t i = 0; i < kWindowWords; ++i) {
        w[i] = read_be32(block + i * kWordBytes32);
    }

    auto round = [](uint32_t a,
                    uint32_t b,
                    uint32_t c,
                    uint32_t &d,
                    uint32_t e,
                    uint32_t f,
                    uint32_t g,
                    uint32_t &hh,
                    uint32_t k,
                    uint32_t wt) noexcept {
        const uint32_t s1   = rotr32(e, 6U) ^ rotr32(e, 11U) ^ rotr32(e, 25U);
        const uint32_t ch   = (e & f) ^ ((~e) & g);
        const uint32_t t1   = hh + s1 + ch + k + wt;
        const uint32_t s0   = rotr32(a, 2U) ^ rotr32(a, 13U) ^ rotr32(a, 22U);
        const uint32_t maj  = (a & b) ^ (a & c) ^ (b & c);
        d                  += t1;
        hh                  = t1 + s0 + maj;
    };

    auto expand = [&w](size_t i) noexcept -> uint32_t {
        const uint32_t wm15 = w[(i + 1U) & 15U];
        const uint32_t wm2  = w[(i + 14U) & 15U];
        const uint32_t s0 = rotr32(wm15, 7U) ^ rotr32(wm15, 18U) ^ (wm15 >> 3U);
        const uint32_t s1 = rotr32(wm2, 17U) ^ rotr32(wm2, 19U) ^ (wm2 >> 10U);
        return w[i]       = w[i] + s0 + w[(i + 9U) & 15U] + s1;
    };

    uint32_t a  = h[0];
    uint32_t b  = h[1];
    uint32_t c  = h[2];
    uint32_t d  = h[3];
    uint32_t e  = h[4];
    uint32_t f  = h[5];
    uint32_t g  = h[6];
    uint32_t hh = h[7];

    // Rounds 0..15
    for (size_t t = 0; t < kWindowWords; t += 8) {
        round(a, b, c, d, e, f, g, hh, kSHA256RoundConst.v[t + 0], w[t + 0]);
        round(hh, a, b, c, d, e, f, g, kSHA256RoundConst.v[t + 1], w[t + 1]);
        round(g, hh, a, b, c, d, e, f, kSHA256RoundConst.v[t + 2], w[t + 2]);
        round(f, g, hh, a, b, c, d, e, kSHA256RoundConst.v[t + 3], w[t + 3]);
        round(e, f, g, hh, a, b, c, d, kSHA256RoundConst.v[t + 4], w[t + 4]);
        round(d, e, f, g, hh, a, b, c, kSHA256RoundConst.v[t + 5], w[t + 5]);
        round(c, d, e, f, g, hh, a, b, kSHA256RoundConst.v[t + 6], w[t + 6]);
        round(b, c, d, e, f, g, hh, a, kSHA256RoundConst.v[t + 7], w[t + 7]);
    }

    // Rounds 16..63
    for (size_t t = kWindowWords; t < kSHA256Rounds; t += 8) {
        const size_t base = t & 15U;
        round(
            a,
            b,
            c,
            d,
            e,
            f,
            g,
            hh,
            kSHA256RoundConst.v[t + 0],
            expand(base + 0)
        );
        round(
            hh,
            a,
            b,
            c,
            d,
            e,
            f,
            g,
            kSHA256RoundConst.v[t + 1],
            expand(base + 1)
        );
        round(
            g,
            hh,
            a,
            b,
            c,
            d,
            e,
            f,
            kSHA256RoundConst.v[t + 2],
            expand(base + 2)
        );
        round(
            f,
            g,
            hh,
            a,
            b,
            c,
            d,
            e,
            kSHA256RoundConst.v[t + 3],
            expand(base + 3)
        );
        round(
            e,
            f,
            g,
            hh,
            a,
            b,
            c,
            d,
            kSHA256RoundConst.v[t + 4],
            expand(base + 4)
        );
        round(
            d,
            e,
            f,
            g,
            hh,
            a,
            b,
            c,
            kSHA256RoundConst.v[t + 5],
            expand(base + 5)
        );
        round(
            c,
            d,
            e,
            f,
            g,
            hh,
            a,
            b,
            kSHA256RoundConst.v[t + 6],
            expand(base + 6)
        );
        round(
            b,
            c,
            d,
            e,
            f,
            g,
            hh,
            a,
            kSHA256RoundConst.v[t + 7],
            expand(base + 7)
        );
    }

    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
}

/**
 * @brief Computes the SHA-256 (FIPS 180-4) message digest of an input byte
 * buffer.
 *
 * Pure and thread-safe: operates solely on caller-provided buffers with no
 * dynamic allocation or global mutable state.
 *
 * @param data Pointer to the input byte sequence.
 * @param len  Length of the input byte sequence in bytes.
 * @param out  Destination buffer of length `kSHA256DigestSize` (32 bytes).
 */
static void hash_sha256(
    const byte_t *data,
    size_t len,
    byte_t out[kSHA256DigestSize]
) noexcept {
    uint32_t h[kSHA256StateWords] = {
        kSHA256Register.v[0],
        kSHA256Register.v[1],
        kSHA256Register.v[2],
        kSHA256Register.v[3],
        kSHA256Register.v[4],
        kSHA256Register.v[5],
        kSHA256Register.v[6],
        kSHA256Register.v[7],
    };

    size_t i = 0;
    while (i + kSHA256BlockSize <= len) {
        sha256_process_block(h, data + i);
        i += kSHA256BlockSize;
    }

    byte_t tail[kSHA256BlockSize]{};
    const size_t rem = len - i;
    for (size_t j = 0; j < rem; ++j) {
        tail[j] = data[i + j];
    }
    tail[rem] = kSHA256PadMarker;

    if (rem >= kSHA256PaddingThreshold) {
        sha256_process_block(h, tail);
        for (size_t j = 0; j < kSHA256PaddingThreshold; ++j) {
            tail[j] = 0;
        }
    }

    const uint64_t bit_len = static_cast<uint64_t>(len) * kBitsPerByte;
    write_be64(tail + kSHA256PaddingThreshold, bit_len);
    sha256_process_block(h, tail);

    for (size_t j = 0; j < kSHA256StateWords; ++j) {
        write_be32(out + j * kWordBytes32, h[j]);
    }
}

/* ============================================================================
 * SHA-512 (FIPS 180-4)
 * ========================================================================= */

/** @brief Number of 64-bit words in the SHA-512 internal state. */
constexpr size_t kSHA512StateWords = 8;

/** @brief SHA-512 input block size in bytes (1024 bits). */
constexpr size_t kSHA512BlockSize = 128;

/** @brief SHA-512 message digest output size in bytes (512 bits). */
constexpr size_t kSHA512DigestSize = 64;

/** @brief Number of compression rounds in SHA-512. */
constexpr size_t kSHA512Rounds = 80;

/** @brief Byte threshold in the final block requiring an extra padding block
 * (128 - 16). */
constexpr size_t kSHA512PaddingThreshold = 112;

/** @brief SHA-512 initial padding byte marker (`10000000` in binary). */
constexpr byte_t kSHA512PadMarker = 0x80;

/** @brief Number of bits per 64-bit word. */
constexpr unsigned kWordBits64 = 64U;

/** @brief Number of bytes per 64-bit word. */
constexpr size_t kWordBytes64 = 8;

/** @brief Minimal 256-bit unsigned integer for compile-time SHA-512 cube-root
 * derivation. */
struct U256 {
    U128 hi;
    U128 lo;
};

static constexpr U256 u256_add(U256 a, U256 b) noexcept {
    const U128 lo    = u128_add(a.lo, b.lo);
    const U128 carry = {
        0ULL,
        (lo.hi < a.lo.hi || (lo.hi == a.lo.hi && lo.lo < a.lo.lo)) ? 1ULL : 0ULL
    };
    return {u128_add(u128_add(a.hi, b.hi), carry), lo};
}

static constexpr U256 u256_sub(U256 a, U256 b) noexcept {
    const bool borrow =
        (a.lo.hi < b.lo.hi) || (a.lo.hi == b.lo.hi && a.lo.lo < b.lo.lo);
    const U128 lo = u128_sub(a.lo, b.lo);
    const U128 hi = borrow ? u128_sub(u128_sub(a.hi, b.hi), {0ULL, 1ULL})
                           : u128_sub(a.hi, b.hi);
    return {hi, lo};
}

static constexpr U256 u256_shl(U256 a, unsigned s) noexcept {
    if (s == 0U)
        return a;
    if (s >= 256U)
        return {{0ULL, 0ULL}, {0ULL, 0ULL}};

    if (s < 64U) {
        const unsigned r = 64U - s;
        return {
            {(a.hi.hi << s) | (a.hi.lo >> r), (a.hi.lo << s) | (a.lo.hi >> r)},
            {(a.lo.hi << s) | (a.lo.lo >> r), a.lo.lo << s}
        };
    }
    if (s == 64U) {
        return {{a.hi.lo, a.lo.hi}, {a.lo.lo, 0ULL}};
    }
    if (s < 128U) {
        const unsigned d = s - 64U;
        const unsigned r = 64U - d;
        return {
            {(a.hi.lo << d) | (a.lo.hi >> r), (a.lo.hi << d) | (a.lo.lo >> r)},
            {a.lo.lo << d, 0ULL}
        };
    }
    if (s == 128U) {
        return {{a.lo.hi, a.lo.lo}, {0ULL, 0ULL}};
    }
    if (s < 192U) {
        const unsigned d = s - 128U;
        const unsigned r = 64U - d;
        return {{(a.lo.hi << d) | (a.lo.lo >> r), a.lo.lo << d}, {0ULL, 0ULL}};
    }
    if (s == 192U) {
        return {{a.lo.lo, 0ULL}, {0ULL, 0ULL}};
    }
    return {{a.lo.lo << (s - 192U), 0ULL}, {0ULL, 0ULL}};
}

static constexpr bool u256_ge(U256 a, U256 b) noexcept {
    if (a.hi.hi != b.hi.hi)
        return a.hi.hi > b.hi.hi;
    if (a.hi.lo != b.hi.lo)
        return a.hi.lo > b.hi.lo;
    return u128_ge(a.lo, b.lo);
}

static constexpr U256 u256_mul_u128(U128 a, U128 b) noexcept {
    const U128 p0 = u128_mul_u64(a.lo, b.lo);
    const U128 p1 = u128_mul_u64(a.lo, b.hi);
    const U128 p2 = u128_mul_u64(a.hi, b.lo);
    const U128 p3 = u128_mul_u64(a.hi, b.hi);

    const U128 mid1    = u128_add({0ULL, p0.hi}, p1);
    const U128 mid     = u128_add(mid1, p2);
    const U256 lo_part = {{0ULL, 0ULL}, {mid.lo, p0.lo}};
    const U256 hi_part = {u128_add(p3, {0ULL, mid.hi}), {0ULL, 0ULL}};
    return u256_add(hi_part, lo_part);
}

static constexpr uint64_t rotr64(uint64_t x, unsigned n) noexcept {
    return (x >> n) | (x << (kWordBits64 - n));
}

static constexpr uint64_t read_be64(const byte_t *p) noexcept {
    return (static_cast<uint64_t>(p[0]) << 56) |
           (static_cast<uint64_t>(p[1]) << 48) |
           (static_cast<uint64_t>(p[2]) << 40) |
           (static_cast<uint64_t>(p[3]) << 32) |
           (static_cast<uint64_t>(p[4]) << 24) |
           (static_cast<uint64_t>(p[5]) << 16) |
           (static_cast<uint64_t>(p[6]) << 8) | static_cast<uint64_t>(p[7]);
}

static constexpr void write_be64_at(byte_t *p, uint64_t v) noexcept {
    write_be64(p, v);
}

/**
 * @brief Computes the first 64 fractional bits of sqrt(n) using exact integer
 * arithmetic.
 */
static constexpr uint64_t frac_sqrt_u64(uint32_t n) noexcept {
    uint64_t r = 0;
    while ((r + 1ULL) * (r + 1ULL) <= n) {
        ++r;
    }
    U128 rem  = {0ULL, static_cast<uint64_t>(n) - (r * r)};
    U128 root = {0ULL, r};

    for (unsigned i = 0; i < kWordBits64; ++i) {
        rem              = u128_shl(rem, 2U);
        const U128 trial = u128_add(u128_shl(root, 2U), {0ULL, 1ULL});
        root             = u128_shl(root, 1U);
        if (u128_ge(rem, trial)) {
            rem      = u128_sub(rem, trial);
            root.lo |= 1ULL;
        }
    }
    return root.lo;
}

/**
 * @brief Computes the first 64 fractional bits of cbrt(n) using exact integer
 * arithmetic.
 */
static constexpr uint64_t frac_cbrt_u64(uint32_t n) noexcept {
    uint64_t r = 0;
    while ((r + 1ULL) * (r + 1ULL) * (r + 1ULL) <= n) {
        ++r;
    }
    U256 rem  = {{0ULL, 0ULL}, {0ULL, static_cast<uint64_t>(n) - (r * r * r)}};
    U128 root = {0ULL, r};

    for (unsigned i = 0; i < kWordBits64; ++i) {
        rem = u256_shl(rem, 3U);

        const U256 r2  = u256_mul_u128(root, root);
        const U256 t12 = u256_add(u256_shl(r2, 3U), u256_shl(r2, 2U));
        const U256 t6  = {
            {0ULL, 0ULL},
            u128_add(u128_shl(root, 2U), u128_shl(root, 1U))
        };
        const U256 trial =
            u256_add(u256_add(t12, t6), {{0ULL, 0ULL}, {0ULL, 1ULL}});

        root = u128_shl(root, 1U);
        if (u256_ge(rem, trial)) {
            rem      = u256_sub(rem, trial);
            root.lo |= 1ULL;
        }
    }
    return root.lo;
}

/** @brief Container for initial SHA-512 hash state words. */
struct SHA512StateInit {
    uint64_t v[kSHA512StateWords];
};

/** @brief Container for SHA-512 per-round constants. */
struct SHA512RoundConsts {
    uint64_t v[kSHA512Rounds];
};

/** @brief Derives initial SHA-512 state words from the first 8 primes at
 * compile time. */
static constexpr SHA512StateInit make_sha512_init_state() noexcept {
    SHA512StateInit out{};
    size_t idx = 0;
    for (uint32_t n = 2U; idx < kSHA512StateWords; ++n) {
        if (is_prime(n)) {
            out.v[idx++] = frac_sqrt_u64(n);
        }
    }
    return out;
}

/** @brief Derives SHA-512 round constants from the first 80 primes at compile
 * time. */
static constexpr SHA512RoundConsts make_sha512_round_consts() noexcept {
    SHA512RoundConsts out{};
    size_t idx = 0;
    for (uint32_t n = 2U; idx < kSHA512Rounds; ++n) {
        if (is_prime(n)) {
            out.v[idx++] = frac_cbrt_u64(n);
        }
    }
    return out;
}

/** @brief Initial SHA-512 state registers (evaluated at compile time). */
constexpr SHA512StateInit kSHA512Register = make_sha512_init_state();

/** @brief SHA-512 round constants for rounds 0..79 (evaluated at compile time).
 */
constexpr SHA512RoundConsts kSHA512RoundConst = make_sha512_round_consts();

/**
 * @brief Processes a single 128-byte block and updates the SHA-512 state
 * registers (8x unrolled).
 */
static void sha512_process_block(
    uint64_t h[kSHA512StateWords],
    const byte_t block[kSHA512BlockSize]
) noexcept {
    constexpr size_t kWindowWords = kSHA512BlockSize / kWordBytes64; // 16
    uint64_t w[kWindowWords]{};

    for (size_t i = 0; i < kWindowWords; ++i) {
        w[i] = read_be64(block + i * kWordBytes64);
    }

    auto round = [](uint64_t a,
                    uint64_t b,
                    uint64_t c,
                    uint64_t &d,
                    uint64_t e,
                    uint64_t f,
                    uint64_t g,
                    uint64_t &hh,
                    uint64_t k,
                    uint64_t wt) noexcept {
        const uint64_t s1   = rotr64(e, 14U) ^ rotr64(e, 18U) ^ rotr64(e, 41U);
        const uint64_t ch   = (e & f) ^ ((~e) & g);
        const uint64_t t1   = hh + s1 + ch + k + wt;
        const uint64_t s0   = rotr64(a, 28U) ^ rotr64(a, 34U) ^ rotr64(a, 39U);
        const uint64_t maj  = (a & b) ^ (a & c) ^ (b & c);
        d                  += t1;
        hh                  = t1 + s0 + maj;
    };

    auto expand = [&w](size_t i) noexcept -> uint64_t {
        const uint64_t wm15 = w[(i + 1U) & 15U];
        const uint64_t wm2  = w[(i + 14U) & 15U];
        const uint64_t s0 = rotr64(wm15, 1U) ^ rotr64(wm15, 8U) ^ (wm15 >> 7U);
        const uint64_t s1 = rotr64(wm2, 19U) ^ rotr64(wm2, 61U) ^ (wm2 >> 6U);
        return w[i]       = w[i] + s0 + w[(i + 9U) & 15U] + s1;
    };

    uint64_t a  = h[0];
    uint64_t b  = h[1];
    uint64_t c  = h[2];
    uint64_t d  = h[3];
    uint64_t e  = h[4];
    uint64_t f  = h[5];
    uint64_t g  = h[6];
    uint64_t hh = h[7];

    // Rounds 0..15
    for (size_t t = 0; t < kWindowWords; t += 8) {
        round(a, b, c, d, e, f, g, hh, kSHA512RoundConst.v[t + 0], w[t + 0]);
        round(hh, a, b, c, d, e, f, g, kSHA512RoundConst.v[t + 1], w[t + 1]);
        round(g, hh, a, b, c, d, e, f, kSHA512RoundConst.v[t + 2], w[t + 2]);
        round(f, g, hh, a, b, c, d, e, kSHA512RoundConst.v[t + 3], w[t + 3]);
        round(e, f, g, hh, a, b, c, d, kSHA512RoundConst.v[t + 4], w[t + 4]);
        round(d, e, f, g, hh, a, b, c, kSHA512RoundConst.v[t + 5], w[t + 5]);
        round(c, d, e, f, g, hh, a, b, kSHA512RoundConst.v[t + 6], w[t + 6]);
        round(b, c, d, e, f, g, hh, a, kSHA512RoundConst.v[t + 7], w[t + 7]);
    }

    // Rounds 16..79
    for (size_t t = kWindowWords; t < kSHA512Rounds; t += 8) {
        const size_t base = t & 15U;
        round(
            a,
            b,
            c,
            d,
            e,
            f,
            g,
            hh,
            kSHA512RoundConst.v[t + 0],
            expand(base + 0)
        );
        round(
            hh,
            a,
            b,
            c,
            d,
            e,
            f,
            g,
            kSHA512RoundConst.v[t + 1],
            expand(base + 1)
        );
        round(
            g,
            hh,
            a,
            b,
            c,
            d,
            e,
            f,
            kSHA512RoundConst.v[t + 2],
            expand(base + 2)
        );
        round(
            f,
            g,
            hh,
            a,
            b,
            c,
            d,
            e,
            kSHA512RoundConst.v[t + 3],
            expand(base + 3)
        );
        round(
            e,
            f,
            g,
            hh,
            a,
            b,
            c,
            d,
            kSHA512RoundConst.v[t + 4],
            expand(base + 4)
        );
        round(
            d,
            e,
            f,
            g,
            hh,
            a,
            b,
            c,
            kSHA512RoundConst.v[t + 5],
            expand(base + 5)
        );
        round(
            c,
            d,
            e,
            f,
            g,
            hh,
            a,
            b,
            kSHA512RoundConst.v[t + 6],
            expand(base + 6)
        );
        round(
            b,
            c,
            d,
            e,
            f,
            g,
            hh,
            a,
            kSHA512RoundConst.v[t + 7],
            expand(base + 7)
        );
    }

    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
}

/**
 * @brief Computes the SHA-512 (FIPS 180-4) message digest of an input byte
 * buffer.
 */
static void hash_sha512(
    const byte_t *data,
    size_t len,
    byte_t out[kSHA512DigestSize]
) noexcept {
    uint64_t h[kSHA512StateWords] = {
        kSHA512Register.v[0],
        kSHA512Register.v[1],
        kSHA512Register.v[2],
        kSHA512Register.v[3],
        kSHA512Register.v[4],
        kSHA512Register.v[5],
        kSHA512Register.v[6],
        kSHA512Register.v[7],
    };

    size_t i = 0;
    while (i + kSHA512BlockSize <= len) {
        sha512_process_block(h, data + i);
        i += kSHA512BlockSize;
    }

    byte_t tail[kSHA512BlockSize]{};
    const size_t rem = len - i;
    for (size_t j = 0; j < rem; ++j) {
        tail[j] = data[i + j];
    }
    tail[rem] = kSHA512PadMarker;

    if (rem >= kSHA512PaddingThreshold) {
        sha512_process_block(h, tail);
        for (size_t j = 0; j < kSHA512PaddingThreshold; ++j) {
            tail[j] = 0;
        }
    }

    // 128-bit big-endian bit length (high 64 bits zero for byte lengths < 2^61)
    const uint64_t bit_len = static_cast<uint64_t>(len) * kBitsPerByte;
    write_be64_at(tail + kSHA512PaddingThreshold, 0ULL);
    write_be64_at(tail + kSHA512PaddingThreshold + kWordBytes64, bit_len);
    sha512_process_block(h, tail);

    for (size_t j = 0; j < kSHA512StateWords; ++j) {
        write_be64_at(out + j * kWordBytes64, h[j]);
    }
}

/* ============================================================================
 * HMAC (RFC 2104) & TOTP (RFC 6238 / RFC 4226)
 * ========================================================================= */

/** @brief HMAC inner padding byte (RFC 2104). */
constexpr byte_t kHmacIpadByte = 0x36;

/** @brief HMAC outer padding byte (RFC 2104). */
constexpr byte_t kHmacOpadByte = 0x5C;

/** @brief Size of the 64-bit big-endian TOTP counter message in bytes. */
constexpr size_t kTOTPCounterSize = 8;

/** @brief Bitmask extracting the lower 4-bit offset during dynamic truncation
 * (RFC 4226). */
constexpr byte_t kOTPOffsetMask = 0x0F;

/** @brief Bitmask clearing the sign bit of the 31-bit truncated OTP code (RFC
 * 4226). */
constexpr uint32_t kOTPCodeMask = 0x7FFFFFFFU;

/** @brief Lookup table for 10^digits used in OTP modulo (index 0..8). */
constexpr uint32_t kPow10[kMaxOTPDigits + 1] = {
    1U,
    10U,
    100U,
    1000U,
    10000U,
    100000U,
    1000000U,
    10000000U,
    100000000U,
};

/**
 * @brief Per-thread HMAC precomputation state.
 *
 * The public TOTPSlot layout remains unchanged. Each thread keeps one key and
 * lazily prepared inner/outer SHA states for all three supported algorithms.
 * Repeated TOTP calls with the same key therefore skip the ipad/opad block
 * compression. A key change securely invalidates the previous cache.
 *
 * The cache is thread-local so independent callers do not race or share
 * secret-derived state. It is retained until the key changes or the thread
 * exits.
 */
struct HmacPrecomputeCache {
    byte_t valid;
    byte_t key_len;
    byte_t ready_mask;
    byte_t reserved;
    byte_t key[kMaxRawKeySize];

    uint32_t sha1_inner[kSHA1StateWords];
    uint32_t sha1_outer[kSHA1StateWords];
    uint32_t sha256_inner[kSHA256StateWords];
    uint32_t sha256_outer[kSHA256StateWords];
    uint64_t sha512_inner[kSHA512StateWords];
    uint64_t sha512_outer[kSHA512StateWords];
};

constexpr byte_t kHmacCacheSHA1   = 0x01U;
constexpr byte_t kHmacCacheSHA256 = 0x02U;
constexpr byte_t kHmacCacheSHA512 = 0x04U;

/** @brief Wipes sensitive cache bytes without relying on an optimizable memset.
 */
static void secure_zero(void *memory, size_t size) noexcept {
    volatile byte_t *p = static_cast<volatile byte_t *>(memory);
    while (size-- > 0) {
        *p++ = 0;
    }
}

/** @brief Returns the cache belonging to the current thread. */
static HmacPrecomputeCache &get_hmac_cache() noexcept {
    static thread_local HmacPrecomputeCache cache{};
    return cache;
}

/**
 * @brief Selects the secret for the current thread's cache.
 *
 * Key comparison is constant-time for a fixed key length. On a key change,
 * all old key material and precomputed states are cleared before replacement.
 */
static void select_hmac_key(
    HmacPrecomputeCache &cache,
    const byte_t *key,
    size_t key_len
) noexcept {
    if (key_len > kMaxRawKeySize)
        return;

    if (cache.valid != 0 && cache.key_len == key_len) {
        byte_t difference = 0;
        for (size_t i = 0; i < key_len; ++i) {
            difference |= static_cast<byte_t>(cache.key[i] ^ key[i]);
        }
        if (difference == 0)
            return;
    }

    secure_zero(&cache, sizeof(cache));
    for (size_t i = 0; i < key_len; ++i) {
        cache.key[i] = key[i];
    }
    cache.key_len = static_cast<byte_t>(key_len);
    cache.valid   = 1U;
}

/** @brief Precomputes the SHA-1 states after processing HMAC ipad and opad. */
static void prepare_hmac_sha1(HmacPrecomputeCache &cache) noexcept {
    if ((cache.ready_mask & kHmacCacheSHA1) != 0)
        return;

    byte_t block[kSHA1BlockSize]{};
    uint32_t inner[kSHA1StateWords] = {
        kSHA1Register[0],
        kSHA1Register[1],
        kSHA1Register[2],
        kSHA1Register[3],
        kSHA1Register[4]
    };
    uint32_t outer[kSHA1StateWords] = {
        kSHA1Register[0],
        kSHA1Register[1],
        kSHA1Register[2],
        kSHA1Register[3],
        kSHA1Register[4]
    };

    for (size_t i = 0; i < kSHA1BlockSize; ++i) {
        const byte_t key_byte = i < cache.key_len ? cache.key[i] : 0U;
        block[i]              = static_cast<byte_t>(key_byte ^ kHmacIpadByte);
    }
    sha1_process_block(inner, block);

    for (size_t i = 0; i < kSHA1BlockSize; ++i) {
        const byte_t key_byte = i < cache.key_len ? cache.key[i] : 0U;
        block[i]              = static_cast<byte_t>(key_byte ^ kHmacOpadByte);
    }
    sha1_process_block(outer, block);

    for (size_t i = 0; i < kSHA1StateWords; ++i) {
        cache.sha1_inner[i] = inner[i];
        cache.sha1_outer[i] = outer[i];
    }
    cache.ready_mask |= kHmacCacheSHA1;
    secure_zero(block, sizeof(block));
    secure_zero(inner, sizeof(inner));
    secure_zero(outer, sizeof(outer));
}

/** @brief Precomputes the SHA-256 states after processing HMAC ipad and opad.
 */
static void prepare_hmac_sha256(HmacPrecomputeCache &cache) noexcept {
    if ((cache.ready_mask & kHmacCacheSHA256) != 0)
        return;

    byte_t block[kSHA256BlockSize]{};
    uint32_t inner[kSHA256StateWords] = {
        kSHA256Register.v[0],
        kSHA256Register.v[1],
        kSHA256Register.v[2],
        kSHA256Register.v[3],
        kSHA256Register.v[4],
        kSHA256Register.v[5],
        kSHA256Register.v[6],
        kSHA256Register.v[7]
    };
    uint32_t outer[kSHA256StateWords] = {
        kSHA256Register.v[0],
        kSHA256Register.v[1],
        kSHA256Register.v[2],
        kSHA256Register.v[3],
        kSHA256Register.v[4],
        kSHA256Register.v[5],
        kSHA256Register.v[6],
        kSHA256Register.v[7]
    };

    for (size_t i = 0; i < kSHA256BlockSize; ++i) {
        const byte_t key_byte = i < cache.key_len ? cache.key[i] : 0U;
        block[i]              = static_cast<byte_t>(key_byte ^ kHmacIpadByte);
    }
    sha256_process_block(inner, block);

    for (size_t i = 0; i < kSHA256BlockSize; ++i) {
        const byte_t key_byte = i < cache.key_len ? cache.key[i] : 0U;
        block[i]              = static_cast<byte_t>(key_byte ^ kHmacOpadByte);
    }
    sha256_process_block(outer, block);

    for (size_t i = 0; i < kSHA256StateWords; ++i) {
        cache.sha256_inner[i] = inner[i];
        cache.sha256_outer[i] = outer[i];
    }
    cache.ready_mask |= kHmacCacheSHA256;
    secure_zero(block, sizeof(block));
    secure_zero(inner, sizeof(inner));
    secure_zero(outer, sizeof(outer));
}

/** @brief Precomputes the SHA-512 states after processing HMAC ipad and opad.
 */
static void prepare_hmac_sha512(HmacPrecomputeCache &cache) noexcept {
    if ((cache.ready_mask & kHmacCacheSHA512) != 0)
        return;

    byte_t block[kSHA512BlockSize]{};
    uint64_t inner[kSHA512StateWords]{};
    uint64_t outer[kSHA512StateWords]{};
    for (size_t i = 0; i < kSHA512StateWords; ++i) {
        inner[i] = kSHA512Register.v[i];
        outer[i] = kSHA512Register.v[i];
    }

    for (size_t i = 0; i < kSHA512BlockSize; ++i) {
        const byte_t key_byte = i < cache.key_len ? cache.key[i] : 0U;
        block[i]              = static_cast<byte_t>(key_byte ^ kHmacIpadByte);
    }
    sha512_process_block(inner, block);

    for (size_t i = 0; i < kSHA512BlockSize; ++i) {
        const byte_t key_byte = i < cache.key_len ? cache.key[i] : 0U;
        block[i]              = static_cast<byte_t>(key_byte ^ kHmacOpadByte);
    }
    sha512_process_block(outer, block);

    for (size_t i = 0; i < kSHA512StateWords; ++i) {
        cache.sha512_inner[i] = inner[i];
        cache.sha512_outer[i] = outer[i];
    }
    cache.ready_mask |= kHmacCacheSHA512;
    secure_zero(block, sizeof(block));
    secure_zero(inner, sizeof(inner));
    secure_zero(outer, sizeof(outer));
}

/**
 * @brief Finalizes SHA-1 from a state that already consumed one 64-byte block.
 * Supports messages up to one additional full block.
 */
static void sha1_finish_from_state(
    uint32_t h[kSHA1StateWords],
    const byte_t *data,
    size_t data_len,
    size_t prefix_len,
    byte_t out[kSHA1DigestSize]
) noexcept {
    byte_t tail[2U * kSHA1BlockSize]{};
    for (size_t i = 0; i < data_len; ++i)
        tail[i] = data[i];
    tail[data_len] = kSHA1PadMarker;

    const uint64_t bit_len =
        static_cast<uint64_t>(prefix_len + data_len) * kBitsPerByte;
    if (data_len >= kSHA1PaddingThreshold) {
        sha1_process_block(h, tail);
        write_be64(tail + kSHA1BlockSize + kSHA1PaddingThreshold, bit_len);
        sha1_process_block(h, tail + kSHA1BlockSize);
    } else {
        write_be64(tail + kSHA1PaddingThreshold, bit_len);
        sha1_process_block(h, tail);
    }

    for (size_t i = 0; i < kSHA1StateWords; ++i) {
        write_be32(out + i * kWordBytes32, h[i]);
    }
    secure_zero(tail, sizeof(tail));
}

/**
 * @brief Finalizes SHA-256 from a state that already consumed one 64-byte
 * block. Supports messages up to one additional full block.
 */
static void sha256_finish_from_state(
    uint32_t h[kSHA256StateWords],
    const byte_t *data,
    size_t data_len,
    size_t prefix_len,
    byte_t out[kSHA256DigestSize]
) noexcept {
    byte_t tail[2U * kSHA256BlockSize]{};
    for (size_t i = 0; i < data_len; ++i)
        tail[i] = data[i];
    tail[data_len] = kSHA256PadMarker;

    const uint64_t bit_len =
        static_cast<uint64_t>(prefix_len + data_len) * kBitsPerByte;
    if (data_len >= kSHA256PaddingThreshold) {
        sha256_process_block(h, tail);
        write_be64(tail + kSHA256BlockSize + kSHA256PaddingThreshold, bit_len);
        sha256_process_block(h, tail + kSHA256BlockSize);
    } else {
        write_be64(tail + kSHA256PaddingThreshold, bit_len);
        sha256_process_block(h, tail);
    }

    for (size_t i = 0; i < kSHA256StateWords; ++i) {
        write_be32(out + i * kWordBytes32, h[i]);
    }
    secure_zero(tail, sizeof(tail));
}

/**
 * @brief Finalizes SHA-512 from a state that already consumed one 128-byte
 * block. Supports messages up to one additional full block.
 */
static void sha512_finish_from_state(
    uint64_t h[kSHA512StateWords],
    const byte_t *data,
    size_t data_len,
    size_t prefix_len,
    byte_t out[kSHA512DigestSize]
) noexcept {
    byte_t tail[2U * kSHA512BlockSize]{};
    for (size_t i = 0; i < data_len; ++i)
        tail[i] = data[i];
    tail[data_len] = kSHA512PadMarker;

    const uint64_t bit_len =
        static_cast<uint64_t>(prefix_len + data_len) * kBitsPerByte;
    if (data_len >= kSHA512PaddingThreshold) {
        sha512_process_block(h, tail);
        write_be64_at(tail + kSHA512BlockSize + kSHA512PaddingThreshold, 0ULL);
        write_be64_at(
            tail + kSHA512BlockSize + kSHA512PaddingThreshold + kWordBytes64,
            bit_len
        );
        sha512_process_block(h, tail + kSHA512BlockSize);
    } else {
        write_be64_at(tail + kSHA512PaddingThreshold, 0ULL);
        write_be64_at(tail + kSHA512PaddingThreshold + kWordBytes64, bit_len);
        sha512_process_block(h, tail);
    }

    for (size_t i = 0; i < kSHA512StateWords; ++i) {
        write_be64_at(out + i * kWordBytes64, h[i]);
    }
    secure_zero(tail, sizeof(tail));
}

/**
 * @brief Computes HMAC-SHA1 using cached ipad/opad compression states.
 */
static void hmac_sha1(
    const byte_t *key,
    size_t key_len,
    const byte_t *msg,
    size_t msg_len,
    byte_t out[kSHA1DigestSize]
) noexcept {
    if (key_len > kMaxRawKeySize || msg_len > kSHA1BlockSize)
        return;

    HmacPrecomputeCache &cache = get_hmac_cache();
    select_hmac_key(cache, key, key_len);
    prepare_hmac_sha1(cache);

    uint32_t inner_state[kSHA1StateWords]{};
    uint32_t outer_state[kSHA1StateWords]{};
    for (size_t i = 0; i < kSHA1StateWords; ++i) {
        inner_state[i] = cache.sha1_inner[i];
        outer_state[i] = cache.sha1_outer[i];
    }

    byte_t inner_hash[kSHA1DigestSize]{};
    sha1_finish_from_state(
        inner_state,
        msg,
        msg_len,
        kSHA1BlockSize,
        inner_hash
    );
    sha1_finish_from_state(
        outer_state,
        inner_hash,
        kSHA1DigestSize,
        kSHA1BlockSize,
        out
    );
    secure_zero(inner_hash, sizeof(inner_hash));
    secure_zero(inner_state, sizeof(inner_state));
    secure_zero(outer_state, sizeof(outer_state));
}

/**
 * @brief Computes HMAC-SHA256 using cached ipad/opad compression states.
 */
static void hmac_sha256(
    const byte_t *key,
    size_t key_len,
    const byte_t *msg,
    size_t msg_len,
    byte_t out[kSHA256DigestSize]
) noexcept {
    if (key_len > kMaxRawKeySize || msg_len > kSHA256BlockSize)
        return;

    HmacPrecomputeCache &cache = get_hmac_cache();
    select_hmac_key(cache, key, key_len);
    prepare_hmac_sha256(cache);

    uint32_t inner_state[kSHA256StateWords]{};
    uint32_t outer_state[kSHA256StateWords]{};
    for (size_t i = 0; i < kSHA256StateWords; ++i) {
        inner_state[i] = cache.sha256_inner[i];
        outer_state[i] = cache.sha256_outer[i];
    }

    byte_t inner_hash[kSHA256DigestSize]{};
    sha256_finish_from_state(
        inner_state,
        msg,
        msg_len,
        kSHA256BlockSize,
        inner_hash
    );
    sha256_finish_from_state(
        outer_state,
        inner_hash,
        kSHA256DigestSize,
        kSHA256BlockSize,
        out
    );
    secure_zero(inner_hash, sizeof(inner_hash));
    secure_zero(inner_state, sizeof(inner_state));
    secure_zero(outer_state, sizeof(outer_state));
}

/**
 * @brief Computes HMAC-SHA512 using cached ipad/opad compression states.
 */
static void hmac_sha512(
    const byte_t *key,
    size_t key_len,
    const byte_t *msg,
    size_t msg_len,
    byte_t out[kSHA512DigestSize]
) noexcept {
    if (key_len > kMaxRawKeySize || msg_len > kSHA512BlockSize)
        return;

    HmacPrecomputeCache &cache = get_hmac_cache();
    select_hmac_key(cache, key, key_len);
    prepare_hmac_sha512(cache);

    uint64_t inner_state[kSHA512StateWords]{};
    uint64_t outer_state[kSHA512StateWords]{};
    for (size_t i = 0; i < kSHA512StateWords; ++i) {
        inner_state[i] = cache.sha512_inner[i];
        outer_state[i] = cache.sha512_outer[i];
    }

    byte_t inner_hash[kSHA512DigestSize]{};
    sha512_finish_from_state(
        inner_state,
        msg,
        msg_len,
        kSHA512BlockSize,
        inner_hash
    );
    sha512_finish_from_state(
        outer_state,
        inner_hash,
        kSHA512DigestSize,
        kSHA512BlockSize,
        out
    );
    secure_zero(inner_hash, sizeof(inner_hash));
    secure_zero(inner_state, sizeof(inner_state));
    secure_zero(outer_state, sizeof(outer_state));
}

/**
 * @brief Applies RFC 4226 dynamic truncation and modulo to an HMAC digest.
 *
 * @param hmac     Pointer to the HMAC digest bytes.
 * @param hmac_len Length of the HMAC digest in bytes.
 * @param digits   Desired OTP length (`kMinOTPDigits`..`kMaxOTPDigits`).
 * @return Truncated numeric OTP value, or `0` if @p digits is out of range.
 */
static constexpr uint32_t
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
truncate_otp(const byte_t *hmac, size_t hmac_len, uint32_t digits) noexcept {
    if (digits < kMinOTPDigits || digits > kMaxOTPDigits)
        return 0;

    const size_t offset =
        static_cast<size_t>(hmac[hmac_len - 1] & kOTPOffsetMask);
    const uint32_t bin_code = read_be32(hmac + offset) & kOTPCodeMask;

    return bin_code % kPow10[digits];
}

/**
 * @brief Computes a numeric TOTP code (RFC 6238) using HMAC-SHA1.
 *
 * @param secret     Pointer to the raw secret key bytes.
 * @param secret_len Length of the secret key in bytes.
 * @param unix_time  Current Unix timestamp in seconds.
 * @param time_step  Time step period in seconds (RFC 6238 default is `30`).
 * @param digits     Number of OTP digits (`6` to `8`).
 * @return Numeric TOTP code in range `[0, 10^digits - 1]`.
 */
static uint32_t generate_totp_sha1(
    const byte_t *secret,
    size_t secret_len,  // NOLINT(bugprone-easily-swappable-parameters)
    uint64_t unix_time, // NOLINT(bugprone-easily-swappable-parameters)
    uint32_t time_step, // NOLINT(bugprone-easily-swappable-parameters)
    uint32_t digits     // NOLINT(bugprone-easily-swappable-parameters)
) noexcept {
    const uint64_t counter = unix_time / time_step;
    byte_t counter_be[kTOTPCounterSize]{};
    write_be64(counter_be, counter);

    byte_t hmac[kSHA1DigestSize]{};
    hmac_sha1(secret, secret_len, counter_be, kTOTPCounterSize, hmac);

    return truncate_otp(hmac, kSHA1DigestSize, digits);
}

/**
 * @brief Computes a numeric TOTP code (RFC 6238) using HMAC-SHA256.
 *
 * @param secret     Pointer to the raw secret key bytes.
 * @param secret_len Length of the secret key in bytes.
 * @param unix_time  Current Unix timestamp in seconds.
 * @param time_step  Time step period in seconds (RFC 6238 default is `30`).
 * @param digits     Number of OTP digits (`6` to `8`).
 * @return Numeric TOTP code in range `[0, 10^digits - 1]`.
 */
static uint32_t generate_totp_sha256(
    const byte_t *secret,
    size_t secret_len,  // NOLINT(bugprone-easily-swappable-parameters)
    uint64_t unix_time, // NOLINT(bugprone-easily-swappable-parameters)
    uint32_t time_step, // NOLINT(bugprone-easily-swappable-parameters)
    uint32_t digits     // NOLINT(bugprone-easily-swappable-parameters)
) noexcept {
    const uint64_t counter = unix_time / time_step;
    byte_t counter_be[kTOTPCounterSize]{};
    write_be64(counter_be, counter);

    byte_t hmac[kSHA256DigestSize]{};
    hmac_sha256(secret, secret_len, counter_be, kTOTPCounterSize, hmac);

    return truncate_otp(hmac, kSHA256DigestSize, digits);
}

/**
 * @brief Computes a numeric TOTP code (RFC 6238) using HMAC-SHA512.
 */
static uint32_t generate_totp_sha512(
    const byte_t *secret,
    size_t secret_len,  // NOLINT(bugprone-easily-swappable-parameters)
    uint64_t unix_time, // NOLINT(bugprone-easily-swappable-parameters)
    uint32_t time_step, // NOLINT(bugprone-easily-swappable-parameters)
    uint32_t digits     // NOLINT(bugprone-easily-swappable-parameters)
) noexcept {
    const uint64_t counter = unix_time / time_step;
    byte_t counter_be[kTOTPCounterSize]{};
    write_be64(counter_be, counter);

    byte_t hmac[kSHA512DigestSize]{};
    hmac_sha512(secret, secret_len, counter_be, kTOTPCounterSize, hmac);

    return truncate_otp(hmac, kSHA512DigestSize, digits);
}

/**
 * @brief Formats a numeric OTP code into zero-padded ASCII digits.
 *
 * @param code   Numeric OTP value.
 * @param digits Number of digits to write (`kMinOTPDigits`..`kMaxOTPDigits`).
 * @param out    Destination buffer of at least @p digits bytes.
 */
static constexpr void
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
format_otp_ascii(uint32_t code, uint32_t digits, byte_t *out) noexcept {
    for (uint32_t i = digits; i > 0; --i) {
        out[i - 1]  = static_cast<byte_t>('0' + (code % 10U));
        code       /= 10U;
    }
}

/* ============================================================================
 * Public C ABI
 * ========================================================================= */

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
) noexcept {
    if (slot == nullptr)
        return;

    if (secret_len == 0 || secret_len > kMaxRawKeySize) {
        slot->b32_len = 0;
        slot->status  = kStatusErrInvalidLen;
        return;
    }
    if (time_step == 0 || digits < kMinOTPDigits || digits > kMaxOTPDigits) {
        slot->b32_len = 0;
        slot->status  = kStatusErrInvalidParam;
        return;
    }

    slot->b32_len = static_cast<uint32_t>(
        encode_base32_raw(slot->raw_secret, secret_len, slot->b32_out)
    );

    const uint32_t code = generate_totp_sha1(
        slot->raw_secret,
        secret_len,
        unix_time,
        time_step,
        digits
    );
    format_otp_ascii(code, digits, slot->otp_out);

    slot->status = kStatusOK;
}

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
) noexcept {
    if (slot == nullptr)
        return;

    if (secret_len == 0 || secret_len > kMaxRawKeySize) {
        slot->b32_len = 0;
        slot->status  = kStatusErrInvalidLen;
        return;
    }
    if (time_step == 0 || digits < kMinOTPDigits || digits > kMaxOTPDigits) {
        slot->b32_len = 0;
        slot->status  = kStatusErrInvalidParam;
        return;
    }

    slot->b32_len = static_cast<uint32_t>(
        encode_base32_raw(slot->raw_secret, secret_len, slot->b32_out)
    );

    const uint32_t code = generate_totp_sha256(
        slot->raw_secret,
        secret_len,
        unix_time,
        time_step,
        digits
    );
    format_otp_ascii(code, digits, slot->otp_out);

    slot->status = kStatusOK;
}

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
) noexcept {
    if (slot == nullptr)
        return;

    if (secret_len == 0 || secret_len > kMaxRawKeySize) {
        slot->b32_len = 0;
        slot->status  = kStatusErrInvalidLen;
        return;
    }
    if (time_step == 0 || digits < kMinOTPDigits || digits > kMaxOTPDigits) {
        slot->b32_len = 0;
        slot->status  = kStatusErrInvalidParam;
        return;
    }

    slot->b32_len = static_cast<uint32_t>(
        encode_base32_raw(slot->raw_secret, secret_len, slot->b32_out)
    );

    const uint32_t code = generate_totp_sha512(
        slot->raw_secret,
        secret_len,
        unix_time,
        time_step,
        digits
    );
    format_otp_ascii(code, digits, slot->otp_out);

    slot->status = kStatusOK;
}

/**
 * @brief Returns a pointer to the default single-slot linear memory buffer.
 *
 * @return Pointer to `__linear_memory__`.
 */
TOTP_API TOTPSlot *GetLinearMemoryPtr() noexcept {
    return &__linear_memory__;
}

/**
 * @brief Returns the byte size of one `TOTPSlot` contract instance.
 *
 * @return `sizeof(TOTPSlot)` (184 bytes).
 */
TOTP_API size_t GetLinearMemorySize() noexcept {
    return sizeof(TOTPSlot);
}

#endif // TOTP_VERSION >= 20261221