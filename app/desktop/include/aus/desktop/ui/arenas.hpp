#pragma once

#include <cstddef>
#include <cstdint>
#include <new>
#include <type_traits>
#include <utility>

namespace aus::desktop::ui {

/// A fixed-capacity bump allocator.
///
/// Memory is handed out by advancing a single offset; there is no
/// per-allocation bookkeeping and no individual deallocation. `reset` rewinds
/// the offset without running destructors, so arena types must not own heap
/// resources (see `make`). The arena owns its backing buffer and is itself a
/// normal long-lived object, never arena-allocated.
class BumpArena {
public:
    static constexpr std::size_t kDefaultAlignment = alignof(std::max_align_t);

    explicit BumpArena(std::size_t capacity = 0) {
        if (capacity != 0) {
            reserve(capacity);
        }
    }

    BumpArena(const BumpArena &)            = delete;
    BumpArena &operator=(const BumpArena &) = delete;
    BumpArena(BumpArena &&)                 = delete;
    BumpArena &operator=(BumpArena &&)      = delete;

    ~BumpArena() {
        ::operator delete(buffer_, std::align_val_t(kDefaultAlignment));
    }

    /// (Re)allocates the backing buffer, discarding every live allocation.
    void reserve(std::size_t capacity) {
        if (capacity == capacity_) {
            return;
        }
        ::operator delete(buffer_, std::align_val_t(kDefaultAlignment));
        buffer_ =
            capacity == 0
                ? nullptr
                : ::operator new(capacity, std::align_val_t(kDefaultAlignment));
        capacity_ = capacity;
        offset_   = 0;
    }

    /// Returns `size` bytes aligned to `alignment`, or `nullptr` when the arena
    /// cannot satisfy the request without exceeding its capacity.
    [[nodiscard]] void *allocate(
        std::size_t size,
        std::size_t alignment = kDefaultAlignment
    ) noexcept {
        if (size == 0 || alignment == 0 || alignment > kDefaultAlignment) {
            return nullptr;
        }
        const std::size_t aligned_offset =
            (offset_ + alignment - 1) / alignment * alignment;
        if (aligned_offset > capacity_ || size > capacity_ - aligned_offset) {
            return nullptr;
        }
        void *pointer = static_cast<std::uint8_t *>(buffer_) + aligned_offset;
        offset_       = aligned_offset + size;
        return pointer;
    }

    /// Constructs a `T` in the arena and returns it, or `nullptr` when the
    /// arena cannot satisfy the request.
    ///
    /// `reset` rewinds the arena without running destructors, so `T` must not
    /// own heap resources: its data members must be trivially copyable values,
    /// handles, ids, `string_view`s, or raw pointers (widgets satisfy this by
    /// design; their virtual destructor frees nothing). A type that owns heap
    /// memory would leak on `reset`, so keep owning resources out of arena
    /// types and store them in long-lived owners such as `TextCache` instead.
    template <typename T, typename... Args>
    [[nodiscard]] T *make(Args &&...args) {
        static_assert(
            std::is_object_v<T> && !std::is_const_v<T> &&
                !std::is_volatile_v<T>,
            "make<T> requires a non-const object type"
        );
        void *memory = allocate(
            sizeof(T),
            alignof(T) > kDefaultAlignment ? kDefaultAlignment : alignof(T)
        );
        if (memory == nullptr) {
            return nullptr;
        }
        return ::new (memory) T(std::forward<Args>(args)...);
    }

    /// Rewinds the arena. Does not run destructors, which is safe only for the
    /// heap-free types `make` is meant for (see its documentation).
    void reset() noexcept { offset_ = 0; }

    [[nodiscard]] std::size_t used() const noexcept { return offset_; }
    [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return offset_ == 0; }

private:
    void *buffer_         = nullptr;
    std::size_t capacity_ = 0;
    std::size_t offset_   = 0;
};

/// Long-lived arena for resources that survive screen rebuilds: skin tables,
/// the bounded text cache, and renderer resource descriptors. Reset only on
/// shutdown or a theme/resource change.
class ResourceArena final : public BumpArena {
public:
    using BumpArena::BumpArena;
};

/// Arena for the widget tree. Reset and rebuilt whenever the screen changes.
class ScreenArena final : public BumpArena {
public:
    using BumpArena::BumpArena;
};

/// Per-frame arena for draw commands and layout scratch. Reset every frame.
class FrameArena final : public BumpArena {
public:
    using BumpArena::BumpArena;
};

} // namespace aus::desktop::ui