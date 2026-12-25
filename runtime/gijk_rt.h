// The Gijk runtime: everything that compiled Gijk programs need, in one C23 header.
//
// It works with an operating system, and without one (-ffreestanding, wasm32). Without one, the host sets gijk_heap
// and gijk_write_hook, and provides memcpy, memmove, memset and memcmp as every freestanding C compiler asks.
//
// Every size is checked for overflow. A mistake ends in gijk_trap, never in undefined behaviour.
#ifndef GIJK_RT_H
#define GIJK_RT_H

#if defined(__linux__) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE // before the first header: -std=c23 hides sigaltstack otherwise
#endif
#include <float.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#if __STDC_HOSTED__
#ifdef _WIN32
#define _CRT_RAND_S
#endif
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__linux__) || defined(__APPLE__)
#include <signal.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <unwind.h>
#endif
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <malloc.h>
#include <sys/stat.h>
#endif
#endif

#define GIJK_FN [[maybe_unused]] static inline
#define GIJK_COLD [[maybe_unused, gnu::cold, gnu::noinline]] static
// One copy for the whole program, also when several C files include this header.
#ifdef _WIN32
#define GIJK_SHARED __declspec(selectany)
#else
#define GIJK_SHARED [[gnu::weak]]
#endif

// The Gijk file and line of the current statement: #line sets both.
#define GIJK_HERE __FILE__, __LINE__

#if defined(__SANITIZE_ADDRESS__)
#define GIJK_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define GIJK_ASAN 1
#endif
#endif
#ifndef GIJK_ASAN
#define GIJK_ASAN 0
#endif

static_assert(sizeof(size_t) == sizeof(ptrdiff_t) && sizeof(size_t) >= 4);

// ---- Texts ----

typedef struct GijkStr {
    const char *data;
    size_t len;
} GijkStr;

// A text literal. sizeof counts the zero byte at its end.
#define GIJK_STR(literal) ((GijkStr){(literal), sizeof(literal) - 1})

// ---- Stopping the program ----

// The header of every library that gijk makes has the same lines.
#ifndef GIJK_TRAP_HOOK
#define GIJK_TRAP_HOOK
typedef struct GijkTrap {
    const char *message;
    const char *file; // null when the place is not known
    uint32_t line;
} GijkTrap;
typedef void (*GijkTrapHook)(const GijkTrap *trap);
#endif

// A C host can set its own hook with gijk_set_trap_hook, for example to write a log. The program stops when the hook
// returns. Several libraries in one program share the hook, except as DLLs on Windows.
#ifdef _WIN32
GIJK_SHARED GijkTrapHook gijk_trap_hook = nullptr;
#else
[[gnu::weak, gnu::visibility("default")]] GijkTrapHook gijk_trap_hook = nullptr;
#endif

[[noreturn]] GIJK_COLD void gijk_trap(const char *message, const char *file, uint32_t line) {
    const GijkTrap trap = {message, file, line};
#if __STDC_HOSTED__
    fflush(stdout);
    if (gijk_trap_hook != nullptr) {
        gijk_trap_hook(&trap);
    } else {
        fprintf(stderr, "stopped: %s\n", trap.message);
        if (trap.file != nullptr) fprintf(stderr, "  --> %s:%lu\n", trap.file, (unsigned long)trap.line);
    }
    _Exit(101);
#else
    if (gijk_trap_hook != nullptr) gijk_trap_hook(&trap);
    __builtin_trap();
#endif
}

// Builds a message without printf.
typedef struct GijkMessage {
    char text[200];
    size_t len;
} GijkMessage;

GIJK_COLD void gijk_message_add(GijkMessage *m, const char *text) {
    while (*text != '\0' && m->len + 1 < sizeof m->text) m->text[m->len++] = *text++;
    m->text[m->len] = '\0';
}

// The digits of a number. `out` has room for 21 bytes; gives the number of bytes.
GIJK_FN size_t gijk_digits(char *out, uint64_t magnitude, bool negative) {
    char reversed[20];
    size_t n = 0, len = 0;
    do {
        reversed[n++] = (char)('0' + (int)(magnitude % 10));
        magnitude /= 10;
    } while (magnitude != 0);
    if (negative) out[len++] = '-';
    while (n > 0) out[len++] = reversed[--n];
    return len;
}

GIJK_COLD void gijk_message_number(GijkMessage *m, uint64_t magnitude, bool negative) {
    char digits[22];
    digits[gijk_digits(digits, magnitude, negative)] = '\0';
    gijk_message_add(m, digits);
}

GIJK_FN uint64_t gijk_magnitude(int64_t n) { return n < 0 ? 0 - (uint64_t)n : (uint64_t)n; }

[[noreturn]] GIJK_COLD void gijk_trap_index(size_t index, size_t len, const char *file, uint32_t line) {
    GijkMessage m = {0};
    gijk_message_add(&m, "the index is ");
    gijk_message_number(&m, index, false);
    gijk_message_add(&m, ", but there are only ");
    gijk_message_number(&m, len, false);
    gijk_message_add(&m, " items");
    gijk_trap(m.text, file, line);
}

[[noreturn]] GIJK_COLD void gijk_trap_memory(const char *file, uint32_t line) {
    gijk_trap("there is not enough memory", file, line);
}

[[noreturn]] GIJK_COLD void gijk_unreachable(const char *file, uint32_t line) {
    gijk_trap("this place should never be reached; please report it as a mistake in gijk", file, line);
}

// "200 + 100 does not fit in `u8`"
[[noreturn]] GIJK_COLD void gijk_trap_result(uint64_t a, bool a_negative, const char *op, uint64_t b, bool b_negative,
                                             const char *type, const char *file, uint32_t line) {
    GijkMessage m = {0};
    gijk_message_number(&m, a, a_negative);
    gijk_message_add(&m, op);
    gijk_message_number(&m, b, b_negative);
    gijk_message_add(&m, " does not fit in `");
    gijk_message_add(&m, type);
    gijk_message_add(&m, "`");
    gijk_trap(m.text, file, line);
}

[[noreturn]] GIJK_COLD void gijk_trap_convert(uint64_t a, bool negative, const char *type, const char *file, uint32_t line) {
    GijkMessage m = {0};
    gijk_message_number(&m, a, negative);
    gijk_message_add(&m, " does not fit in `");
    gijk_message_add(&m, type);
    gijk_message_add(&m, "`");
    gijk_trap(m.text, file, line);
}

[[noreturn]] GIJK_COLD void gijk_trap_float(const char *type, const char *file, uint32_t line) {
    GijkMessage m = {0};
    gijk_message_add(&m, "this number does not fit in `");
    gijk_message_add(&m, type);
    gijk_message_add(&m, "`");
    gijk_trap(m.text, file, line);
}

// ---- Whole numbers ----

// Functions for one type: gijk_i64_add and so on. LOW and HIGH bound the floats whose whole part fits.
#define GIJK_INTEGER(NAME, T, BITS, LOW, HIGH)                                                                         \
    GIJK_FN T gijk_##NAME##_add(T a, T b, const char *file, uint32_t line) {                                          \
        T r;                                                                                                           \
        if (__builtin_add_overflow(a, b, &r))                                                                          \
            gijk_trap_result(GIJK_ABS(T, a), a < 0, " + ", GIJK_ABS(T, b), b < 0, #NAME, file, line);                 \
        return r;                                                                                                      \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_sub(T a, T b, const char *file, uint32_t line) {                                          \
        T r;                                                                                                           \
        if (__builtin_sub_overflow(a, b, &r))                                                                          \
            gijk_trap_result(GIJK_ABS(T, a), a < 0, " - ", GIJK_ABS(T, b), b < 0, #NAME, file, line);                 \
        return r;                                                                                                      \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_mul(T a, T b, const char *file, uint32_t line) {                                          \
        T r;                                                                                                           \
        if (__builtin_mul_overflow(a, b, &r))                                                                          \
            gijk_trap_result(GIJK_ABS(T, a), a < 0, " * ", GIJK_ABS(T, b), b < 0, #NAME, file, line);                 \
        return r;                                                                                                      \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_div(T a, T b, const char *file, uint32_t line) {                                          \
        if (b == 0) gijk_trap("a number is divided by zero", file, line);                                              \
        T r;                                                                                                           \
        /* Only the lowest number divided by -1 is too large, and then so is 0 - a. */                                 \
        if ((T)-1 < 0 && b == (T)-1) {                                                                                 \
            if (__builtin_sub_overflow((T)0, a, &r))                                                                   \
                gijk_trap_result(GIJK_ABS(T, a), true, " / ", 1, true, #NAME, file, line);                             \
            return r;                                                                                                  \
        }                                                                                                              \
        return (T)(a / b);                                                                                             \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_rem(T a, T b, const char *file, uint32_t line) {                                          \
        if (b == 0) gijk_trap("a number is divided by zero", file, line);                                              \
        if ((T)-1 < 0 && b == (T)-1) return 0;                                                                         \
        return (T)(a % b);                                                                                             \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_neg(T a, const char *file, uint32_t line) {                                               \
        T r;                                                                                                           \
        if (__builtin_sub_overflow((T)0, a, &r)) gijk_trap_convert(GIJK_ABS(T, a), false, #NAME, file, line);          \
        return r;                                                                                                      \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_wrap_add(T a, T b) { T r; (void)__builtin_add_overflow(a, b, &r); return r; }              \
    GIJK_FN T gijk_##NAME##_wrap_sub(T a, T b) { T r; (void)__builtin_sub_overflow(a, b, &r); return r; }              \
    GIJK_FN T gijk_##NAME##_wrap_mul(T a, T b) { T r; (void)__builtin_mul_overflow(a, b, &r); return r; }              \
    /* Bits that leave the number are lost. */                                                                         \
    GIJK_FN T gijk_##NAME##_shl(T a, T b, const char *file, uint32_t line) {                                          \
        if (b < 0 || (uint64_t)b >= (BITS)) gijk_trap("a shift is larger than the number of bits", file, line);        \
        return (T)((uint64_t)a << (unsigned)b);                                                                        \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_shr(T a, T b, const char *file, uint32_t line) {                                          \
        if (b < 0 || (uint64_t)b >= (BITS)) gijk_trap("a shift is larger than the number of bits", file, line);        \
        return (T)(a >> (unsigned)b);                                                                                  \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_from_i64(int64_t a, const char *file, uint32_t line) {                                    \
        T r;                                                                                                           \
        if (__builtin_add_overflow(a, 0, &r)) gijk_trap_convert(gijk_magnitude(a), a < 0, #NAME, file, line);          \
        return r;                                                                                                      \
    }                                                                                                                  \
    GIJK_FN T gijk_##NAME##_from_u64(uint64_t a, const char *file, uint32_t line) {                                   \
        T r;                                                                                                           \
        if (__builtin_add_overflow(a, 0u, &r)) gijk_trap_convert(a, false, #NAME, file, line);                         \
        return r;                                                                                                      \
    }                                                                                                                  \
    /* Drops the part after the point. NaN fails both tests. */                                                        \
    GIJK_FN T gijk_##NAME##_from_f64(double a, const char *file, uint32_t line) {                                     \
        if (!(a LOW && a < HIGH)) gijk_trap_float(#NAME, file, line);                                                  \
        return (T)a;                                                                                                   \
    }

// The size of a number, without its sign.
#define GIJK_ABS(T, n) ((T)-1 < 0 ? gijk_magnitude((int64_t)(n)) : (uint64_t)(n))

#if SIZE_MAX == UINT64_MAX
#define GIJK_ISIZE_LOW >= -0x1p63
#define GIJK_ISIZE_HIGH 0x1p63
#define GIJK_USIZE_HIGH 0x1p64
#else
#define GIJK_ISIZE_LOW > -0x1p31 - 1
#define GIJK_ISIZE_HIGH 0x1p31
#define GIJK_USIZE_HIGH 0x1p32
#endif

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtype-limits" // "a < 0" for a type without negative numbers
#endif
GIJK_INTEGER(i8, int8_t, 8, > -129.0, 128.0)
GIJK_INTEGER(i16, int16_t, 16, > -32769.0, 32768.0)
GIJK_INTEGER(i32, int32_t, 32, > -2147483649.0, 2147483648.0)
GIJK_INTEGER(i64, int64_t, 64, >= -0x1p63, 0x1p63)
GIJK_INTEGER(isize, ptrdiff_t, sizeof(ptrdiff_t) * 8, GIJK_ISIZE_LOW, GIJK_ISIZE_HIGH)
GIJK_INTEGER(u8, uint8_t, 8, > -1.0, 256.0)
GIJK_INTEGER(u16, uint16_t, 16, > -1.0, 65536.0)
GIJK_INTEGER(u32, uint32_t, 32, > -1.0, 4294967296.0)
GIJK_INTEGER(u64, uint64_t, 64, > -1.0, 0x1p64)
GIJK_INTEGER(usize, size_t, sizeof(size_t) * 8, > -1.0, GIJK_USIZE_HIGH)
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

// ---- Memory ----

// Where new memory comes from. A host without an operating system sets both functions. `allocate` gives null when
// there is no memory left. `align` is a power of two. Sizes are never 0.
typedef struct GijkHeap {
    void *(*allocate)(size_t size, size_t align);
    void (*release)(void *memory, size_t size, size_t align);
} GijkHeap;

#if __STDC_HOSTED__
GIJK_FN void *gijk_system_allocate(size_t size, size_t align) {
#ifdef _WIN32
    return align <= 16 ? malloc(size) : _aligned_malloc(size, align);
#else
    if (align <= alignof(max_align_t)) return malloc(size);
    if (size > SIZE_MAX - align) return nullptr;
    return aligned_alloc(align, (size + align - 1) & ~(align - 1));
#endif
}
GIJK_FN void gijk_system_release(void *memory, size_t size, size_t align) {
    (void)size;
    (void)align;
#ifdef _WIN32
    if (align > 16) {
        _aligned_free(memory);
        return;
    }
#endif
    free(memory);
}
GIJK_SHARED GijkHeap gijk_heap = {gijk_system_allocate, gijk_system_release};
#else
GIJK_SHARED GijkHeap gijk_heap = {nullptr, nullptr};
#endif

GIJK_FN void *gijk_heap_allocate(size_t size, size_t align) {
    if (size > PTRDIFF_MAX || gijk_heap.allocate == nullptr) return nullptr;
    return gijk_heap.allocate(size, align);
}

// A piece of memory that a region got from the heap. Its items come right after it.
typedef struct GijkChunk {
    struct GijkChunk *next;
    size_t size; // with this header
} GijkChunk;

// Hands out memory by moving a cursor, and frees everything at once. All zero is an empty region.
typedef struct GijkRegion {
    unsigned char *cursor;
    size_t left;
    GijkChunk *chunks;    // the newest first
    unsigned char *fixed; // the memory of a stack region, which never grows
    size_t fixed_size;
} GijkRegion;

// A region with N bytes inside itself. Open it with gijk_stack_region_open(&r.region, r.bytes, sizeof r.bytes).
#define GIJK_STACK_REGION_TYPE(NAME, N)                                                                                \
    typedef struct NAME {                                                                                              \
        GijkRegion region;                                                                                             \
        alignas(64) unsigned char bytes[N];                                                                            \
    } NAME;
typedef GijkRegion GijkStackRegion;

GIJK_FN void gijk_stack_region_open(GijkStackRegion *r, void *bytes, size_t size) {
    *r = (GijkRegion){.cursor = bytes, .left = size, .chunks = nullptr, .fixed = bytes, .fixed_size = size};
}

// Null when there is no memory left. `size` may be 0; the result is then only good for 0 bytes.
GIJK_FN void *gijk_region_allocate(GijkRegion *r, size_t size, size_t align) {
    size_t skip = (size_t)(0 - (uintptr_t)r->cursor) & (align - 1);
    if (r->cursor == nullptr || skip > r->left || size > r->left - skip) {
        if (r->fixed != nullptr) return nullptr;
        size_t wanted = r->chunks == nullptr ? 4096 : r->chunks->size < 1048576 ? r->chunks->size * 2 : r->chunks->size;
        size_t needed;
        if (__builtin_add_overflow(size, sizeof(GijkChunk) + align, &needed)) return nullptr;
        if (wanted < needed) wanted = needed;
        GijkChunk *chunk = gijk_heap_allocate(wanted, alignof(max_align_t));
        if (chunk == nullptr) return nullptr;
        *chunk = (GijkChunk){r->chunks, wanted};
        r->chunks = chunk;
        r->cursor = (unsigned char *)(chunk + 1);
        r->left = wanted - sizeof(GijkChunk);
        skip = (size_t)(0 - (uintptr_t)r->cursor) & (align - 1);
    }
    unsigned char *result = r->cursor + skip;
    r->cursor = result + size;
    r->left -= skip + size;
    return result;
}

GIJK_FN void gijk_region_release(GijkRegion *r, GijkChunk *first) {
    while (first != nullptr) {
        GijkChunk *next = first->next;
        gijk_heap.release(first, first->size, alignof(max_align_t));
        first = next;
    }
    (void)r;
}

// Ends every value in the region. The largest piece of memory is kept for the next values, except under the address
// sanitizer, which can then notice every use of an old value.
GIJK_FN void gijk_region_reset(GijkRegion *r) {
    if (r->fixed != nullptr) {
        r->cursor = r->fixed;
        r->left = r->fixed_size;
        return;
    }
    GijkChunk *keep = GIJK_ASAN ? nullptr : r->chunks;
    gijk_region_release(r, keep == nullptr ? r->chunks : keep->next);
    r->chunks = keep;
    r->cursor = keep == nullptr ? nullptr : (unsigned char *)(keep + 1);
    r->left = keep == nullptr ? 0 : keep->size - sizeof(GijkChunk);
    if (keep != nullptr) keep->next = nullptr;
}

GIJK_FN void gijk_region_close(GijkRegion *r) {
    gijk_region_release(r, r->chunks);
    *r = (GijkRegion){0};
}

// From a region, or from the heap when `region` is null.
GIJK_FN void *gijk_allocate(GijkRegion *region, size_t size, size_t align) {
    if (size == 0) return (void *)(uintptr_t)align; // never null, never used
    return region == nullptr ? gijk_heap_allocate(size, align) : gijk_region_allocate(region, size, align);
}
GIJK_FN void gijk_release(GijkRegion *region, void *memory, size_t size, size_t align) {
    if (region == nullptr && size != 0) gijk_heap.release(memory, size, align);
}
GIJK_FN void gijk_copy_bytes(void *to, const void *from, size_t size) {
    if (size != 0) __builtin_memcpy(to, from, size);
}

// Makes room for at least `needed` items of `size` bytes. Gives the new place of the items and changes `capacity`, or
// gives null and changes nothing. A capacity of 0 means that `items` belongs to somebody else, such as a literal.
GIJK_FN void *gijk_grow(void *items, size_t len, size_t *capacity, size_t needed, size_t size, size_t align, GijkRegion *region) {
    if (size == 0) {
        *capacity = SIZE_MAX;
        return gijk_allocate(region, 0, align);
    }
    size_t wanted = *capacity > SIZE_MAX / 2 ? needed : *capacity * 2;
    if (wanted < needed) wanted = needed;
    if (wanted < 4) wanted = 4;
    size_t bytes;
    if (__builtin_mul_overflow(wanted, size, &bytes)) return nullptr;
    void *fresh = gijk_allocate(region, bytes, align);
    if (fresh == nullptr) return nullptr;
    gijk_copy_bytes(fresh, items, len * size);
    if (*capacity != 0) gijk_release(region, items, *capacity * size, align);
    *capacity = wanted;
    return fresh;
}

GIJK_FN size_t gijk_index(size_t index, size_t len, const char *file, uint32_t line) {
    if (index >= len) gijk_trap_index(index, len, file, line);
    return index;
}

// Checks a range such as xs[from..to].
GIJK_FN void gijk_range(size_t from, size_t to, size_t len, const char *file, uint32_t line) {
    if (from <= to && to <= len) return;
    GijkMessage m = {0};
    gijk_message_add(&m, "the range is ");
    gijk_message_number(&m, from, false);
    gijk_message_add(&m, "..");
    gijk_message_number(&m, to, false);
    gijk_message_add(&m, from > to ? ", but it cannot go backwards" : ", but there are only ");
    if (from <= to) {
        gijk_message_number(&m, len, false);
        gijk_message_add(&m, " items");
    }
    gijk_trap(m.text, file, line);
}

// ---- Slices and lists ----

#define GIJK_SLICE_TYPE(NAME, T)                                                                                       \
    struct NAME {                                                                                                      \
        T *items;                                                                                                      \
        size_t len;                                                                                                    \
    };
#define GIJK_SLICE_FUNCTIONS(NAME, T)                                                                                  \
    GIJK_FN T *NAME##_at(NAME s, size_t i, const char *file, uint32_t line) {                                          \
        return &s.items[gijk_index(i, s.len, file, line)];                                                             \
    }                                                                                                                  \
    GIJK_FN NAME NAME##_cut(NAME s, size_t from, size_t to, const char *file, uint32_t line) {                         \
        gijk_range(from, to, s.len, file, line);                                                                       \
        return (NAME){from == 0 ? s.items : s.items + from, to - from};                                                \
    }                                                                                                                  \
    GIJK_FN NAME NAME##_cut_rest(NAME s, size_t from, const char *file, uint32_t line) {                               \
        return NAME##_cut(s, from, s.len, file, line);                                                                 \
    }                                                                                                                  \
    GIJK_FN void NAME##_swap(NAME s, size_t i, size_t j, const char *file, uint32_t line) {                            \
        gijk_index(i, s.len, file, line);                                                                              \
        gijk_index(j, s.len, file, line);                                                                              \
        T item = s.items[i];                                                                                           \
        s.items[i] = s.items[j];                                                                                       \
        s.items[j] = item;                                                                                             \
    }

#define GIJK_LIST_TYPE(NAME, T)                                                                                        \
    struct NAME {                                                                                                      \
        T *items;                                                                                                      \
        size_t len;                                                                                                    \
        size_t capacity;                                                                                               \
        GijkRegion *region; /* null: the heap */                                                                       \
    };
#define GIJK_LIST_FUNCTIONS(NAME, T)                                                                                   \
    GIJK_FN NAME NAME##_new(GijkRegion *region) { return (NAME){nullptr, 0, 0, region}; }                              \
    GIJK_FN bool NAME##_try_reserve(NAME *l, size_t needed) {                                                          \
        if (needed <= l->capacity) return true;                                                                        \
        T *items = gijk_grow(l->items, l->len, &l->capacity, needed, sizeof(T), alignof(T), l->region);                \
        if (items == nullptr) return false;                                                                            \
        l->items = items;                                                                                              \
        return true;                                                                                                   \
    }                                                                                                                  \
    GIJK_FN NAME NAME##_with_capacity(size_t n, GijkRegion *region, const char *file, uint32_t line) {                 \
        NAME l = NAME##_new(region);                                                                                   \
        if (!NAME##_try_reserve(&l, n)) gijk_trap_memory(file, line);                                                  \
        return l;                                                                                                      \
    }                                                                                                                  \
    GIJK_FN bool NAME##_try_append(NAME *l, T item) {                                                                  \
        if (l->len == l->capacity && (l->len == SIZE_MAX || !NAME##_try_reserve(l, l->len + 1))) return false;         \
        l->items[l->len++] = item;                                                                                     \
        return true;                                                                                                   \
    }                                                                                                                  \
    GIJK_FN void NAME##_append(NAME *l, T item, const char *file, uint32_t line) {                                     \
        if (!NAME##_try_append(l, item)) gijk_trap_memory(file, line);                                    \
    }                                                                                                                  \
    GIJK_FN T *NAME##_at(const NAME *l, size_t i, const char *file, uint32_t line) {                                   \
        return &l->items[gijk_index(i, l->len, file, line)];                                                           \
    }                                                                                                                  \
    GIJK_FN NAME NAME##_of(T *items, size_t n, GijkRegion *region, const char *file, uint32_t line) {                  \
        NAME l = NAME##_with_capacity(n, region, file, line);                                                          \
        gijk_copy_bytes(l.items, items, n * sizeof(T));                                                                \
        l.len = n;                                                                                                     \
        return l;                                                                                                      \
    }                                                                                                                  \
    /* Gives the memory back. The items must have ended before. */                                                     \
    GIJK_FN void NAME##_release(NAME *l) {                                                                             \
        if (l->capacity != 0) gijk_release(l->region, l->items, sizeof(T) == 0 ? 0 : l->capacity * sizeof(T), alignof(T)); \
        *l = NAME##_new(l->region);                                                                                    \
    }

// ---- Text that grows ----

// Always valid UTF-8. A literal has capacity 0: its bytes are never changed, only copied when the text grows.
typedef struct GijkString {
    char *data;
    size_t len;
    size_t capacity;
    GijkRegion *region;
} GijkString;

#define GIJK_STRING(literal) ((GijkString){(char *)(literal), sizeof(literal) - 1, 0, nullptr})

GIJK_FN bool gijk_is_null(const void *p) { return p == nullptr; }
GIJK_FN GijkStr gijk_as_str(const GijkString *s) { return (GijkStr){s->data, s->len}; }
GIJK_FN GijkString gijk_string_new(GijkRegion *region) { return (GijkString){nullptr, 0, 0, region}; }
GIJK_FN bool gijk_string_try_reserve(GijkString *s, size_t needed) {
    if (needed <= s->capacity) return true;
    char *data = gijk_grow(s->data, s->len, &s->capacity, needed < 16 ? 16 : needed, 1, 1, s->region);
    if (data == nullptr) return false;
    s->data = data;
    return true;
}
GIJK_FN GijkString gijk_string_with_capacity(size_t n, GijkRegion *region, const char *file, uint32_t line) {
    GijkString s = gijk_string_new(region);
    if (!gijk_string_try_reserve(&s, n)) gijk_trap_memory(file, line);
    return s;
}
// `text` may be a part of `s`.
GIJK_FN bool gijk_string_try_push(GijkString *s, GijkStr text) {
    if (text.len == 0) return true;
    size_t needed;
    if (__builtin_add_overflow(s->len, text.len, &needed)) return false;
    if (needed > s->capacity) {
        // The old bytes stay until the new ones are complete.
        GijkString fresh = gijk_string_new(s->region);
        size_t wanted = s->capacity > SIZE_MAX / 2 ? needed : s->capacity * 2;
        if (!gijk_string_try_reserve(&fresh, wanted < needed ? needed : wanted)) return false;
        gijk_copy_bytes(fresh.data, s->data, s->len);
        gijk_copy_bytes(fresh.data + s->len, text.data, text.len);
        if (s->capacity != 0) gijk_release(s->region, s->data, s->capacity, 1);
        fresh.len = needed;
        *s = fresh;
        return true;
    }
    __builtin_memmove(s->data + s->len, text.data, text.len);
    s->len = needed;
    return true;
}
GIJK_FN void gijk_string_push(GijkString *s, GijkStr text, const char *file, uint32_t line) {
    if (!gijk_string_try_push(s, text)) gijk_trap_memory(file, line);
}
GIJK_FN GijkString gijk_str_copy(GijkStr text, GijkRegion *region, const char *file, uint32_t line) {
    GijkString s = gijk_string_new(region);
    if (text.len == 0) return s;
    s.data = gijk_allocate(region, text.len, 1); // exactly as much as needed
    if (s.data == nullptr) gijk_trap_memory(file, line);
    gijk_copy_bytes(s.data, text.data, text.len);
    s.len = s.capacity = text.len;
    return s;
}
GIJK_FN void gijk_string_clear(GijkString *s) {
    s->len = 0;
    if (s->capacity == 0) s->data = nullptr;
}
GIJK_FN void gijk_string_drop(GijkString *s) {
    if (s->capacity != 0) gijk_release(s->region, s->data, s->capacity, 1);
    *s = gijk_string_new(s->region);
}

// ---- Looking at texts ----

GIJK_FN bool gijk_str_equal(GijkStr a, GijkStr b) {
    return a.len == b.len && (a.len == 0 || __builtin_memcmp(a.data, b.data, a.len) == 0);
}
// Below 0, 0 or above 0, by the values of the bytes. For UTF-8 this is the order of the characters.
GIJK_FN int gijk_str_compare(GijkStr a, GijkStr b) {
    const size_t shared = a.len < b.len ? a.len : b.len;
    const int c = shared == 0 ? 0 : __builtin_memcmp(a.data, b.data, shared);
    return c != 0 ? c : (a.len > b.len) - (a.len < b.len);
}
GIJK_FN bool gijk_is_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
GIJK_FN GijkStr gijk_str_from(GijkStr s, size_t start) {
    return (GijkStr){start == 0 ? s.data : s.data + start, s.len - start};
}
GIJK_FN GijkStr gijk_str_trim(GijkStr s) {
    while (s.len > 0 && gijk_is_space(s.data[s.len - 1])) --s.len;
    size_t start = 0;
    while (start < s.len && gijk_is_space(s.data[start])) ++start;
    return gijk_str_from(s, start);
}
// Where `part` begins, or SIZE_MAX.
GIJK_FN size_t gijk_str_find(GijkStr s, GijkStr part) {
    if (part.len == 0) return 0;
    if (part.len > s.len) return SIZE_MAX;
    for (size_t i = 0; i <= s.len - part.len; ++i)
        if (s.data[i] == part.data[0] && __builtin_memcmp(s.data + i, part.data, part.len) == 0) return i;
    return SIZE_MAX;
}
GIJK_FN bool gijk_str_contains(GijkStr s, GijkStr part) { return gijk_str_find(s, part) != SIZE_MAX; }

GIJK_FN bool gijk_starts_character(GijkStr s, size_t at) {
    return at == s.len || ((unsigned char)s.data[at] & 0xC0) != 0x80;
}
GIJK_FN GijkStr gijk_str_cut(GijkStr s, size_t from, size_t to, const char *file, uint32_t line) {
    gijk_range(from, to, s.len, file, line);
    if (!gijk_starts_character(s, from) || !gijk_starts_character(s, to))
        gijk_trap("this range would cut a character into pieces", file, line);
    return (GijkStr){from == 0 ? s.data : s.data + from, to - from};
}

GIJK_FN GijkStr gijk_str_cut_rest(GijkStr s, size_t from, const char *file, uint32_t line) {
    return gijk_str_cut(s, from, s.len, file, line);
}

GIJK_FN bool gijk_is_utf8(GijkStr s) {
    for (size_t i = 0; i < s.len;) {
        const unsigned char c = (unsigned char)s.data[i];
        if (c < 0x80) {
            ++i;
            continue;
        }
        const size_t length = c >= 0xC2 && c <= 0xDF ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        if (length == 0 || length > s.len - i) return false;
        for (size_t k = 1; k < length; ++k)
            if (((unsigned char)s.data[i + k] & 0xC0) != 0x80) return false;
        const unsigned char d = (unsigned char)s.data[i + 1];
        // Longer than needed, half of a pair, or past the last character.
        if ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) || (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F)) return false;
        i += length;
    }
    return true;
}

// The parts of a text, one after the other.
typedef struct GijkPieces {
    GijkStr rest;
    GijkStr separator;
    enum { GIJK_LINES, GIJK_WORDS, GIJK_SEPARATED } kind;
    bool done;
} GijkPieces;

GIJK_FN GijkPieces gijk_str_lines(GijkStr s) { return (GijkPieces){s, {nullptr, 0}, GIJK_LINES, false}; }
GIJK_FN GijkPieces gijk_str_words(GijkStr s) { return (GijkPieces){s, {nullptr, 0}, GIJK_WORDS, false}; }
GIJK_FN GijkPieces gijk_str_split(GijkStr s, GijkStr separator, const char *file, uint32_t line) {
    if (separator.len == 0) gijk_trap("a text cannot be split at an empty text", file, line);
    return (GijkPieces){s, separator, GIJK_SEPARATED, false};
}
GIJK_FN bool gijk_next_piece(GijkPieces *p, GijkStr *piece) {
    if (p->done) return false;
    GijkStr s = p->rest;
    size_t end = 0;
    switch (p->kind) {
    case GIJK_WORDS: {
        size_t start = 0;
        while (start < s.len && gijk_is_space(s.data[start])) ++start;
        s = gijk_str_from(s, start);
        if (s.len == 0) return false;
        while (end < s.len && !gijk_is_space(s.data[end])) ++end;
        *piece = (GijkStr){s.data, end};
        p->rest = gijk_str_from(s, end);
        return true;
    }
    case GIJK_LINES:
        if (s.len == 0) return false;
        while (end < s.len && s.data[end] != '\n') ++end;
        p->rest = gijk_str_from(s, end < s.len ? end + 1 : end);
        if (end < s.len && end > 0 && s.data[end - 1] == '\r') --end;
        *piece = (GijkStr){s.data, end};
        return true;
    case GIJK_SEPARATED:
        end = gijk_str_find(s, p->separator);
        if (end == SIZE_MAX) {
            *piece = s;
            p->done = true;
        } else {
            *piece = (GijkStr){s.data, end};
            p->rest = gijk_str_from(s, end + p->separator.len);
        }
        return true;
    }
    return false;
}

// ---- Hashing ----

// SipHash-1-3 with a secret key, so that nobody can choose keys that all land in the same place.
GIJK_SHARED uint64_t gijk_hash_key[2] = {0, 0};
GIJK_SHARED uint32_t gijk_hash_state = 0; // 1: one thread is choosing the key, 2: it is ready

#if __STDC_HOSTED__
// Random bytes of the system. False when it has none.
GIJK_FN bool gijk_system_random(uint64_t out[2]) {
#if defined(__linux__) || defined(__APPLE__)
    return getentropy(out, 2 * sizeof *out) == 0;
#elif defined(_WIN32)
    unsigned int parts[4];
    for (int i = 0; i < 4; ++i)
        if (rand_s(&parts[i]) != 0) return false;
    __builtin_memcpy(out, parts, sizeof parts);
    return true;
#else
    (void)out;
    return false;
#endif
}
#endif

// Runs before the first map gets an item. A host without an operating system sets the key itself. The threads of a
// C program may use a library at the same time, so only one of them chooses the key and the others wait for it.
GIJK_FN void gijk_hash_prepare(void) {
#if __STDC_HOSTED__
    if (__atomic_load_n(&gijk_hash_state, __ATOMIC_ACQUIRE) == 2) return;
    uint32_t expected = 0;
    if (__atomic_compare_exchange_n(&gijk_hash_state, &expected, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE)) {
        if (!gijk_system_random(gijk_hash_key)) gijk_hash_key[0] ^= (uint64_t)(uintptr_t)&gijk_hash_state; // the best that is left
        __atomic_store_n(&gijk_hash_state, 2, __ATOMIC_RELEASE);
        return;
    }
    while (__atomic_load_n(&gijk_hash_state, __ATOMIC_ACQUIRE) != 2) {}
#endif
}

GIJK_FN uint64_t gijk_rotate(uint64_t x, unsigned by) { return (x << by) | (x >> (64 - by)); }
GIJK_FN void gijk_sip_round(uint64_t v[4]) {
    v[0] += v[1]; v[1] = gijk_rotate(v[1], 13); v[1] ^= v[0]; v[0] = gijk_rotate(v[0], 32);
    v[2] += v[3]; v[3] = gijk_rotate(v[3], 16); v[3] ^= v[2];
    v[0] += v[3]; v[3] = gijk_rotate(v[3], 21); v[3] ^= v[0];
    v[2] += v[1]; v[1] = gijk_rotate(v[1], 17); v[1] ^= v[2]; v[2] = gijk_rotate(v[2], 32);
}
GIJK_FN uint64_t gijk_sip_word(const unsigned char *bytes, size_t count) { // little endian
    uint64_t word = 0;
    for (size_t i = 0; i < count; ++i) word |= (uint64_t)bytes[i] << (8 * i);
    return word;
}
GIJK_FN uint64_t gijk_siphash13(const uint64_t key[2], const void *data, size_t len) {
    const unsigned char *bytes = data;
    uint64_t v[4] = {key[0] ^ 0x736f6d6570736575, key[1] ^ 0x646f72616e646f6d, key[0] ^ 0x6c7967656e657261, key[1] ^ 0x7465646279746573};
    size_t at = 0;
    for (; len - at >= 8; at += 8) {
        const uint64_t word = gijk_sip_word(bytes + at, 8);
        v[3] ^= word;
        gijk_sip_round(v);
        v[0] ^= word;
    }
    const uint64_t last = (uint64_t)len << 56 | (len == at ? 0 : gijk_sip_word(bytes + at, len - at));
    v[3] ^= last;
    gijk_sip_round(v);
    v[0] ^= last;
    v[2] ^= 0xFF;
    for (int i = 0; i < 3; ++i) gijk_sip_round(v);
    return v[0] ^ v[1] ^ v[2] ^ v[3];
}
GIJK_FN uint64_t gijk_hash_str(GijkStr s) { return s.len == 0 ? gijk_siphash13(gijk_hash_key, "", 0) : gijk_siphash13(gijk_hash_key, s.data, s.len); }
GIJK_FN uint64_t gijk_hash_number(uint64_t n) { return gijk_siphash13(gijk_hash_key, &n, sizeof n); }

// How map keys are hashed and compared.
#define GIJK_HASH_NUMBER(key) gijk_hash_number((uint64_t)(key))
#define GIJK_SAME_NUMBER(key, look) (*(key) == (look))
#define GIJK_SAME_STR(key, look) gijk_str_equal(*(key), look)
#define GIJK_SAME_STRING(key, look) gijk_str_equal(gijk_as_str(key), look)

// ---- Maps ----

// Open addressing. `slots` holds the place of an entry plus 1, or 0 for free. The entries stand together, so going
// through a map is as fast as going through a list.
#define GIJK_MAP_TYPE(NAME, K, V)                                                                                      \
    typedef struct NAME##_Entry NAME##_Entry;                                                                          \
    struct NAME {                                                                                                      \
        NAME##_Entry *entries;                                                                                         \
        size_t len;                                                                                                    \
        size_t capacity;                                                                                               \
        uint32_t *slots;                                                                                               \
        size_t slot_count; /* 0 or a power of two */                                                                   \
        GijkRegion *region;                                                                                            \
    };
// Apart from the map itself, because V may be a struct that has such a map.
#define GIJK_MAP_ENTRY(NAME, K, V)                                                                                     \
    struct NAME##_Entry {                                                                                              \
        uint64_t hash;                                                                                                 \
        K key;                                                                                                         \
        V value;                                                                                                       \
    };

GIJK_FN void gijk_slot_put(uint32_t *slots, size_t slot_count, uint64_t hash, size_t entry) {
    size_t at = (size_t)hash & (slot_count - 1);
    while (slots[at] != 0) at = (at + 1) & (slot_count - 1);
    slots[at] = (uint32_t)(entry + 1);
}
GIJK_FN size_t gijk_slot_of(const uint32_t *slots, size_t slot_count, uint64_t hash, size_t entry) {
    size_t at = (size_t)hash & (slot_count - 1);
    while (slots[at] != entry + 1) at = (at + 1) & (slot_count - 1);
    return at;
}

// Q is the type of a key that is only looked up. HASH(q) gives a uint64_t, and SAME(&key, q) compares.
#define GIJK_MAP_FUNCTIONS(NAME, K, V, Q, HASH, SAME)                                                                  \
    GIJK_FN NAME NAME##_new(GijkRegion *region) { return (NAME){.region = region}; }                                   \
    /* The place of the entry, or SIZE_MAX. */                                                                         \
    GIJK_FN size_t NAME##_find(const NAME *m, Q key) {                                                                 \
        if (m->len == 0) return SIZE_MAX;                                                                              \
        const uint64_t hash = HASH(key);                                                                               \
        size_t at = (size_t)hash & (m->slot_count - 1);                                                                \
        for (; m->slots[at] != 0; at = (at + 1) & (m->slot_count - 1)) {                                               \
            const NAME##_Entry *e = &m->entries[m->slots[at] - 1];                                                     \
            if (e->hash == hash && SAME(&e->key, key)) return m->slots[at] - 1;                                        \
        }                                                                                                              \
        return SIZE_MAX;                                                                                               \
    }                                                                                                                  \
    /* Room for `needed` entries. At most three of four slots are used. */                                             \
    GIJK_FN bool NAME##_try_reserve(NAME *m, size_t needed) {                                                          \
        gijk_hash_prepare();                                                                                           \
        if (needed > UINT32_MAX / 2) return false;                                                                     \
        if (needed > m->capacity) {                                                                                    \
            NAME##_Entry *entries = gijk_grow(m->entries, m->len, &m->capacity, needed, sizeof(NAME##_Entry),          \
                                              alignof(NAME##_Entry), m->region);                                       \
            if (entries == nullptr) return false;                                                                      \
            m->entries = entries;                                                                                      \
        }                                                                                                              \
        size_t count = m->slot_count == 0 ? 8 : m->slot_count;                                                         \
        while (count - count / 4 < needed) count *= 2;                                                                 \
        if (count == m->slot_count) return true;                                                                       \
        size_t bytes;                                                                                                  \
        if (__builtin_mul_overflow(count, sizeof(uint32_t), &bytes)) return false;                                     \
        uint32_t *slots = gijk_allocate(m->region, bytes, alignof(uint32_t));                                          \
        if (slots == nullptr) return false;                                                                            \
        __builtin_memset(slots, 0, bytes);                                                                             \
        for (size_t i = 0; i < m->len; ++i) gijk_slot_put(slots, count, m->entries[i].hash, i);                        \
        gijk_release(m->region, m->slots, m->slot_count * sizeof(uint32_t), alignof(uint32_t));                        \
        m->slots = slots;                                                                                              \
        m->slot_count = count;                                                                                         \
        return true;                                                                                                   \
    }                                                                                                                  \
    GIJK_FN NAME NAME##_with_capacity(size_t n, GijkRegion *region, const char *file, uint32_t line) {                 \
        NAME m = NAME##_new(region);                                                                                   \
        if (!NAME##_try_reserve(&m, n)) gijk_trap_memory(file, line);                                                  \
        return m;                                                                                                      \
    }                                                                                                                  \
    /* Adds a key that is not there yet. `look` is the same key. */                                                    \
    GIJK_FN bool NAME##_try_put(NAME *m, K key, Q look, V value) {                                                     \
        if (!NAME##_try_reserve(m, m->len + 1)) return false;                                                          \
        const uint64_t hash = HASH(look);                                                                              \
        gijk_slot_put(m->slots, m->slot_count, hash, m->len);                                                          \
        m->entries[m->len++] = (NAME##_Entry){hash, key, value};                                                       \
        return true;                                                                                                   \
    }                                                                                                                  \
    /* Takes entry `i` out. The last entry moves to its place. */                                                      \
    GIJK_FN NAME##_Entry NAME##_take(NAME *m, size_t i) {                                                              \
        const size_t mask = m->slot_count - 1, last = m->len - 1;                                                      \
        const NAME##_Entry taken = m->entries[i];                                                                      \
        size_t hole = gijk_slot_of(m->slots, m->slot_count, taken.hash, i);                                            \
        /* Later entries move up, unless that would put them before their first choice. */                             \
        for (size_t at = (hole + 1) & mask; m->slots[at] != 0; at = (at + 1) & mask) {                                 \
            const size_t first = (size_t)m->entries[m->slots[at] - 1].hash & mask;                                     \
            if (((at - first) & mask) < ((at - hole) & mask)) continue;                                                \
            m->slots[hole] = m->slots[at];                                                                             \
            hole = at;                                                                                                 \
        }                                                                                                              \
        m->slots[hole] = 0;                                                                                            \
        if (i != last) {                                                                                               \
            m->slots[gijk_slot_of(m->slots, m->slot_count, m->entries[last].hash, last)] = (uint32_t)(i + 1);          \
            m->entries[i] = m->entries[last];                                                                          \
        }                                                                                                              \
        m->len = last;                                                                                                 \
        return taken;                                                                                                  \
    }                                                                                                                  \
    /* Forgets all entries, which must have ended before, and keeps the memory. */                                     \
    GIJK_FN void NAME##_forget(NAME *m) {                                                                              \
        if (m->slot_count != 0) __builtin_memset(m->slots, 0, m->slot_count * sizeof(uint32_t));                       \
        m->len = 0;                                                                                                    \
    }                                                                                                                  \
    GIJK_FN void NAME##_release(NAME *m) {                                                                             \
        if (m->capacity != 0) gijk_release(m->region, m->entries, m->capacity * sizeof(NAME##_Entry), alignof(NAME##_Entry)); \
        gijk_release(m->region, m->slots, m->slot_count * sizeof(uint32_t), alignof(uint32_t));                        \
        *m = NAME##_new(m->region);                                                                                    \
    }

// ---- Pools ----

// Generation 0 belongs to no item, so an all-zero handle finds nothing.
typedef struct GijkHandle {
    uint32_t index;
    uint32_t generation;
} GijkHandle;

GIJK_FN bool gijk_handle_equal(GijkHandle a, GijkHandle b) { return a.index == b.index && a.generation == b.generation; }

#define GIJK_POOL_TYPE(NAME, T)                                                                                        \
    typedef struct NAME##_Slot NAME##_Slot;                                                                            \
    struct NAME {                                                                                                      \
        NAME##_Slot *slots;                                                                                            \
        size_t slot_count;                                                                                             \
        size_t capacity;                                                                                               \
        size_t len;    /* items */                                                                                     \
        uint32_t free; /* the first free slot plus 1 */                                                                \
        GijkRegion *region;                                                                                            \
    };
#define GIJK_POOL_SLOT(NAME, T)                                                                                        \
    struct NAME##_Slot {                                                                                               \
        uint32_t generation; /* of the item inside, or of the next one */                                              \
        uint32_t next;       /* the next free slot plus 1 */                                                           \
        bool used;                                                                                                     \
        T item;                                                                                                        \
    };
#define GIJK_POOL_FUNCTIONS(NAME, T)                                                                                   \
    GIJK_FN NAME NAME##_new(GijkRegion *region) { return (NAME){.region = region}; }                                   \
    GIJK_FN bool NAME##_try_reserve(NAME *p, size_t needed) {                                                          \
        if (needed <= p->capacity) return true;                                                                        \
        if (needed > UINT32_MAX - 1) return false;                                                                     \
        NAME##_Slot *slots = gijk_grow(p->slots, p->slot_count, &p->capacity, needed, sizeof(NAME##_Slot),             \
                                       alignof(NAME##_Slot), p->region);                                               \
        if (slots == nullptr) return false;                                                                            \
        p->slots = slots;                                                                                              \
        return true;                                                                                                   \
    }                                                                                                                  \
    GIJK_FN NAME NAME##_with_capacity(size_t n, GijkRegion *region, const char *file, uint32_t line) {                 \
        NAME p = NAME##_new(region);                                                                                   \
        if (!NAME##_try_reserve(&p, n)) gijk_trap_memory(file, line);                                                  \
        return p;                                                                                                      \
    }                                                                                                                  \
    GIJK_FN GijkHandle NAME##_insert(NAME *p, T item, const char *file, uint32_t line) {                               \
        uint32_t i;                                                                                                    \
        if (p->free != 0) {                                                                                            \
            i = p->free - 1;                                                                                           \
            p->free = p->slots[i].next;                                                                                \
        } else {                                                                                                       \
            if (!NAME##_try_reserve(p, p->slot_count + 1)) gijk_trap_memory(file, line);                               \
            i = (uint32_t)p->slot_count++;                                                                             \
            p->slots[i].generation = 1;                                                                                \
        }                                                                                                              \
        p->slots[i].next = 0;                                                                                          \
        p->slots[i].used = true;                                                                                       \
        p->slots[i].item = item;                                                                                       \
        ++p->len;                                                                                                      \
        return (GijkHandle){i, p->slots[i].generation};                                                                \
    }                                                                                                                  \
    /* The item of a handle, or null when it is gone. */                                                               \
    GIJK_FN T *NAME##_find(const NAME *p, GijkHandle h) {                                                              \
        if (h.index >= p->slot_count) return nullptr;                                                                  \
        NAME##_Slot *s = &p->slots[h.index];                                                                           \
        return s->used && s->generation == h.generation ? &s->item : nullptr;                                          \
    }                                                                                                                  \
    /* Frees the slot of an item that NAME_find gave, after the item moved out. */                                     \
    GIJK_FN void NAME##_free_slot(NAME *p, uint32_t i) {                                                               \
        p->slots[i].used = false;                                                                                      \
        --p->len;                                                                                                      \
        if (p->slots[i].generation == UINT32_MAX) return; /* retired: a new item would get an old number */            \
        ++p->slots[i].generation;                                                                                      \
        p->slots[i].next = p->free;                                                                                    \
        p->free = i + 1;                                                                                               \
    }                                                                                                                  \
    GIJK_FN void NAME##_release(NAME *p) {                                                                             \
        if (p->capacity != 0) gijk_release(p->region, p->slots, p->capacity * sizeof(NAME##_Slot), alignof(NAME##_Slot)); \
        *p = NAME##_new(p->region);                                                                                    \
    }

// ---- The boundary to C ----

// In a library only the functions for C can be seen from outside. A DLL lists them one by one.
#if defined(_WIN32) && defined(GIJK_DLL)
#define GIJK_EXPORT __declspec(dllexport)
#elif defined(_WIN32)
#define GIJK_EXPORT
#else
#define GIJK_EXPORT [[gnu::visibility("default")]]
#endif

// C broke a rule of `function`: "`function` got " + what + name + rest.
[[noreturn]] GIJK_COLD void gijk_trap_call(const char *function, const char *what, const char *name, const char *rest, const char *file, uint32_t line) {
    GijkMessage m = {0};
    const char *const parts[] = {"`", function, "` got ", what, "`", name, "`", rest};
    for (size_t i = 0; i < sizeof parts / sizeof *parts; ++i) gijk_message_add(&m, parts[i]);
    gijk_trap(m.text, file, line);
}
// A null pointer is fine only for 0 items. The address must suit the type, and the items must fit in memory.
GIJK_FN void gijk_check_array(const void *items, size_t len, size_t size, size_t align, const char *function, const char *name, const char *file, uint32_t line) {
    if (items == nullptr && len != 0) gijk_trap_call(function, "a null pointer for ", name, "", file, line);
    if (((uintptr_t)items & (align - 1)) != 0) gijk_trap_call(function, "an address for ", name, " that does not suit its type", file, line);
    if (len > PTRDIFF_MAX / size) gijk_trap_call(function, "more items for ", name, " than fit in memory", file, line);
}
GIJK_FN void gijk_check_pointer(const void *p, size_t align, const char *function, const char *name, const char *file, uint32_t line) {
    gijk_check_array(p, 1, 1, align, function, name, file, line);
}
GIJK_FN void gijk_check_valid(bool fine, const char *function, const char *name, const char *file, uint32_t line) {
    if (!fine) gijk_trap_call(function, "a value for ", name, " that its type does not have", file, line);
}
// The function changes `a`, so nothing else may look at that memory.
GIJK_FN void gijk_check_apart(const void *a, size_t a_size, const void *b, size_t b_size, const char *function, const char *name, const char *rest,
                              const char *file, uint32_t line) {
    const uintptr_t from_a = (uintptr_t)a, from_b = (uintptr_t)b;
    if (a_size == 0 || b_size == 0) return;
    if (from_a < from_b ? a_size <= from_b - from_a : b_size <= from_a - from_b) return;
    gijk_trap_call(function, "the same memory for ", name, rest, file, line);
}
GIJK_FN GijkStr gijk_text_from_c(const char *data, size_t len, const char *function, const char *name, const char *file, uint32_t line) {
    gijk_check_array(data, len, 1, 1, function, name, file, line);
    const GijkStr text = {data, len};
    if (!gijk_is_utf8(text)) gijk_trap_call(function, "bytes for ", name, " that are not UTF-8", file, line);
    return text;
}
// A text for a C function, with a zero byte at its end. Long ones go to new memory, which the caller gives back.
GIJK_FN char *gijk_text_for_c(GijkStr text, char *small, size_t size, const char *function, const char *file, uint32_t line) {
    char *out = small;
    if (text.len != 0 && __builtin_memchr(text.data, 0, text.len) != nullptr) {
        GijkMessage m = {0};
        gijk_message_add(&m, "`");
        gijk_message_add(&m, function);
        gijk_message_add(&m, "` got a text with a zero byte inside, and C would only see the part before it");
        gijk_trap(m.text, file, line);
    }
    if (text.len >= size) out = gijk_heap_allocate(text.len + 1, 1);
    if (out == nullptr) gijk_trap_memory(file, line);
    gijk_copy_bytes(out, text.data, text.len);
    out[text.len] = 0;
    return out;
}
// C code can leave any byte in a bool.
GIJK_FN bool gijk_is_bool(const bool *b) { return *(const unsigned char *)b <= 1; }

GIJK_FN uint64_t gijk_handle_to_c(GijkHandle h) { return (uint64_t)h.generation << 32 | h.index; }
GIJK_FN GijkHandle gijk_handle_from_c(uint64_t h) { return (GijkHandle){(uint32_t)h, (uint32_t)(h >> 32)}; }

// New memory for the C code, with these bytes and a zero byte after them. Its size stands in front of it.
GIJK_FN void *gijk_give(const void *data, size_t size, const char *file, uint32_t line) {
    const size_t before = alignof(max_align_t);
    size_t whole;
    if (__builtin_add_overflow(size, before + 1, &whole)) gijk_trap_memory(file, line);
    unsigned char *memory = gijk_heap_allocate(whole, before);
    if (memory == nullptr) gijk_trap_memory(file, line);
    __builtin_memcpy(memory, &whole, sizeof whole);
    gijk_copy_bytes(memory + before, data, size);
    memory[before + size] = 0;
    return memory + before;
}
GIJK_FN void gijk_take_back(void *given) {
    if (given == nullptr) return;
    unsigned char *memory = (unsigned char *)given - alignof(max_align_t);
    size_t whole;
    __builtin_memcpy(&whole, memory, sizeof whole);
    gijk_heap.release(memory, whole, alignof(max_align_t));
}

// ---- Writing values as text ----

#if !__STDC_HOSTED__
// Gets everything that a program prints.
GIJK_SHARED void (*gijk_write_hook)(const char *data, size_t len) = nullptr;
#endif

// Adds to a text, or writes to the screen when `to` is null.
GIJK_FN void gijk_show_str(GijkString *to, GijkStr s, const char *file, uint32_t line) {
    if (to != nullptr) {
        gijk_string_push(to, s, file, line);
        return;
    }
    if (s.len == 0) return;
#if __STDC_HOSTED__
    fwrite(s.data, 1, s.len, stdout);
#else
    if (gijk_write_hook != nullptr) gijk_write_hook(s.data, s.len);
#endif
}
GIJK_FN void gijk_show_u64(GijkString *to, uint64_t n, const char *file, uint32_t line) {
    char digits[21];
    gijk_show_str(to, (GijkStr){digits, gijk_digits(digits, n, false)}, file, line);
}
GIJK_FN void gijk_show_i64(GijkString *to, int64_t n, const char *file, uint32_t line) {
    char digits[21];
    gijk_show_str(to, (GijkStr){digits, gijk_digits(digits, gijk_magnitude(n), n < 0)}, file, line);
}
GIJK_FN void gijk_show_bool(GijkString *to, bool b, const char *file, uint32_t line) {
    gijk_show_str(to, b ? GIJK_STR("true") : GIJK_STR("false"), file, line);
}
// A text inside another value, such as a list.
GIJK_FN void gijk_show_quoted(GijkString *to, GijkStr s, const char *file, uint32_t line) {
    gijk_show_str(to, GIJK_STR("\""), file, line);
    size_t start = 0;
    for (size_t i = 0; i < s.len; ++i) {
        const char c = s.data[i];
        const char *code = c == '"' ? "\\\"" : c == '\\' ? "\\\\" : c == '\n' ? "\\n" : c == '\t' ? "\\t" : c == '\r' ? "\\r" : nullptr;
        if (code == nullptr) continue;
        gijk_show_str(to, (GijkStr){s.data + start, i - start}, file, line);
        gijk_show_str(to, (GijkStr){code, 2}, file, line);
        start = i + 1;
    }
    if (start < s.len) gijk_show_str(to, (GijkStr){s.data + start, s.len - start}, file, line);
    gijk_show_str(to, GIJK_STR("\""), file, line);
}

#if __STDC_HOSTED__
// As few digits as give the same number back, and always a "." or an "e".
GIJK_FN void gijk_show_float(GijkString *to, double x, bool single, const char *file, uint32_t line) {
    char text[40];
    int len = 0;
    if (x != x) {
        gijk_show_str(to, GIJK_STR("nan"), file, line);
        return;
    }
    if (x > DBL_MAX || x < -DBL_MAX) {
        gijk_show_str(to, x > 0 ? GIJK_STR("inf") : GIJK_STR("-inf"), file, line);
        return;
    }
    const int most = single ? 9 : 17;
    for (int digits = single ? 6 : 15; digits <= most; ++digits) {
        len = snprintf(text, sizeof text - 2, "%.*g", digits, x);
        if (single ? strtof(text, nullptr) == (float)x : strtod(text, nullptr) == x) break;
    }
    bool plain = true;
    for (int i = 0; i < len; ++i) plain = plain && text[i] != '.' && text[i] != 'e';
    if (plain) {
        text[len++] = '.';
        text[len++] = '0';
    }
    gijk_show_str(to, (GijkStr){text, (size_t)len}, file, line);
}
GIJK_FN void gijk_show_f64(GijkString *to, double x, const char *file, uint32_t line) { gijk_show_float(to, x, false, file, line); }
GIJK_FN void gijk_show_f32(GijkString *to, float x, const char *file, uint32_t line) { gijk_show_float(to, x, true, file, line); }

// ---- Files ----

// Adds a whole file to `out`. Gives 0, or why it failed: 1 not found, 2 not allowed, 3 not UTF-8 text, 4 anything else.
GIJK_FN int64_t gijk_read_file(GijkStr path, GijkString *out, const char *file, uint32_t line) {
    if (path.len == 0 || gijk_str_contains(path, (GijkStr){"", 1})) return 1; // a zero byte would end the name early
    GijkString name = gijk_string_with_capacity(path.len + 1, nullptr, file, line);
    gijk_string_push(&name, path, file, line);
    name.data[path.len] = '\0';
    errno = 0;
#ifdef _WIN32
    FILE *f = nullptr;
    fopen_s(&f, name.data, "rb"); // fopen gives a warning there
    // For a folder, Windows says "not allowed". Other systems open it, and reading fails.
    struct _stat64 about;
    if (f == nullptr && errno == EACCES && _stat64(name.data, &about) == 0 && (about.st_mode & _S_IFDIR) != 0) errno = EISDIR;
#else
    FILE *f = fopen(name.data, "rb");
#endif
    const int why = errno;
    gijk_string_drop(&name);
    if (f == nullptr) return why == ENOENT || why == ENOTDIR ? 1 : why == EACCES || why == EPERM ? 2 : 4;
    const size_t before = out->len;
    for (;;) {
        if (out->capacity - out->len < 4096 && !gijk_string_try_reserve(out, out->len + 65536)) {
            fclose(f);
            gijk_trap_memory(file, line);
        }
        const size_t n = fread(out->data + out->len, 1, out->capacity - out->len, f);
        if (n == 0) break;
        out->len += n;
    }
    const bool failed = ferror(f) != 0;
    fclose(f);
    if (failed) return 4;
    return gijk_is_utf8((GijkStr){out->data + before, out->len - before}) ? 0 : 3;
}

// ---- Start and end of a program ----

// A function that may call itself, also through others.
typedef struct GijkFunction {
    void (*code)(void);
    const char *file;
    uint32_t line;
} GijkFunction;

// Running out of stack: the system notices it, so normal calls cost nothing. Only then is the place looked up.
#define GIJK_OUT_OF_STACK "the program ran out of stack, because functions call each other too many times"

#if defined(__linux__) || defined(__APPLE__)
GIJK_SHARED struct {
    const GijkFunction *functions;
    size_t count;
    uintptr_t low, high; // the stack
    struct sigaction before[2];
} gijk_stack;
GIJK_SHARED char gijk_signal_stack[65536]; // the normal one is full when it is needed

typedef struct GijkFrames {
    const GijkFunction *found;
    int left;
} GijkFrames;

GIJK_COLD _Unwind_Reason_Code gijk_look_at_frame(struct _Unwind_Context *context, void *data) {
    GijkFrames *frames = data;
    const uintptr_t start = (uintptr_t)_Unwind_GetRegionStart(context);
    for (size_t i = 0; i < gijk_stack.count; ++i)
        if ((uintptr_t)gijk_stack.functions[i].code == start) frames->found = &gijk_stack.functions[i];
    return frames->found != nullptr || --frames->left == 0 ? _URC_END_OF_STACK : _URC_NO_REASON;
}
GIJK_COLD void gijk_on_signal(int number, siginfo_t *info, void *) {
    const uintptr_t at = (uintptr_t)info->si_addr;
    if (at < gijk_stack.low || at >= gijk_stack.high) {
        // Something else: whoever was there before gets it, because the same signal comes again.
        sigaction(number, &gijk_stack.before[number == SIGBUS], nullptr);
        return;
    }
    GijkFrames frames = {nullptr, 100};
    _Unwind_Backtrace(gijk_look_at_frame, &frames);
    gijk_trap(GIJK_OUT_OF_STACK, frames.found == nullptr ? nullptr : frames.found->file, frames.found == nullptr ? 0 : frames.found->line);
}
GIJK_FN void gijk_watch_stack(const GijkFunction *functions, size_t count) {
    struct rlimit size;
    if (getrlimit(RLIMIT_STACK, &size) != 0 || size.rlim_cur == RLIM_INFINITY) return;
    const uintptr_t here = (uintptr_t)__builtin_frame_address(0);
    if (size.rlim_cur >= here - 65536) return;
    gijk_stack.functions = functions;
    gijk_stack.count = count;
    gijk_stack.high = here;
    gijk_stack.low = here - (uintptr_t)size.rlim_cur - 65536; // with the guard pages below it
    stack_t old;
    if (sigaltstack(nullptr, &old) != 0) return;
    if ((old.ss_flags & SS_DISABLE) != 0) { // sanitizers bring their own
        const stack_t own = {.ss_sp = gijk_signal_stack, .ss_size = sizeof gijk_signal_stack};
        if (sigaltstack(&own, nullptr) != 0) return;
    }
    struct sigaction action = {0};
    action.sa_sigaction = gijk_on_signal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, &gijk_stack.before[0]);
    sigaction(SIGBUS, &action, &gijk_stack.before[1]);
}
#elif defined(_WIN32)
// Two functions of Windows, written here because windows.h defines thousands of short names.
typedef struct GijkException {
    const struct { unsigned long code; } *record;
    void *context;
} GijkException;
__declspec(dllimport) void *__stdcall SetUnhandledExceptionFilter(long(__stdcall *)(GijkException *));
__declspec(dllimport) int __stdcall SetThreadStackGuarantee(unsigned long *);

GIJK_COLD long __stdcall gijk_on_exception(GijkException *e) {
    if (e->record->code == 0xC00000FD) gijk_trap(GIJK_OUT_OF_STACK, nullptr, 0);
    return 0; // Windows goes on as usual
}
GIJK_FN void gijk_watch_stack(const GijkFunction *, size_t) {
    unsigned long spare = 65536; // for the message
    SetThreadStackGuarantee(&spare);
    SetUnhandledExceptionFilter(gijk_on_exception);
}
#else
GIJK_FN void gijk_watch_stack(const GijkFunction *, size_t) {}
#endif

GIJK_FN void gijk_start(const GijkFunction *functions, size_t count) {
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY); // a line ends in "\n" everywhere
#endif
    gijk_watch_stack(functions, count);
}
// The exit code of a program that did its work. It is 1 when its output could not be written, such as on a full disk.
GIJK_FN int gijk_finish(void) {
    if (fflush(stdout) == 0 && !ferror(stdout)) return 0;
    fputs("error: the output could not be written\n", stderr);
    return 1;
}
// An error that reached the end of `main`.
GIJK_COLD int gijk_failed(GijkString *message) {
    fflush(stdout);
    fprintf(stderr, "error: %.*s\n", (int)(message->len < 100000 ? message->len : 100000), message->len == 0 ? "" : message->data);
    gijk_string_drop(message);
    return 1;
}
#endif

#endif // GIJK_RT_H
