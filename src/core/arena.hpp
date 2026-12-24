// Bump allocator. Objects live until the arena is reset or destroyed, and no destructor runs.
#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace gijk {

class Arena {
public:
    static constexpr std::size_t kDefaultChunk = 64 * 1024;

    explicit Arena(std::size_t chunk_size = kDefaultChunk) : chunk_size_(chunk_size ? chunk_size : 1) {}
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;
    // A moved-from arena is empty and can be used again.
    Arena(Arena&& other) noexcept
        : chunks_(std::exchange(other.chunks_, {})), cursor_(std::exchange(other.cursor_, nullptr)),
          left_(std::exchange(other.left_, 0)), used_(std::exchange(other.used_, 0)),
          chunk_size_(other.chunk_size_) {}
    Arena& operator=(Arena&&) = delete;

    // `align` must be a power of two. Never returns null: running out of memory stops the compiler.
    void* allocate(std::size_t size, std::size_t align) {
        assert(align != 0 && (align & (align - 1)) == 0);
        std::size_t skip = padding(cursor_, align);
        if (cursor_ == nullptr || skip > left_ || size > left_ - skip) {
            if (size > std::numeric_limits<std::size_t>::max() - align) std::abort();
            grow(size + align);
            skip = padding(cursor_, align);
        }
        std::byte* result = cursor_ + skip;
        cursor_ = result + size;
        left_ -= skip + size;
        used_ += size;
        return result;
    }

    template <class T, class... Args>
    T* create(Args&&... args) {
        static_assert(std::is_trivially_destructible_v<T>, "the arena never runs destructors");
        return ::new (allocate(sizeof(T), alignof(T))) T(std::forward<Args>(args)...);
    }

    // `count` value-initialized items.
    template <class T>
    std::span<T> create_array(std::size_t count) {
        static_assert(std::is_trivially_destructible_v<T>, "the arena never runs destructors");
        if (count == 0) return {};
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) std::abort();
        T* items = static_cast<T*>(allocate(count * sizeof(T), alignof(T)));
        std::uninitialized_value_construct_n(items, count);
        return {items, count};
    }

    std::string_view copy(std::string_view text) {
        if (text.empty()) return {};
        char* bytes = static_cast<char*>(allocate(text.size(), 1));
        std::memcpy(bytes, text.data(), text.size());
        return {bytes, text.size()};
    }

    // Frees everything. Every pointer into the arena becomes invalid.
    void reset() {
        chunks_.clear();
        cursor_ = nullptr;
        left_ = 0;
        used_ = 0;
    }

    // Bytes asked for, without padding.
    std::size_t bytes_used() const { return used_; }

private:
    static std::size_t padding(const std::byte* at, std::size_t align) {
        return static_cast<std::size_t>((0 - reinterpret_cast<std::uintptr_t>(at)) & (align - 1));
    }

    void grow(std::size_t at_least) {
        const std::size_t size = at_least > chunk_size_ ? at_least : chunk_size_;
        std::byte* bytes = new (std::nothrow) std::byte[size];
        if (bytes == nullptr) std::abort();
        chunks_.emplace_back(bytes);
        cursor_ = bytes;
        left_ = size;
    }

    std::vector<std::unique_ptr<std::byte[]>> chunks_;
    std::byte* cursor_ = nullptr;
    std::size_t left_ = 0;
    std::size_t used_ = 0;
    std::size_t chunk_size_;
};

} // namespace gijk
