#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace aus::desktop::ui {

/// A bounded interning cache for UI text.
///
/// Copies of interned strings live in a fixed byte buffer and `intern` returns
/// stable views into it. The cache is bounded by `capacity_bytes` and
/// `max_entries`: reaching the entry limit evicts the oldest entry, and a full
/// buffer clears the whole cache. Returned views stay valid only until their
/// entry is evicted or the cache is reset, so callers must not hold them across
/// many interning operations. This is a starting point for the resource layer;
/// the renderer adds a proper glyph cache on top in a later phase.
///
/// The cache owns its buffers as a normal long-lived resource (it is not
/// arena-allocated), which keeps it independent of the bump arenas' fixed
/// capacity.
class TextCache {
public:
    static constexpr std::size_t kDefaultCapacityBytes = 8192;
    static constexpr std::size_t kDefaultMaxEntries    = 128;

    TextCache(
        std::size_t capacity_bytes = kDefaultCapacityBytes,
        std::size_t max_entries    = kDefaultMaxEntries
    );

    TextCache(const TextCache &)            = delete;
    TextCache &operator=(const TextCache &) = delete;

    /// Returns a view of `text` stored in the cache, or an empty view when the
    /// text is empty.
    [[nodiscard]] std::string_view intern(std::string_view text);

    /// Drops every entry and rewinds the buffer.
    void reset() noexcept;

    [[nodiscard]] std::size_t entry_count() const noexcept {
        return entries_.size();
    }
    [[nodiscard]] std::size_t capacity_bytes() const noexcept {
        return capacity_;
    }
    [[nodiscard]] std::size_t max_entries() const noexcept {
        return max_entries_;
    }
    [[nodiscard]] std::size_t used_bytes() const noexcept {
        return write_offset_;
    }

private:
    struct Entry {
        std::uint32_t offset;
        std::uint32_t length;
    };

    void evict_oldest() noexcept;

    std::size_t capacity_;
    std::size_t max_entries_;
    std::size_t write_offset_ = 0;
    std::vector<std::uint8_t> buffer_;
    std::vector<Entry> entries_;
};

} // namespace aus::desktop::ui