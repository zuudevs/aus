#include <totp.hpp>
#include <totp/version.hpp>

#include <cstddef>
#include <cstring>
#include <string>
#include <string_view>

namespace {

int g_failures = 0;

void expect(bool condition, std::string_view message) {
    if (!condition) {
        ++g_failures;
    }
}

std::string_view otp_digits(const TOTPSlot &slot, unsigned digits) {
    return std::string_view(
        reinterpret_cast<const char *>(slot.otp_out),
        digits
    );
}

std::string_view base32_text(const TOTPSlot &slot) {
    return std::string_view(
        reinterpret_cast<const char *>(slot.b32_out),
        slot.b32_len
    );
}

struct Vector {
    const char *secret;
    std::size_t secret_len;
    const char *base32;
    const char *otp;
};

constexpr Vector kSha1Vectors[] = {
    {"12345678901234567890",
     20,
     "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ",
     "94287082"},
};

constexpr Vector kSha256Vectors[] = {
    {
        "12345678901234567890123456789012",
        32,
        "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZA====",
        "46119246",
    },
};

constexpr Vector kSha512Vectors[] = {
    {
        "1234567890123456789012345678901234567890"
        "123456789012345678901234",
        64,
        "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ"
        "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQGEZDGNA=",
        "90693936",
    },
};

void copy_secret(TOTPSlot &slot, const Vector &vector) {
    std::memset(slot.raw_secret, 0, sizeof(slot.raw_secret));
    std::memcpy(slot.raw_secret, vector.secret, vector.secret_len);
}

} // namespace

int main() {
    static_assert(TOTP_VERSION_MAJOR >= 0, "major version must be present");
    static_assert(TOTP_VERSION_MINOR >= 0, "minor version must be present");
    static_assert(TOTP_VERSION_PATCH >= 0, "patch version must be present");
    static_assert(
        TOTP_VERSION == TOTP_VERSION_CHECK(
                            TOTP_VERSION_MAJOR,
                            TOTP_VERSION_MINOR,
                            TOTP_VERSION_PATCH
                        ),
        "TOTP_VERSION must match its components"
    );
    static_assert(
        TOTP_VERSION >= TOTP_VERSION_CHECK(0, 1, 0),
        "minimum version"
    );
    static_assert(TOTP_ABI_VERSION >= 1, "ABI version must be positive");

    expect(GetLinearMemorySize() == sizeof(TOTPSlot), "slot size contract");
    expect(GetLinearMemoryPtr() != nullptr, "default linear memory pointer");

    TOTPSlot slot{};

    for (const Vector &vector : kSha1Vectors) {
        copy_secret(slot, vector);
        ProcessTOTP_SHA1(&slot, vector.secret_len, 59, 30, 8);
        expect(slot.status == kStatusOK, "SHA-1 status");
        expect(otp_digits(slot, 8) == vector.otp, "SHA-1 RFC 6238 vector");
        expect(base32_text(slot) == vector.base32, "SHA-1 Base32");
    }

    for (const Vector &vector : kSha256Vectors) {
        copy_secret(slot, vector);
        ProcessTOTP_SHA256(&slot, vector.secret_len, 59, 30, 8);
        expect(slot.status == kStatusOK, "SHA-256 status");
        expect(otp_digits(slot, 8) == vector.otp, "SHA-256 RFC 6238 vector");
        expect(base32_text(slot) == vector.base32, "SHA-256 Base32");
    }

    for (const Vector &vector : kSha512Vectors) {
        copy_secret(slot, vector);
        ProcessTOTP_SHA512(&slot, vector.secret_len, 59, 30, 8);
        expect(slot.status == kStatusOK, "SHA-512 status");
        expect(otp_digits(slot, 8) == vector.otp, "SHA-512 RFC 6238 vector");
        expect(base32_text(slot) == vector.base32, "SHA-512 Base32");
    }

    copy_secret(slot, kSha1Vectors[0]);
    ProcessTOTP_SHA1(&slot, 0, 59, 30, 8);
    expect(slot.status == kStatusErrInvalidLen, "invalid secret length");

    copy_secret(slot, kSha1Vectors[0]);
    ProcessTOTP_SHA1(&slot, 20, 59, 0, 8);
    expect(slot.status == kStatusErrInvalidParam, "zero time step");

    copy_secret(slot, kSha1Vectors[0]);
    ProcessTOTP_SHA1(&slot, 20, 59, 30, 9);
    expect(slot.status == kStatusErrInvalidParam, "digits out of range");

    ProcessTOTP_SHA1(nullptr, 20, 59, 30, 8);
    expect(true, "null slot is a no-op");

    if (g_failures != 0) {
        return 1;
    }
    return 0;
}
