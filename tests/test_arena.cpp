#include "core/arena.hpp"

#include "check.hpp"

#include <cstdint>

using gijk::Arena;

static bool aligned(const void* p, std::size_t to) { return reinterpret_cast<std::uintptr_t>(p) % to == 0; }

int main() {
    { // alignment, also right after an odd-sized piece
        Arena arena;
        for (std::size_t align = 1; align <= 256; align *= 2) {
            arena.allocate(1, 1);
            CHECK(aligned(arena.allocate(3, align), align));
        }
    }
    { // pieces do not overlap, across many small chunks
        Arena arena(64);
        std::uint32_t* items[1000];
        for (std::uint32_t i = 0; i < 1000; ++i) items[i] = arena.create<std::uint32_t>(i);
        bool intact = true;
        for (std::uint32_t i = 0; i < 1000; ++i) intact = intact && *items[i] == i;
        CHECK(intact);
        CHECK(arena.bytes_used() == 4000);
    }
    { // larger than a chunk, every byte can be written
        Arena arena(16);
        const auto big = arena.create_array<unsigned char>(100'000);
        CHECK(big.size() == 100'000 && big[0] == 0 && big[99'999] == 0);
        for (auto& b : big) b = 7;
        CHECK(arena.create_array<int>(0).empty());
        CHECK(arena.allocate(0, 8) != nullptr);
    }
    { // copies are independent of the original
        Arena arena;
        std::string text = "hello";
        const std::string_view copy = arena.copy(text);
        text = "xxxxx";
        CHECK(copy == "hello");
        CHECK(arena.copy("").empty());
    }
    { // reset and move
        Arena arena;
        arena.create<int>(1);
        arena.reset();
        CHECK(arena.bytes_used() == 0);
        const int* kept = arena.create<int>(5);
        const Arena other = std::move(arena);
        CHECK(*kept == 5 && other.bytes_used() == sizeof(int));
    }
    return check::result();
}
