#include <aus/desktop/ui/resources.hpp>

#include <cstring>

namespace aus::desktop::ui {

// Buffer capacity is taken first and the entry limit second; both are plain
// sizes by design, and the order is part of the documented API.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
TextCache::TextCache(std::size_t capacity_bytes, std::size_t max_entries)
    : capacity_(capacity_bytes == 0 ? kDefaultCapacityBytes : capacity_bytes)
    , max_entries_(max_entries == 0 ? 1 : max_entries) {
    buffer_.resize(capacity_);
    entries_.reserve(max_entries_);
}

std::string_view TextCache::intern(std::string_view text) {
    if (text.empty() || text.size() > capacity_) {
        return {};
    }

    for (std::size_t index = 0; index < entries_.size(); ++index) {
        const Entry &entry = entries_[index];
        if (entry.length == text.size() && std::memcmp(
                                               buffer_.data() + entry.offset,
                                               text.data(),
                                               text.size()
                                           ) == 0) {
            return {
                reinterpret_cast<const char *>(buffer_.data() + entry.offset),
                entry.length
            };
        }
    }

    if (entries_.size() >= max_entries_) {
        evict_oldest();
    }
    if (write_offset_ + text.size() > capacity_) {
        reset();
    }

    const std::size_t offset = write_offset_;
    std::memcpy(buffer_.data() + offset, text.data(), text.size());
    write_offset_ += text.size();
    entries_.push_back(
        Entry{
            static_cast<std::uint32_t>(offset),
            static_cast<std::uint32_t>(text.size())
        }
    );

    return {
        reinterpret_cast<const char *>(buffer_.data() + offset),
        text.size()
    };
}

void TextCache::reset() noexcept {
    write_offset_ = 0;
    entries_.clear();
}

void TextCache::evict_oldest() noexcept {
    if (!entries_.empty()) {
        entries_.erase(entries_.begin());
    }
}

} // namespace aus::desktop::ui