#include <aus/desktop/application/account_service.hpp>
#include <aus/desktop/application/base32.hpp>
#include <aus/desktop/application/file_vault_store.hpp>
#include <aus/desktop/application/generate_totp.hpp>
#include <aus/desktop/application/totp_runtime.hpp>
#include <aus/desktop/application/vault_error.hpp>
#include <aus/desktop/application/vault_service.hpp>
#include <aus/desktop/domain/totp_algorithm.hpp>
#include <aus/desktop/domain/vault_data.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace app    = aus::desktop::application;
namespace domain = aus::desktop::domain;
namespace fs     = std::filesystem;

namespace {

int g_failures = 0;

void expect(bool condition, std::string_view message) {
    if (!condition) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s\n",
            static_cast<int>(message.size()),
            message.data()
        );
    }
}

void expect_error(
    const app::VaultError &error,
    app::VaultErrorCode expected,
    std::string_view message
) {
    if (error.code != expected) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s (expected %s, got %s: %s)\n",
            static_cast<int>(message.size()),
            message.data(),
            app::vault_error_code_name(expected),
            app::vault_error_code_name(error.code),
            error.message.c_str()
        );
    }
}

void expect_contains(
    std::string_view text,
    std::string_view needle,
    std::string_view message
) {
    if (text.find(needle) == std::string_view::npos) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s (expected '%.*s' in: %.*s)\n",
            static_cast<int>(message.size()),
            message.data(),
            static_cast<int>(needle.size()),
            needle.data(),
            static_cast<int>(text.size()),
            text.data()
        );
    }
}

void expect_base32_error(
    const app::Base32Result &result,
    app::Base32ErrorCode expected_code,
    std::string_view expected_message,
    std::string_view label,
    std::size_t expected_position = 0
) {
    if (result.has_value()) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s (expected error %s, got success)\n",
            static_cast<int>(label.size()),
            label.data(),
            app::base32_error_code_name(expected_code)
        );
        return;
    }
    const auto &error = result.error();
    if (error.code != expected_code) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s (expected %s, got %s: %s)\n",
            static_cast<int>(label.size()),
            label.data(),
            app::base32_error_code_name(expected_code),
            app::base32_error_code_name(error.code),
            error.message.c_str()
        );
    }
    if (expected_message.size() != 0) {
        expect_contains(error.message, expected_message, label);
    }
    if (expected_position != 0 && error.position != expected_position) {
        ++g_failures;
        std::fprintf(
            stderr,
            "FAILED: %.*s (expected position %zu, got %zu)\n",
            static_cast<int>(label.size()),
            label.data(),
            expected_position,
            error.position
        );
    }
}

std::vector<std::uint8_t> bytes_from_string(std::string_view text) {
    std::vector<std::uint8_t> bytes(text.size());
    for (std::size_t index = 0; index < text.size(); ++index) {
        bytes[index] =
            static_cast<std::uint8_t>(static_cast<unsigned char>(text[index]));
    }
    return bytes;
}

std::span<const std::uint8_t> byte_span(std::string_view text) {
    return {
        reinterpret_cast<const std::uint8_t *>(text.data()),
        text.size(),
    };
}

bool bytes_equal(
    std::span<const std::uint8_t> lhs,
    std::span<const std::uint8_t> rhs
) {
    return lhs.size() == rhs.size() &&
           std::equal(lhs.begin(), lhs.end(), rhs.begin());
}

bool contains_text(
    const std::vector<std::uint8_t> &haystack,
    std::string_view needle
) {
    const auto found = std::search(
        haystack.begin(),
        haystack.end(),
        needle.begin(),
        needle.end(),
        [](std::uint8_t byte, char expected) {
            return byte == static_cast<std::uint8_t>(
                               static_cast<unsigned char>(expected)
                           );
        }
    );
    return found != haystack.end();
}

class TempDir {
public:
    TempDir() {
        static std::atomic<unsigned> counter{0};
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        root_ = fs::temp_directory_path() /
                ("aus-account-tests-" + std::to_string(stamp) + "-" +
                 std::to_string(counter.fetch_add(1)));
        std::error_code error;
        fs::create_directories(root_, error);
    }

    TempDir(const TempDir &)            = delete;
    TempDir &operator=(const TempDir &) = delete;

    ~TempDir() noexcept {
        try {
            std::error_code ignored;
            fs::remove_all(root_, ignored);
        } catch (...) {
            std::fprintf(stderr, "FAILED: temp directory cleanup threw\n");
            ++g_failures;
        }
    }

    [[nodiscard]] fs::path path(std::string_view name) const {
        return root_ / std::string(name);
    }

private:
    fs::path root_;
};

std::vector<std::uint8_t> read_raw(const fs::path &path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input.is_open()) {
        return {};
    }
    const std::streampos end_position = input.tellg();
    if (end_position < 0) {
        return {};
    }
    input.seekg(0, std::ios::beg);
    if (!input) {
        return {};
    }
    const auto size = static_cast<std::size_t>(end_position);
    std::vector<std::uint8_t> bytes(size);
    if (!bytes.empty()) {
        input.read(
            reinterpret_cast<char *>(bytes.data()),
            static_cast<std::streamsize>(bytes.size())
        );
        if (!input ||
            input.gcount() != static_cast<std::streamsize>(bytes.size())) {
            return {};
        }
    }
    return bytes;
}

struct AccountSpec {
    std::string issuer;
    std::string label;
    std::string secret_base32;
    domain::TotpSettings settings{};
};

app::AccountInput make_input(AccountSpec spec) {
    app::AccountInput input;
    input.issuer        = std::move(spec.issuer);
    input.label         = std::move(spec.label);
    input.secret_base32 = std::move(spec.secret_base32);
    input.settings      = spec.settings;
    return input;
}

struct AccountRuntimeSpec {
    std::string id;
    std::vector<std::uint8_t> secret;
    domain::TotpSettings settings{};
};

domain::TotpAccount make_runtime_account(AccountRuntimeSpec spec) {
    domain::TotpAccount account;
    account.id       = std::move(spec.id);
    account.issuer   = "Test";
    account.label    = "runtime";
    account.settings = spec.settings;
    account.secret   = domain::SecureBytes(spec.secret);
    return account;
}

domain::TotpSettings make_settings(
    domain::TotpAlgorithm algorithm,
    std::uint32_t period, // NOLINT(bugprone-easily-swappable-parameters)
    std::uint32_t digits
) {
    domain::TotpSettings settings;
    settings.algorithm      = algorithm;
    settings.period_seconds = period;
    settings.digits         = digits;
    return settings;
}

std::string
generate_code(const domain::TotpAccount &account, std::uint64_t unix_time) {
    const auto result =
        app::generate_totp(account.secret.bytes(), unix_time, account.settings);
    expect(result.ok(), "helper generate_totp succeeds");
    return result.otp;
}

void test_base32_decoder() {
    struct ValidVector {
        std::string_view encoded;
        std::string_view decoded;
        std::string_view label;
    };

    const std::array<ValidVector, 10> valid_vectors{{
        {"MY======", "f", "padded one byte"},
        {"MY", "f", "unpadded one byte"},
        {"MZXQ====", "fo", "padded two bytes"},
        {"MZXW6===", "foo", "padded three bytes"},
        {"MZXW6YQ=", "foob", "padded four bytes"},
        {"MZXW6YTB", "fooba", "unpadded five bytes"},
        {"MZXW6YTBOI======", "foobar", "padded six bytes"},
        {"mzxw 6ytb oi", "foobar", "lowercase with spaces"},
        {" mz xw 6y tb oi ", "foobar", "surrounding spaces"},
        {"MZXW6", "foo", "unpadded three bytes"},
    }};

    for (const auto &entry : valid_vectors) {
        auto decoded = app::decode_base32_secret(entry.encoded);
        expect(decoded.has_value(), entry.label);
        if (decoded) {
            expect(
                bytes_equal(decoded->bytes(), byte_span(entry.decoded)),
                entry.label
            );
        }
    }

    const std::string max_unpadded(103, 'A');
    auto max_decoded = app::decode_base32_secret(max_unpadded);
    expect(
        max_decoded.has_value(),
        "103 unpadded characters decode to 64 bytes"
    );
    if (max_decoded) {
        expect(max_decoded->size() == 64, "maximum secret length is accepted");
    }
    auto max_padded = app::decode_base32_secret(max_unpadded + "=");
    expect(max_padded.has_value(), "padded 64-byte secret is accepted");
    if (max_padded) {
        expect(max_padded->size() == 64, "padded maximum secret length");
    }

    expect_base32_error(
        app::decode_base32_secret(""),
        app::Base32ErrorCode::Empty,
        "empty",
        "empty input"
    );
    expect_base32_error(
        app::decode_base32_secret("   "),
        app::Base32ErrorCode::Empty,
        "empty",
        "whitespace input"
    );
    expect_base32_error(
        app::decode_base32_secret("MZ1W6"),
        app::Base32ErrorCode::InvalidCharacter,
        "position 3",
        "invalid digit character",
        3
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW6\t"),
        app::Base32ErrorCode::InvalidCharacter,
        "Invalid Base32 character",
        "tab is not an allowed space",
        6
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW6="),
        app::Base32ErrorCode::InvalidPadding,
        "expected 3",
        "too few padding characters"
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW6===="),
        app::Base32ErrorCode::InvalidPadding,
        "found 4",
        "too many padding characters"
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW6===A"),
        app::Base32ErrorCode::InvalidPadding,
        "cannot follow",
        "data after padding",
        9
    );
    expect_base32_error(
        app::decode_base32_secret("MY="),
        app::Base32ErrorCode::InvalidPadding,
        "expected 6",
        "wrong padding for one byte"
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW6YTB="),
        app::Base32ErrorCode::InvalidPadding,
        "unexpected",
        "padding on full block"
    );
    expect_base32_error(
        app::decode_base32_secret("===="),
        app::Base32ErrorCode::InvalidPadding,
        "only '='",
        "padding-only input"
    );
    expect_base32_error(
        app::decode_base32_secret("M"),
        app::Base32ErrorCode::InvalidLength,
        "cannot encode whole bytes",
        "one-character input",
        1
    );
    expect_base32_error(
        app::decode_base32_secret("MZX"),
        app::Base32ErrorCode::InvalidLength,
        "cannot encode whole bytes",
        "three-character input",
        3
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW6Y"),
        app::Base32ErrorCode::InvalidLength,
        "cannot encode whole bytes",
        "six-character input",
        6
    );
    expect_base32_error(
        app::decode_base32_secret("MZ"),
        app::Base32ErrorCode::NonZeroTrailingBits,
        "trailing bits",
        "non-zero trailing bits in second character",
        2
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW7"),
        app::Base32ErrorCode::NonZeroTrailingBits,
        "trailing bits",
        "non-zero trailing bits in fifth character",
        5
    );
    expect_base32_error(
        app::decode_base32_secret("MZXW6YR"),
        app::Base32ErrorCode::NonZeroTrailingBits,
        "trailing bits",
        "non-zero trailing bits in seventh character",
        7
    );
    expect_base32_error(
        app::decode_base32_secret(std::string(104, 'A')),
        app::Base32ErrorCode::TooLong,
        "64",
        "65-byte decoded secret"
    );
}

void test_generate_totp_vectors() {
    const auto sha1_secret = bytes_from_string("12345678901234567890");
    const auto sha256_secret =
        bytes_from_string("12345678901234567890123456789012");
    const auto sha512_secret = bytes_from_string(
        "1234567890123456789012345678901234567890123456789012345678901234"
    );

    auto sha1_settings = make_settings(domain::TotpAlgorithm::Sha1, 30, 8);
    auto result        = app::generate_totp(sha1_secret, 59, sha1_settings);
    expect(result.ok() && result.otp == "94287082", "RFC SHA-1 t=59");
    result = app::generate_totp(sha1_secret, 1111111109, sha1_settings);
    expect(result.ok() && result.otp == "07081804", "RFC SHA-1 t=1111111109");

    sha1_settings.digits = 6;
    result               = app::generate_totp(sha1_secret, 59, sha1_settings);
    expect(result.ok() && result.otp == "287082", "SHA-1 six digits");

    auto sha256_settings = make_settings(domain::TotpAlgorithm::Sha256, 30, 8);
    result = app::generate_totp(sha256_secret, 59, sha256_settings);
    expect(result.ok() && result.otp == "46119246", "RFC SHA-256 t=59");
    result = app::generate_totp(sha256_secret, 1111111109, sha256_settings);
    expect(result.ok() && result.otp == "68084774", "RFC SHA-256 t=1111111109");

    auto sha512_settings = make_settings(domain::TotpAlgorithm::Sha512, 30, 8);
    result = app::generate_totp(sha512_secret, 59, sha512_settings);
    expect(result.ok() && result.otp == "90693936", "RFC SHA-512 t=59");
    result = app::generate_totp(sha512_secret, 1111111109, sha512_settings);
    expect(result.ok() && result.otp == "25091201", "RFC SHA-512 t=1111111109");

    auto invalid_settings = make_settings(domain::TotpAlgorithm::Sha1, 30, 5);
    result = app::generate_totp(sha1_secret, 59, invalid_settings);
    expect(
        result.status == app::TotpStatus::InvalidParameter,
        "digits below range rejected"
    );
    invalid_settings.digits = 9;
    result = app::generate_totp(sha1_secret, 59, invalid_settings);
    expect(
        result.status == app::TotpStatus::InvalidParameter,
        "digits above range rejected"
    );
    invalid_settings = make_settings(domain::TotpAlgorithm::Sha1, 0, 6);
    result           = app::generate_totp(sha1_secret, 59, invalid_settings);
    expect(
        result.status == app::TotpStatus::InvalidParameter,
        "zero period rejected"
    );
    const auto invalid_algorithm_settings =
        // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
        make_settings(static_cast<domain::TotpAlgorithm>(99), 30, 6);
    result = app::generate_totp(sha1_secret, 59, invalid_algorithm_settings);
    expect(
        result.status == app::TotpStatus::InvalidParameter,
        "invalid algorithm rejected"
    );

    const std::span<const std::uint8_t> empty_secret;
    result = app::generate_totp(empty_secret, 59, sha1_settings);
    expect(
        result.status == app::TotpStatus::InvalidSecretLength,
        "empty secret rejected"
    );
    std::vector<std::uint8_t> long_secret(65, 0x42U);
    result = app::generate_totp(long_secret, 59, sha1_settings);
    expect(
        result.status == app::TotpStatus::InvalidSecretLength,
        "secret longer than 64 bytes rejected"
    );
}

struct TestClocks {
    std::chrono::system_clock::time_point wall{};
    std::chrono::steady_clock::time_point mono{};
};

std::chrono::system_clock::time_point wall_at_millis(std::int64_t millis) {
    return std::chrono::system_clock::time_point{} +
           std::chrono::milliseconds(millis);
}

std::chrono::steady_clock::time_point mono_at_millis(std::int64_t millis) {
    return std::chrono::steady_clock::time_point{} +
           std::chrono::milliseconds(millis);
}

app::TotpRuntime make_runtime(TestClocks &clocks) {
    return app::TotpRuntime(
        [&clocks] { return clocks.wall; },
        [&clocks] { return clocks.mono; }
    );
}

void test_totp_runtime() {
    const auto sha1_secret = bytes_from_string("12345678901234567890");
    const auto settings    = make_settings(domain::TotpAlgorithm::Sha1, 30, 8);
    const auto account =
        make_runtime_account({"account-runtime", sha1_secret, settings});

    TestClocks clocks{wall_at_millis(29000), mono_at_millis(100000)};
    auto runtime = make_runtime(clocks);

    auto first = runtime.evaluate(account);
    expect(first.has_value(), "initial runtime evaluation");
    if (first) {
        expect(first->step_index == 0, "t=29 is step 0");
        expect(first->period_seconds == 30, "view reports period");
        expect(first->digits == 8, "view reports digits");
        expect(first->remaining_seconds == 1, "period - 1 leaves 1 second");
        expect(first->progress_permille == 966, "t=29 progress permille");
        expect(
            first->code == generate_code(account, 29),
            "t=29 code matches shared core"
        );
    }
    const std::string first_code = first ? first->code : std::string{};

    clocks.mono += std::chrono::milliseconds(500);
    auto mid     = runtime.evaluate(account);
    expect(mid.has_value(), "mid-step runtime evaluation");
    if (mid) {
        expect(mid->step_index == 0, "sub-second monotonic advance keeps step");
        expect(mid->remaining_seconds == 1, "remaining stays 1 until boundary");
        expect(mid->progress_permille == 983, "monotonic advances progress");
        expect(mid->code == first_code, "code stable inside a step");
    }

    clocks.mono += std::chrono::milliseconds(500);
    auto rolled  = runtime.evaluate(account);
    expect(rolled.has_value(), "rollover evaluation");
    if (rolled) {
        expect(rolled->step_index == 1, "t=30 is step 1");
        expect(rolled->remaining_seconds == 30, "rollover resets countdown");
        expect(rolled->progress_permille == 0, "rollover resets progress");
        expect(
            rolled->code == generate_code(account, 30),
            "rollover code matches shared core"
        );
        expect(rolled->code != first_code, "rollover changes code");
    }

    clocks.mono += std::chrono::seconds(30);
    auto multi   = runtime.evaluate(account);
    expect(multi.has_value(), "multi-period runtime evaluation");
    if (multi) {
        expect(multi->step_index == 2, "t=60 is step 2");
        expect(multi->remaining_seconds == 30, "multi-period resets countdown");
        expect(multi->progress_permille == 0, "multi-period resets progress");
        expect(
            multi->code == generate_code(account, 60),
            "multi-period code matches shared core"
        );
    }

    clocks.mono  += std::chrono::milliseconds(90000);
    auto skipped  = runtime.evaluate(account);
    expect(skipped.has_value(), "skipped periods evaluation");
    if (skipped) {
        expect(skipped->step_index == 5, "150 seconds is step 5");
        expect(skipped->remaining_seconds == 30, "skipped periods countdown");
        expect(
            skipped->code == generate_code(account, 150),
            "skipped periods code matches shared core"
        );
    }

    {
        TestClocks wall_only{
            wall_at_millis(59000),
            mono_at_millis(5000),
        };
        auto wall_runtime = make_runtime(wall_only);
        auto before       = wall_runtime.evaluate(account);
        expect(before.has_value(), "wall-only initial evaluation");
        if (before) {
            expect(before->step_index == 1, "59 seconds is step 1");
            expect(
                before->remaining_seconds == 1,
                "59 seconds leaves 1 second"
            );
        }
        wall_only.wall += std::chrono::seconds(1);
        auto after      = wall_runtime.evaluate(account);
        expect(after.has_value(), "wall-only rollover evaluation");
        if (after) {
            expect(after->step_index == 2, "forward wall jump re-anchors");
            expect(after->remaining_seconds == 30, "wall re-anchor countdown");
            expect(
                after->code == generate_code(account, 60),
                "wall jump updates code"
            );
        }
    }

    {
        TestClocks subsecond{
            wall_at_millis(59900),
            mono_at_millis(1000),
        };
        auto sub_runtime = make_runtime(subsecond);
        auto almost      = sub_runtime.evaluate(account);
        expect(almost.has_value(), "sub-second boundary initial");
        if (almost) {
            expect(almost->step_index == 1, "59.9 seconds is step 1");
            expect(almost->remaining_seconds == 1, "59.9 leaves 1 second");
            expect(almost->progress_permille == 996, "59.9 progress permille");
        }
        subsecond.mono += std::chrono::milliseconds(100);
        auto boundary   = sub_runtime.evaluate(account);
        expect(boundary.has_value(), "sub-second boundary rollover");
        if (boundary) {
            expect(boundary->step_index == 2, "60.0 seconds is step 2");
            expect(boundary->remaining_seconds == 30, "60.0 resets countdown");
            expect(boundary->progress_permille == 0, "60.0 resets progress");
            expect(
                boundary->code == generate_code(account, 60),
                "sub-second rollover code"
            );
        }
    }

    {
        const auto custom_settings =
            make_settings(domain::TotpAlgorithm::Sha256, 45, 7);
        const auto custom_secret  = bytes_from_string("custom-secret");
        const auto custom_account = make_runtime_account(
            {"custom-period", custom_secret, custom_settings}
        );
        TestClocks clocks_45{
            wall_at_millis(44000),
            mono_at_millis(2000),
        };
        auto custom_runtime = make_runtime(clocks_45);

        auto at_44 = custom_runtime.evaluate(custom_account);
        expect(at_44.has_value(), "custom period t=44");
        if (at_44) {
            expect(at_44->step_index == 0, "44s is first 45s step");
            expect(at_44->remaining_seconds == 1, "44s leaves 1 second");
            expect(at_44->period_seconds == 45, "custom period reported");
            expect(at_44->digits == 7, "custom digits reported");
            expect(at_44->progress_permille == 977, "44/45 progress permille");
            expect(
                at_44->code == generate_code(custom_account, 44),
                "custom t=44 code"
            );
        }

        clocks_45.mono += std::chrono::seconds(1);
        auto at_45      = custom_runtime.evaluate(custom_account);
        expect(at_45.has_value(), "custom period t=45");
        if (at_45) {
            expect(at_45->step_index == 1, "45s is second 45s step");
            expect(at_45->remaining_seconds == 45, "45s resets countdown");
            expect(at_45->progress_permille == 0, "45s resets progress");
            expect(
                at_45->code == generate_code(custom_account, 45),
                "custom t=45 code"
            );
        }

        clocks_45.mono += std::chrono::seconds(45);
        auto at_90      = custom_runtime.evaluate(custom_account);
        expect(at_90.has_value(), "custom period t=90");
        if (at_90) {
            expect(at_90->step_index == 2, "90s is third 45s step");
            expect(at_90->remaining_seconds == 45, "90s countdown");
            expect(
                at_90->code == generate_code(custom_account, 90),
                "custom t=90 code"
            );
        }

        clocks_45.wall = wall_at_millis(134000);
        auto at_134    = custom_runtime.evaluate(custom_account);
        expect(at_134.has_value(), "custom period t=134");
        if (at_134) {
            expect(at_134->step_index == 2, "134s is step 2");
            expect(at_134->remaining_seconds == 1, "134s leaves 1 second");
            expect(
                at_134->code == generate_code(custom_account, 134),
                "custom t=134 code"
            );
        }
        clocks_45.mono += std::chrono::seconds(1);
        auto at_135     = custom_runtime.evaluate(custom_account);
        expect(at_135.has_value(), "custom period t=135");
        if (at_135) {
            expect(at_135->step_index == 3, "135s is step 3");
            expect(at_135->remaining_seconds == 45, "135s resets countdown");
            expect(
                at_135->code == generate_code(custom_account, 135),
                "custom t=135 code"
            );
        }
    }

    {
        TestClocks switch_clocks{
            wall_at_millis(29000),
            mono_at_millis(5000),
        };
        auto switch_runtime = make_runtime(switch_clocks);
        const auto other    = make_runtime_account({
            "other-account",
            bytes_from_string("another-secret"),
            settings,
        });
        auto first_view     = switch_runtime.evaluate(account);
        expect(first_view.has_value(), "account switch initial");
        auto second_view = switch_runtime.evaluate(other);
        expect(second_view.has_value(), "account switch second account");
        if (second_view) {
            expect(
                second_view->code == generate_code(other, 29),
                "switching account uses new secret"
            );
        }

        const auto edited = make_runtime_account({
            "other-account",
            bytes_from_string("changed-secret"),
            settings,
        });
        auto edited_view  = switch_runtime.evaluate(edited);
        expect(edited_view.has_value(), "secret change evaluation");
        if (edited_view) {
            expect(
                edited_view->code == generate_code(edited, 29),
                "secret change invalidates cached code"
            );
        }

        switch_runtime.reset();
        switch_clocks.wall = wall_at_millis(60000);
        auto reset_view    = switch_runtime.evaluate(edited);
        expect(reset_view.has_value(), "evaluation after reset");
        if (reset_view) {
            expect(reset_view->step_index == 2, "reset re-anchors step");
            expect(
                reset_view->code == generate_code(edited, 60),
                "reset re-anchors code"
            );
        }
    }

    {
        TestClocks invalid_clocks{
            wall_at_millis(30000),
            mono_at_millis(0),
        };
        auto invalid_runtime = make_runtime(invalid_clocks);

        auto empty_secret = make_runtime_account({"bad-secret", {}, settings});
        auto empty_result = invalid_runtime.evaluate(empty_secret);
        expect(!empty_result.has_value(), "runtime rejects empty secret");
        if (!empty_result) {
            expect_error(
                empty_result.error(),
                app::VaultErrorCode::InvalidArgument,
                "runtime empty secret error"
            );
        }

        auto bad_period    = make_runtime_account({
            "bad-period",
            sha1_secret,
            make_settings(domain::TotpAlgorithm::Sha1, 0, 6),
        });
        auto period_result = invalid_runtime.evaluate(bad_period);
        expect(!period_result.has_value(), "runtime rejects zero period");
        if (!period_result) {
            expect_error(
                period_result.error(),
                app::VaultErrorCode::InvalidArgument,
                "runtime zero period error"
            );
        }

        auto bad_digits    = make_runtime_account({
            "bad-digits",
            sha1_secret,
            make_settings(domain::TotpAlgorithm::Sha1, 30, 9),
        });
        auto digits_result = invalid_runtime.evaluate(bad_digits);
        expect(!digits_result.has_value(), "runtime rejects bad digits");
        if (!digits_result) {
            expect_error(
                digits_result.error(),
                app::VaultErrorCode::InvalidArgument,
                "runtime bad digits error"
            );
        }

        auto bad_algorithm    = make_runtime_account({
            "bad-algorithm",
            sha1_secret,
            // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
            make_settings(static_cast<domain::TotpAlgorithm>(99), 30, 6),
        });
        auto algorithm_result = invalid_runtime.evaluate(bad_algorithm);
        expect(!algorithm_result.has_value(), "runtime rejects bad algorithm");
        if (!algorithm_result) {
            expect_error(
                algorithm_result.error(),
                app::VaultErrorCode::InvalidArgument,
                "runtime bad algorithm error"
            );
        }
    }
}

void test_account_service() {
    TempDir dir;
    const fs::path path = dir.path("vault.aus");
    bool fail_writes    = false;
    app::FileVaultStore store(path, [&fail_writes](app::WriteFaultPoint point) {
        return fail_writes && point == app::WriteFaultPoint::AfterTempWrite;
    });
    app::VaultService vault(store);
    app::AccountService accounts(vault);

    const auto add_before_create = accounts.add_account(make_input({
        "Acme",
        "alice@example.com",
        "jbsw y3dp ehpk 3pxp",
        make_settings(domain::TotpAlgorithm::Sha256, 45, 7),
    }));
    expect(!add_before_create.has_value(), "adding while vault is empty fails");
    if (!add_before_create) {
        expect_error(
            add_before_create.error(),
            app::VaultErrorCode::Locked,
            "add before create error"
        );
    }

    constexpr std::string_view kMasterPassword = "accounts-master-pass";
    expect(
        vault.create(kMasterPassword, {}).has_value(),
        "create vault for account tests"
    );

    const std::string special_secret = "Hello!\xDE\xAD\xBE\xEF";
    auto added_first                 = accounts.add_account(make_input({
        "Acme",
        "alice@example.com",
        "jbsw y3dp ehpk 3pxp",
        make_settings(domain::TotpAlgorithm::Sha256, 45, 7),
    }));
    expect(added_first.has_value(), "add first account");
    const std::string first_id = added_first ? *added_first : std::string{};
    expect(first_id.size() == 32, "account id is 32 hex characters");

    auto added_second = accounts.add_account(make_input({
        "Caf\xC3\xA9 \xE2\x98\x95",
        "\xE7\x94\xA8\xE6\x88\xB7@example.com",
        "MZXW6YTBOI",
        make_settings(domain::TotpAlgorithm::Sha1, 30, 6),
    }));
    expect(added_second.has_value(), "add Unicode account");
    const std::string second_id = added_second ? *added_second : std::string{};
    expect(
        !first_id.empty() && !second_id.empty() && first_id != second_id,
        "account ids are unique"
    );

    const auto *initial_data = vault.data();
    expect(
        initial_data != nullptr && initial_data->accounts.size() == 2,
        "two accounts stored in vault"
    );
    if (initial_data != nullptr && initial_data->accounts.size() == 2) {
        const auto &first = initial_data->accounts[0];
        expect(first.id == first_id, "first account id stored");
        expect(first.issuer == "Acme", "first account issuer stored");
        expect(
            first.label == "alice@example.com",
            "first account label stored"
        );
        expect(
            first.settings.algorithm == domain::TotpAlgorithm::Sha256 &&
                first.settings.period_seconds == 45 &&
                first.settings.digits == 7,
            "first account settings stored"
        );
        expect(
            bytes_equal(
                first.secret.bytes(),
                byte_span(
                    std::string_view(
                        special_secret.data(),
                        special_secret.size()
                    )
                )
            ),
            "Base32 secret decoded into secure buffer"
        );
    }

    const auto disk_after_add = read_raw(path);
    expect(!disk_after_add.empty(), "vault file written");
    expect(
        !contains_text(disk_after_add, "Acme") &&
            !contains_text(disk_after_add, "alice@example.com") &&
            !contains_text(disk_after_add, "jbsw") &&
            !contains_text(disk_after_add, "MZXW6YTBOI"),
        "vault file contains no plaintext account fields or secrets"
    );

    auto all_accounts = accounts.search_accounts();
    expect(all_accounts.has_value(), "blank search lists accounts");
    if (all_accounts) {
        expect(all_accounts->size() == 2, "all accounts returned");
        bool found_first = false;
        for (const auto &summary : *all_accounts) {
            if (summary.id == first_id) {
                found_first = true;
                expect(summary.issuer == "Acme", "summary issuer");
                expect(summary.label == "alice@example.com", "summary label");
                expect(
                    summary.settings.algorithm ==
                            domain::TotpAlgorithm::Sha256 &&
                        summary.settings.period_seconds == 45 &&
                        summary.settings.digits == 7,
                    "summary settings"
                );
            }
        }
        expect(found_first, "summary contains first account");
    }

    auto search_issuer = accounts.search_accounts("  ACME  ");
    expect(
        search_issuer.has_value() && search_issuer->size() == 1 &&
            search_issuer->front().id == first_id,
        "issuer search is trimmed and case-insensitive"
    );
    auto search_label = accounts.search_accounts("EXAMPLE.COM");
    expect(
        search_label.has_value() && search_label->size() == 2,
        "label search matches both accounts"
    );
    auto search_unicode = accounts.search_accounts("\xE2\x98\x95");
    expect(
        search_unicode.has_value() && search_unicode->size() == 1 &&
            search_unicode->front().id == second_id,
        "Unicode issuer search"
    );
    auto search_unicode_label =
        accounts.search_accounts("\xE7\x94\xA8\xE6\x88\xB7");
    expect(
        search_unicode_label.has_value() && search_unicode_label->size() == 1 &&
            search_unicode_label->front().id == second_id,
        "Unicode label search"
    );
    auto search_missing = accounts.search_accounts("no-such-account");
    expect(
        search_missing.has_value() && search_missing->empty(),
        "unmatched search returns empty list"
    );

    app::AccountUpdate keep_secret;
    keep_secret.issuer        = "Acme Corp";
    keep_secret.label         = "alice+work@example.com";
    keep_secret.secret_base32 = std::nullopt;
    keep_secret.settings = make_settings(domain::TotpAlgorithm::Sha1, 30, 6);
    auto kept            = accounts.update_account(first_id, keep_secret);
    expect(kept.has_value(), "update account without replacing secret");
    if (initial_data != nullptr) {
        const auto &accounts_now = vault.data()->accounts;
        const auto found         = std::find_if(
            accounts_now.begin(),
            accounts_now.end(),
            [&first_id](const domain::TotpAccount &account) {
                return account.id == first_id;
            }
        );
        expect(found != accounts_now.end(), "updated account still exists");
        if (found != accounts_now.end()) {
            expect(found->issuer == "Acme Corp", "updated issuer");
            expect(found->label == "alice+work@example.com", "updated label");
            expect(
                found->settings.algorithm == domain::TotpAlgorithm::Sha1 &&
                    found->settings.period_seconds == 30 &&
                    found->settings.digits == 6,
                "updated settings"
            );
            expect(
                bytes_equal(
                    found->secret.bytes(),
                    byte_span(
                        std::string_view(
                            special_secret.data(),
                            special_secret.size()
                        )
                    )
                ),
                "update without new secret keeps old secret"
            );
        }
    }

    app::AccountUpdate replace_secret;
    replace_secret.issuer        = "Acme";
    replace_secret.label         = "alice@example.com";
    replace_secret.secret_base32 = "MZXW6===";
    replace_secret.settings =
        make_settings(domain::TotpAlgorithm::Sha256, 45, 7);
    expect(
        accounts.update_account(first_id, replace_secret).has_value(),
        "update account secret"
    );
    if (vault.data() != nullptr && !vault.data()->accounts.empty()) {
        const auto &updated = vault.data()->accounts[0];
        expect(updated.id == first_id, "update preserves id");
        expect(
            bytes_equal(updated.secret.bytes(), byte_span("foo")),
            "updated secret replaced"
        );
    }

    const auto disk_before_invalid      = read_raw(path);
    auto invalid_update_secret          = replace_secret;
    invalid_update_secret.secret_base32 = "MZ";
    auto bad_secret_update =
        accounts.update_account(first_id, invalid_update_secret);
    expect(!bad_secret_update.has_value(), "invalid update secret rejected");
    if (!bad_secret_update) {
        expect_error(
            bad_secret_update.error(),
            app::VaultErrorCode::InvalidBase32,
            "invalid update secret error"
        );
        expect_contains(
            bad_secret_update.error().message,
            "trailing",
            "invalid update secret message"
        );
    }

    auto invalid_update_padding          = replace_secret;
    invalid_update_padding.secret_base32 = "MZXW6=";
    auto bad_padding_update =
        accounts.update_account(first_id, invalid_update_padding);
    expect(!bad_padding_update.has_value(), "bad padding update rejected");
    if (!bad_padding_update) {
        expect_error(
            bad_padding_update.error(),
            app::VaultErrorCode::InvalidBase32,
            "bad padding update error"
        );
        expect_contains(
            bad_padding_update.error().message,
            "padding",
            "bad padding update message"
        );
    }

    auto invalid_update_issuer = replace_secret;
    invalid_update_issuer.issuer.clear();
    auto bad_issuer_update =
        accounts.update_account(first_id, invalid_update_issuer);
    expect(!bad_issuer_update.has_value(), "empty issuer update rejected");
    if (!bad_issuer_update) {
        expect_error(
            bad_issuer_update.error(),
            app::VaultErrorCode::InvalidAccountField,
            "empty issuer update error"
        );
        expect_contains(
            bad_issuer_update.error().message,
            "Issuer",
            "empty issuer update message"
        );
    }

    auto missing_update = accounts.update_account("missing-id", replace_secret);
    expect(!missing_update.has_value(), "update missing account rejected");
    if (!missing_update) {
        expect_error(
            missing_update.error(),
            app::VaultErrorCode::AccountNotFound,
            "update missing account error"
        );
    }
    expect(
        read_raw(path) == disk_before_invalid,
        "invalid updates leave vault file unchanged"
    );

    auto expect_add_fails = [&accounts](
                                const app::AccountInput &input,
                                app::VaultErrorCode expected_code,
                                std::string_view expected_message,
                                std::string_view label
                            ) {
        auto result = accounts.add_account(input);
        expect(!result.has_value(), label);
        if (!result) {
            expect_error(result.error(), expected_code, label);
            if (expected_message.size() != 0) {
                expect_contains(
                    result.error().message,
                    expected_message,
                    label
                );
            }
        }
    };

    app::AccountInput baseline = make_input({
        "Issuer",
        "label",
        "MZXW6YTBOI",
        make_settings(domain::TotpAlgorithm::Sha1, 30, 6),
    });

    auto empty_secret = baseline;
    empty_secret.secret_base32.clear();
    expect_add_fails(
        empty_secret,
        app::VaultErrorCode::InvalidBase32,
        "empty",
        "empty secret rejected"
    );
    auto spaces_secret          = baseline;
    spaces_secret.secret_base32 = "   ";
    expect_add_fails(
        spaces_secret,
        app::VaultErrorCode::InvalidBase32,
        "empty",
        "whitespace-only secret rejected"
    );
    auto invalid_char          = baseline;
    invalid_char.secret_base32 = "MZ1W6";
    expect_add_fails(
        invalid_char,
        app::VaultErrorCode::InvalidBase32,
        "position 3",
        "invalid Base32 character rejected"
    );
    auto bad_padding          = baseline;
    bad_padding.secret_base32 = "MZXW6=";
    expect_add_fails(
        bad_padding,
        app::VaultErrorCode::InvalidBase32,
        "padding",
        "bad Base32 padding rejected"
    );
    auto trailing_bits          = baseline;
    trailing_bits.secret_base32 = "MZ";
    expect_add_fails(
        trailing_bits,
        app::VaultErrorCode::InvalidBase32,
        "trailing",
        "non-zero trailing bits rejected"
    );
    auto too_long_secret          = baseline;
    too_long_secret.secret_base32 = std::string(104, 'A');
    expect_add_fails(
        too_long_secret,
        app::VaultErrorCode::InvalidBase32,
        "64",
        "secret longer than 64 bytes rejected"
    );
    auto empty_issuer = baseline;
    empty_issuer.issuer.clear();
    expect_add_fails(
        empty_issuer,
        app::VaultErrorCode::InvalidAccountField,
        "Issuer",
        "empty issuer rejected"
    );
    auto blank_issuer   = baseline;
    blank_issuer.issuer = "   ";
    expect_add_fails(
        blank_issuer,
        app::VaultErrorCode::InvalidAccountField,
        "Issuer",
        "blank issuer rejected"
    );
    auto empty_label = baseline;
    empty_label.label.clear();
    expect_add_fails(
        empty_label,
        app::VaultErrorCode::InvalidAccountField,
        "Label",
        "empty label rejected"
    );
    auto control_label  = baseline;
    control_label.label = "bad\nlabel";
    expect_add_fails(
        control_label,
        app::VaultErrorCode::InvalidAccountField,
        "control",
        "control character in label rejected"
    );
    auto invalid_utf8_issuer   = baseline;
    invalid_utf8_issuer.issuer = std::string("\xFF", 1);
    expect_add_fails(
        invalid_utf8_issuer,
        app::VaultErrorCode::InvalidAccountField,
        "UTF-8",
        "invalid UTF-8 issuer rejected"
    );
    auto long_issuer   = baseline;
    long_issuer.issuer = std::string(4097, 'a');
    expect_add_fails(
        long_issuer,
        app::VaultErrorCode::InvalidAccountField,
        "too long",
        "overlong issuer rejected"
    );
    auto bad_digits_low     = baseline;
    bad_digits_low.settings = make_settings(domain::TotpAlgorithm::Sha1, 30, 5);
    expect_add_fails(
        bad_digits_low,
        app::VaultErrorCode::InvalidAccountField,
        "Digits",
        "digits below range rejected"
    );
    auto bad_digits_high = baseline;
    bad_digits_high.settings =
        make_settings(domain::TotpAlgorithm::Sha1, 30, 9);
    expect_add_fails(
        bad_digits_high,
        app::VaultErrorCode::InvalidAccountField,
        "Digits",
        "digits above range rejected"
    );
    auto zero_period     = baseline;
    zero_period.settings = make_settings(domain::TotpAlgorithm::Sha1, 0, 6);
    expect_add_fails(
        zero_period,
        app::VaultErrorCode::InvalidAccountField,
        "Period",
        "zero period rejected"
    );
    auto bad_algorithm = baseline;
    bad_algorithm.settings =
        // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
        make_settings(static_cast<domain::TotpAlgorithm>(99), 30, 6);
    expect_add_fails(
        bad_algorithm,
        app::VaultErrorCode::InvalidAccountField,
        "algorithm",
        "invalid algorithm rejected"
    );

    expect(
        vault.data() != nullptr && vault.data()->accounts.size() == 2,
        "invalid adds leave account list unchanged"
    );

    auto added_max = accounts.add_account(make_input({
        "MaxSecret",
        "max@example.com",
        std::string(103, 'A') + "=",
        make_settings(domain::TotpAlgorithm::Sha512, 60, 8),
    }));
    expect(added_max.has_value(), "account with 64-byte secret accepted");
    const std::string max_id = added_max ? *added_max : std::string{};
    if (vault.data() != nullptr && vault.data()->accounts.size() == 3) {
        const auto &max_account = vault.data()->accounts[2];
        expect(max_account.secret.size() == 64, "64-byte secret stored");
    }

    const auto disk_before_fault  = read_raw(path);
    fs::path temp_path            = path;
    temp_path                    += ".tmp";
    fail_writes                   = true;

    auto failed_add = accounts.add_account(make_input({
        "Faulted",
        "fault@example.com",
        "MZXW6YTBOI",
        make_settings(domain::TotpAlgorithm::Sha1, 30, 6),
    }));
    expect(!failed_add.has_value(), "faulted add fails");
    if (!failed_add) {
        expect_error(
            failed_add.error(),
            app::VaultErrorCode::IoError,
            "faulted add error"
        );
    }
    expect(
        vault.data() != nullptr && vault.data()->accounts.size() == 3,
        "faulted add leaves memory unchanged"
    );
    expect(
        read_raw(path) == disk_before_fault,
        "faulted add leaves disk unchanged"
    );
    expect(!fs::exists(temp_path), "faulted add removes temp file");

    auto faulted_update = accounts.update_account(first_id, keep_secret);
    expect(!faulted_update.has_value(), "faulted update fails");
    if (!faulted_update) {
        expect_error(
            faulted_update.error(),
            app::VaultErrorCode::IoError,
            "faulted update error"
        );
    }
    if (vault.data() != nullptr && !vault.data()->accounts.empty()) {
        expect(
            vault.data()->accounts[0].issuer == "Acme",
            "faulted update leaves memory unchanged"
        );
    }
    expect(
        read_raw(path) == disk_before_fault,
        "faulted update leaves disk unchanged"
    );
    expect(!fs::exists(temp_path), "faulted update removes temp file");

    auto faulted_delete = accounts.delete_account(second_id);
    expect(!faulted_delete.has_value(), "faulted delete fails");
    if (!faulted_delete) {
        expect_error(
            faulted_delete.error(),
            app::VaultErrorCode::IoError,
            "faulted delete error"
        );
    }
    expect(
        vault.data() != nullptr && vault.data()->accounts.size() == 3,
        "faulted delete leaves memory unchanged"
    );
    expect(
        read_raw(path) == disk_before_fault,
        "faulted delete leaves disk unchanged"
    );
    expect(!fs::exists(temp_path), "faulted delete removes temp file");

    fail_writes = false;
    expect(
        accounts.delete_account(second_id).has_value(),
        "delete account succeeds after fault clears"
    );
    expect(
        vault.data() != nullptr && vault.data()->accounts.size() == 2,
        "delete removes account from memory"
    );
    expect(
        !accounts.delete_account(second_id).has_value(),
        "delete missing account fails"
    );
    auto missing_delete = accounts.delete_account(second_id);
    if (!missing_delete) {
        expect_error(
            missing_delete.error(),
            app::VaultErrorCode::AccountNotFound,
            "delete missing account error"
        );
    }
    expect(
        accounts.delete_account(max_id).has_value(),
        "delete max-secret account"
    );
    expect(
        vault.data() != nullptr && vault.data()->accounts.size() == 1,
        "one account remains before lock"
    );

    vault.lock();
    expect(vault.data() == nullptr, "locked vault hides account data");
    expect_error(
        accounts.add_account(baseline).error(),
        app::VaultErrorCode::Locked,
        "add while locked error"
    );
    expect_error(
        accounts.update_account(first_id, keep_secret).error(),
        app::VaultErrorCode::Locked,
        "update while locked error"
    );
    expect_error(
        accounts.delete_account(first_id).error(),
        app::VaultErrorCode::Locked,
        "delete while locked error"
    );
    expect_error(
        accounts.search_accounts().error(),
        app::VaultErrorCode::Locked,
        "search while locked error"
    );
    auto locked_commit = vault.commit(domain::VaultData{});
    expect(!locked_commit.has_value(), "commit while locked fails");
    if (!locked_commit) {
        expect_error(
            locked_commit.error(),
            app::VaultErrorCode::Locked,
            "commit while locked error"
        );
    }

    auto unlocked = vault.unlock(kMasterPassword);
    expect(unlocked.has_value(), "unlock vault after account edits");
    const auto *unlocked_data = vault.data();
    expect(
        unlocked_data != nullptr && unlocked_data->accounts.size() == 1,
        "account changes persisted"
    );
    if (unlocked_data != nullptr && !unlocked_data->accounts.empty()) {
        const auto &persisted = unlocked_data->accounts[0];
        expect(persisted.id == first_id, "persisted account id");
        expect(persisted.issuer == "Acme", "persisted issuer");
        expect(persisted.label == "alice@example.com", "persisted label");
        expect(
            persisted.settings.algorithm == domain::TotpAlgorithm::Sha256 &&
                persisted.settings.period_seconds == 45 &&
                persisted.settings.digits == 7,
            "persisted settings"
        );
        expect(
            bytes_equal(persisted.secret.bytes(), byte_span("foo")),
            "persisted secret"
        );
    }
}

void test_account_category() {
    TempDir dir;
    const fs::path path = dir.path("vault.aus");
    app::FileVaultStore store(path);
    app::VaultService vault(store);
    app::AccountService accounts(vault);

    expect(
        vault.create("category-master-pass", {}).has_value(),
        "create vault for category tests"
    );

    // An account added with an explicit category stores that category.
    app::AccountInput finance_input = make_input({
        "Finance Co",
        "billing@finance.co",
        "jbsw y3dp ehpk 3pxp",
        make_settings(domain::TotpAlgorithm::Sha1, 30, 6),
    });
    finance_input.category          = domain::AccountCategory::Finance;
    auto added_finance              = accounts.add_account(finance_input);
    expect(added_finance.has_value(), "add account with a Finance category");
    const std::string finance_id =
        added_finance ? *added_finance : std::string{};

    // An account added without a category gets the default.
    auto added_default = accounts.add_account(make_input({
        "Default Co",
        "default@example.com",
        "jbsw y3dp ehpk 3pxp",
        make_settings(domain::TotpAlgorithm::Sha1, 30, 6),
    }));
    expect(added_default.has_value(), "add account with the default category");
    const std::string default_id =
        added_default ? *added_default : std::string{};

    const auto *stored = vault.data();
    expect(
        stored != nullptr && stored->accounts.size() == 2,
        "two accounts stored"
    );
    if (stored != nullptr && stored->accounts.size() == 2) {
        for (const auto &account : stored->accounts) {
            if (account.id == finance_id) {
                expect(
                    account.category == domain::AccountCategory::Finance,
                    "stored account carries its category"
                );
            } else if (account.id == default_id) {
                expect(
                    account.category == domain::kDefaultAccountCategory,
                    "account without a category defaults"
                );
            }
        }
    }

    // Updating with a category changes it; updating without one keeps it.
    app::AccountUpdate to_work;
    to_work.issuer   = "Finance Co";
    to_work.label    = "billing@finance.co";
    to_work.category = domain::AccountCategory::Work;
    to_work.settings = make_settings(domain::TotpAlgorithm::Sha1, 30, 6);
    expect(
        accounts.update_account(finance_id, to_work).has_value(),
        "update account category"
    );

    app::AccountUpdate keep_category;
    keep_category.issuer   = "Finance Co";
    keep_category.label    = "billing@finance.co";
    keep_category.settings = make_settings(domain::TotpAlgorithm::Sha1, 30, 6);
    expect(
        accounts.update_account(finance_id, keep_category).has_value(),
        "update account without touching its category"
    );

    const auto *after = vault.data();
    if (after != nullptr) {
        for (const auto &account : after->accounts) {
            if (account.id == finance_id) {
                expect(
                    account.category == domain::AccountCategory::Work,
                    "category update applies and an omitted category is kept"
                );
            }
        }
    }

    // Search summaries carry the category.
    auto summaries = accounts.search_accounts();
    expect(summaries.has_value(), "search returns summaries");
    if (summaries) {
        bool saw_finance = false;
        bool saw_default = false;
        for (const auto &summary : *summaries) {
            if (summary.id == finance_id) {
                saw_finance = true;
                expect(
                    summary.category == domain::AccountCategory::Work,
                    "summary carries the updated category"
                );
            } else if (summary.id == default_id) {
                saw_default = true;
                expect(
                    summary.category == domain::kDefaultAccountCategory,
                    "summary carries the default category"
                );
            }
        }
        expect(saw_finance && saw_default, "both accounts searched");
    }
}

} // namespace

int main() {
    try {
        test_base32_decoder();
        test_generate_totp_vectors();
        test_totp_runtime();
        test_account_service();
        test_account_category();
    } catch (...) {
        return 1;
    }
    return g_failures == 0 ? 0 : 1;
}
