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
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <unwind.h>
#endif
#include <time.h>
#ifdef _WIN32
#include <fcntl.h>
#include <direct.h>
#include <io.h>
#include <malloc.h>
#include <sys/stat.h>
#include <wchar.h>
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

#ifdef _WIN32
// Some functions of Windows, written here because windows.h defines thousands of short names.
struct _CONSOLE_READCONSOLE_CONTROL;
union _LARGE_INTEGER;
__declspec(dllimport) int __stdcall GetConsoleMode(void *, unsigned long *);
__declspec(dllimport) int __stdcall ReadConsoleW(void *, void *, unsigned long, unsigned long *, struct _CONSOLE_READCONSOLE_CONTROL *);
__declspec(dllimport) unsigned int __stdcall GetConsoleOutputCP(void);
__declspec(dllimport) int __stdcall SetConsoleOutputCP(unsigned int);
__declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned int, unsigned long, const char *, int, wchar_t *, int);
__declspec(dllimport) int __stdcall WideCharToMultiByte(unsigned int, unsigned long, const wchar_t *, int, char *, int, const char *, int *);
__declspec(dllimport) wchar_t *__stdcall GetCommandLineW(void);
__declspec(dllimport) void __stdcall Sleep(unsigned long);
__declspec(dllimport) unsigned long __stdcall GetFileAttributesW(const wchar_t *);
__declspec(dllimport) int __stdcall QueryPerformanceCounter(union _LARGE_INTEGER *);
__declspec(dllimport) int __stdcall QueryPerformanceFrequency(union _LARGE_INTEGER *);

// The console shows UTF-8 while the program runs, and goes back to what it had.
GIJK_SHARED unsigned int gijk_console_before = 0;
#endif
#if __STDC_HOSTED__
GIJK_FN void gijk_leave_console(void) {
#ifdef _WIN32
    if (gijk_console_before != 0) SetConsoleOutputCP(gijk_console_before);
#endif
}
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
    gijk_leave_console();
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

#define GIJK_SORT(NAME, T, LESS)                                                                                       \
    /* Keeps the order of equal items. Short parts are sorted by moving items, and then two parts become one. */       \
    GIJK_FN void NAME(T *items, size_t len, const char *file, uint32_t line) {                                         \
        enum { SHORT = 16 };                                                                                           \
        size_t sorted = 1;                                                                                             \
        while (sorted < len && !LESS(items[sorted], items[sorted - 1])) ++sorted;                                      \
        if (sorted >= len) return;                                                                                     \
        for (size_t from = 0; from < len; from += len - from < SHORT ? len - from : SHORT) {                           \
            const size_t end = len - from < SHORT ? len : from + SHORT;                                                \
            for (size_t i = from + 1; i < end; ++i) {                                                                  \
                T item = items[i];                                                                                     \
                size_t at = i;                                                                                         \
                for (; at > from && LESS(item, items[at - 1]); --at) items[at] = items[at - 1];                        \
                items[at] = item;                                                                                      \
            }                                                                                                          \
        }                                                                                                              \
        if (len <= SHORT) return;                                                                                      \
        /* The list has this many items, so the size cannot overflow. */                                               \
        T *const other = gijk_heap.allocate(len * sizeof(T), alignof(T));                                              \
        if (other == nullptr) gijk_trap_memory(file, line);                                                            \
        T *a = items, *b = other;                                                                                      \
        for (size_t part = SHORT; part < len; part = part > len / 2 ? len : part * 2) {                                \
            for (size_t from = 0; from < len;) {                                                                       \
                const size_t middle = len - from < part ? len : from + part, end = len - middle < part ? len : middle + part;\
                size_t left = from, right = middle, to = from;                                                         \
                while (left < middle && right < end) {                                                                 \
                    const bool second = LESS(a[right], a[left]);                                                       \
                    b[to++] = second ? a[right] : a[left];                                                             \
                    left += !second;                                                                                   \
                    right += second;                                                                                   \
                }                                                                                                      \
                gijk_copy_bytes(b + to, a + left, (middle - left) * sizeof(T));                                        \
                gijk_copy_bytes(b + to + (middle - left), a + right, (end - right) * sizeof(T));                       \
                from = end;                                                                                            \
            }                                                                                                          \
            T *const swap = a;                                                                                         \
            a = b;                                                                                                     \
            b = swap;                                                                                                  \
        }                                                                                                              \
        if (a != items) gijk_copy_bytes(items, a, len * sizeof(T));                                                    \
        gijk_heap.release(other, len * sizeof(T), alignof(T));                                                         \
    }
// Numbers. A float that is not a number comes last.
#define GIJK_LESS_NUMBER(a, b) ((a) < (b))
#define GIJK_LESS_FLOAT(a, b) ((a) < (b) || ((a) == (a) && (b) != (b)))
#define GIJK_LESS_STR(a, b) (gijk_str_compare(a, b) < 0)
#define GIJK_LESS_STRING(a, b) (gijk_str_compare(gijk_as_str(&(a)), gijk_as_str(&(b))) < 0)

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
    }                                                                                                                 \
    GIJK_FN void NAME##_reverse(NAME s) {                                                                              \
        for (size_t i = 0; i < s.len / 2; ++i) {                                                                       \
            T item = s.items[i];                                                                                       \
            s.items[i] = s.items[s.len - 1 - i];                                                                       \
            s.items[s.len - 1 - i] = item;                                                                             \
        }                                                                                                              \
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

GIJK_FN bool gijk_str_starts_with(GijkStr s, GijkStr part) { return s.len >= part.len && gijk_str_equal((GijkStr){s.data, part.len}, part); }
GIJK_FN bool gijk_str_ends_with(GijkStr s, GijkStr part) { return s.len >= part.len && gijk_str_equal(gijk_str_from(s, s.len - part.len), part); }
GIJK_FN GijkString gijk_str_replace(GijkStr s, GijkStr old, GijkStr with, const char *file, uint32_t line) {
    if (old.len == 0) gijk_trap("an empty text cannot be replaced", file, line);
    GijkString out = gijk_string_with_capacity(s.len, nullptr, file, line);
    for (size_t at; (at = gijk_str_find(s, old)) != SIZE_MAX; s = gijk_str_from(s, at + old.len)) {
        gijk_string_push(&out, (GijkStr){s.data, at}, file, line);
        gijk_string_push(&out, with, file, line);
    }
    gijk_string_push(&out, s, file, line);
    return out;
}

// ---- Letter tables, made by tools/unicode_tables.py ----
// Unicode 15.1.0. Characters below 0x80 are not here.
typedef struct GijkLetters {
    uint32_t first, last;
    int32_t step, distance;
} GijkLetters;
[[maybe_unused]] static const GijkLetters gijk_upper_letters[] = {
    {0xB5, 0xB5, 1, 0x2E7}, {0xE0, 0xF6, 1, -32}, {0xF8, 0xFE, 1, -32}, {0xFF, 0xFF, 1, 121}, {0x101, 0x12F, 2, -1},
    {0x131, 0x131, 1, -232}, {0x133, 0x137, 2, -1}, {0x13A, 0x148, 2, -1}, {0x14B, 0x177, 2, -1}, {0x17A, 0x17E, 2, -1},
    {0x17F, 0x17F, 1, -300}, {0x180, 0x180, 1, 0xC3}, {0x183, 0x185, 2, -1}, {0x188, 0x188, 1, -1},
    {0x18C, 0x18C, 1, -1}, {0x192, 0x192, 1, -1}, {0x195, 0x195, 1, 97}, {0x199, 0x199, 1, -1}, {0x19A, 0x19A, 1, 0xA3},
    {0x19E, 0x19E, 1, 0x82}, {0x1A1, 0x1A5, 2, -1}, {0x1A8, 0x1A8, 1, -1}, {0x1AD, 0x1AD, 1, -1}, {0x1B0, 0x1B0, 1, -1},
    {0x1B4, 0x1B6, 2, -1}, {0x1B9, 0x1B9, 1, -1}, {0x1BD, 0x1BD, 1, -1}, {0x1BF, 0x1BF, 1, 56}, {0x1C5, 0x1C5, 1, -1},
    {0x1C6, 0x1C6, 1, -2}, {0x1C8, 0x1C8, 1, -1}, {0x1C9, 0x1C9, 1, -2}, {0x1CB, 0x1CB, 1, -1}, {0x1CC, 0x1CC, 1, -2},
    {0x1CE, 0x1DC, 2, -1}, {0x1DD, 0x1DD, 1, -79}, {0x1DF, 0x1EF, 2, -1}, {0x1F2, 0x1F2, 1, -1}, {0x1F3, 0x1F3, 1, -2},
    {0x1F5, 0x1F5, 1, -1}, {0x1F9, 0x21F, 2, -1}, {0x223, 0x233, 2, -1}, {0x23C, 0x23C, 1, -1},
    {0x23F, 0x240, 1, 0x2A3F}, {0x242, 0x242, 1, -1}, {0x247, 0x24F, 2, -1}, {0x250, 0x250, 1, 0x2A1F},
    {0x251, 0x251, 1, 0x2A1C}, {0x252, 0x252, 1, 0x2A1E}, {0x253, 0x253, 1, -210}, {0x254, 0x254, 1, -206},
    {0x256, 0x257, 1, -205}, {0x259, 0x259, 1, -202}, {0x25B, 0x25B, 1, -203}, {0x25C, 0x25C, 1, 0xA54F},
    {0x260, 0x260, 1, -205}, {0x261, 0x261, 1, 0xA54B}, {0x263, 0x263, 1, -207}, {0x265, 0x265, 1, 0xA528},
    {0x266, 0x266, 1, 0xA544}, {0x268, 0x268, 1, -209}, {0x269, 0x269, 1, -211}, {0x26A, 0x26A, 1, 0xA544},
    {0x26B, 0x26B, 1, 0x29F7}, {0x26C, 0x26C, 1, 0xA541}, {0x26F, 0x26F, 1, -211}, {0x271, 0x271, 1, 0x29FD},
    {0x272, 0x272, 1, -213}, {0x275, 0x275, 1, -214}, {0x27D, 0x27D, 1, 0x29E7}, {0x280, 0x280, 1, -218},
    {0x282, 0x282, 1, 0xA543}, {0x283, 0x283, 1, -218}, {0x287, 0x287, 1, 0xA52A}, {0x288, 0x288, 1, -218},
    {0x289, 0x289, 1, -69}, {0x28A, 0x28B, 1, -217}, {0x28C, 0x28C, 1, -71}, {0x292, 0x292, 1, -219},
    {0x29D, 0x29D, 1, 0xA515}, {0x29E, 0x29E, 1, 0xA512}, {0x345, 0x345, 1, 84}, {0x371, 0x373, 2, -1},
    {0x377, 0x377, 1, -1}, {0x37B, 0x37D, 1, 0x82}, {0x3AC, 0x3AC, 1, -38}, {0x3AD, 0x3AF, 1, -37},
    {0x3B1, 0x3C1, 1, -32}, {0x3C2, 0x3C2, 1, -31}, {0x3C3, 0x3CB, 1, -32}, {0x3CC, 0x3CC, 1, -64},
    {0x3CD, 0x3CE, 1, -63}, {0x3D0, 0x3D0, 1, -62}, {0x3D1, 0x3D1, 1, -57}, {0x3D5, 0x3D5, 1, -47},
    {0x3D6, 0x3D6, 1, -54}, {0x3D7, 0x3D7, 1, -8}, {0x3D9, 0x3EF, 2, -1}, {0x3F0, 0x3F0, 1, -86},
    {0x3F1, 0x3F1, 1, -80}, {0x3F2, 0x3F2, 1, 7}, {0x3F3, 0x3F3, 1, -116}, {0x3F5, 0x3F5, 1, -96},
    {0x3F8, 0x3F8, 1, -1}, {0x3FB, 0x3FB, 1, -1}, {0x430, 0x44F, 1, -32}, {0x450, 0x45F, 1, -80}, {0x461, 0x481, 2, -1},
    {0x48B, 0x4BF, 2, -1}, {0x4C2, 0x4CE, 2, -1}, {0x4CF, 0x4CF, 1, -15}, {0x4D1, 0x52F, 2, -1}, {0x561, 0x586, 1, -48},
    {0x10D0, 0x10FA, 1, 0xBC0}, {0x10FD, 0x10FF, 1, 0xBC0}, {0x13F8, 0x13FD, 1, -8}, {0x1C80, 0x1C80, 1, -6254},
    {0x1C81, 0x1C81, 1, -6253}, {0x1C82, 0x1C82, 1, -6244}, {0x1C83, 0x1C84, 1, -6242}, {0x1C85, 0x1C85, 1, -6243},
    {0x1C86, 0x1C86, 1, -6236}, {0x1C87, 0x1C87, 1, -6181}, {0x1C88, 0x1C88, 1, 0x89C2}, {0x1D79, 0x1D79, 1, 0x8A04},
    {0x1D7D, 0x1D7D, 1, 0xEE6}, {0x1D8E, 0x1D8E, 1, 0x8A38}, {0x1E01, 0x1E95, 2, -1}, {0x1E9B, 0x1E9B, 1, -59},
    {0x1EA1, 0x1EFF, 2, -1}, {0x1F00, 0x1F07, 1, 8}, {0x1F10, 0x1F15, 1, 8}, {0x1F20, 0x1F27, 1, 8},
    {0x1F30, 0x1F37, 1, 8}, {0x1F40, 0x1F45, 1, 8}, {0x1F51, 0x1F57, 2, 8}, {0x1F60, 0x1F67, 1, 8},
    {0x1F70, 0x1F71, 1, 74}, {0x1F72, 0x1F75, 1, 86}, {0x1F76, 0x1F77, 1, 100}, {0x1F78, 0x1F79, 1, 0x80},
    {0x1F7A, 0x1F7B, 1, 112}, {0x1F7C, 0x1F7D, 1, 126}, {0x1FB0, 0x1FB1, 1, 8}, {0x1FBE, 0x1FBE, 1, -7205},
    {0x1FD0, 0x1FD1, 1, 8}, {0x1FE0, 0x1FE1, 1, 8}, {0x1FE5, 0x1FE5, 1, 7}, {0x214E, 0x214E, 1, -28},
    {0x2170, 0x217F, 1, -16}, {0x2184, 0x2184, 1, -1}, {0x24D0, 0x24E9, 1, -26}, {0x2C30, 0x2C5F, 1, -48},
    {0x2C61, 0x2C61, 1, -1}, {0x2C65, 0x2C65, 1, -10795}, {0x2C66, 0x2C66, 1, -10792}, {0x2C68, 0x2C6C, 2, -1},
    {0x2C73, 0x2C73, 1, -1}, {0x2C76, 0x2C76, 1, -1}, {0x2C81, 0x2CE3, 2, -1}, {0x2CEC, 0x2CEE, 2, -1},
    {0x2CF3, 0x2CF3, 1, -1}, {0x2D00, 0x2D25, 1, -7264}, {0x2D27, 0x2D27, 1, -7264}, {0x2D2D, 0x2D2D, 1, -7264},
    {0xA641, 0xA66D, 2, -1}, {0xA681, 0xA69B, 2, -1}, {0xA723, 0xA72F, 2, -1}, {0xA733, 0xA76F, 2, -1},
    {0xA77A, 0xA77C, 2, -1}, {0xA77F, 0xA787, 2, -1}, {0xA78C, 0xA78C, 1, -1}, {0xA791, 0xA793, 2, -1},
    {0xA794, 0xA794, 1, 48}, {0xA797, 0xA7A9, 2, -1}, {0xA7B5, 0xA7C3, 2, -1}, {0xA7C8, 0xA7CA, 2, -1},
    {0xA7D1, 0xA7D1, 1, -1}, {0xA7D7, 0xA7D9, 2, -1}, {0xA7F6, 0xA7F6, 1, -1}, {0xAB53, 0xAB53, 1, -928},
    {0xAB70, 0xABBF, 1, -38864}, {0xFF41, 0xFF5A, 1, -32}, {0x10428, 0x1044F, 1, -40}, {0x104D8, 0x104FB, 1, -40},
    {0x10597, 0x105A1, 1, -39}, {0x105A3, 0x105B1, 1, -39}, {0x105B3, 0x105B9, 1, -39}, {0x105BB, 0x105BC, 1, -39},
    {0x10CC0, 0x10CF2, 1, -64}, {0x118C0, 0x118DF, 1, -32}, {0x16E60, 0x16E7F, 1, -32}, {0x1E922, 0x1E943, 1, -34},
};
[[maybe_unused]] static const GijkLetters gijk_lower_letters[] = {
    {0xC0, 0xD6, 1, 32}, {0xD8, 0xDE, 1, 32}, {0x100, 0x12E, 2, 1}, {0x132, 0x136, 2, 1}, {0x139, 0x147, 2, 1},
    {0x14A, 0x176, 2, 1}, {0x178, 0x178, 1, -121}, {0x179, 0x17D, 2, 1}, {0x181, 0x181, 1, 0xD2}, {0x182, 0x184, 2, 1},
    {0x186, 0x186, 1, 0xCE}, {0x187, 0x187, 1, 1}, {0x189, 0x18A, 1, 0xCD}, {0x18B, 0x18B, 1, 1}, {0x18E, 0x18E, 1, 79},
    {0x18F, 0x18F, 1, 0xCA}, {0x190, 0x190, 1, 0xCB}, {0x191, 0x191, 1, 1}, {0x193, 0x193, 1, 0xCD},
    {0x194, 0x194, 1, 0xCF}, {0x196, 0x196, 1, 0xD3}, {0x197, 0x197, 1, 0xD1}, {0x198, 0x198, 1, 1},
    {0x19C, 0x19C, 1, 0xD3}, {0x19D, 0x19D, 1, 0xD5}, {0x19F, 0x19F, 1, 0xD6}, {0x1A0, 0x1A4, 2, 1},
    {0x1A6, 0x1A6, 1, 0xDA}, {0x1A7, 0x1A7, 1, 1}, {0x1A9, 0x1A9, 1, 0xDA}, {0x1AC, 0x1AC, 1, 1},
    {0x1AE, 0x1AE, 1, 0xDA}, {0x1AF, 0x1AF, 1, 1}, {0x1B1, 0x1B2, 1, 0xD9}, {0x1B3, 0x1B5, 2, 1},
    {0x1B7, 0x1B7, 1, 0xDB}, {0x1B8, 0x1B8, 1, 1}, {0x1BC, 0x1BC, 1, 1}, {0x1C4, 0x1C4, 1, 2}, {0x1C5, 0x1C5, 1, 1},
    {0x1C7, 0x1C7, 1, 2}, {0x1C8, 0x1C8, 1, 1}, {0x1CA, 0x1CA, 1, 2}, {0x1CB, 0x1DB, 2, 1}, {0x1DE, 0x1EE, 2, 1},
    {0x1F1, 0x1F1, 1, 2}, {0x1F2, 0x1F4, 2, 1}, {0x1F6, 0x1F6, 1, -97}, {0x1F7, 0x1F7, 1, -56}, {0x1F8, 0x21E, 2, 1},
    {0x220, 0x220, 1, -130}, {0x222, 0x232, 2, 1}, {0x23A, 0x23A, 1, 0x2A2B}, {0x23B, 0x23B, 1, 1},
    {0x23D, 0x23D, 1, -163}, {0x23E, 0x23E, 1, 0x2A28}, {0x241, 0x241, 1, 1}, {0x243, 0x243, 1, -195},
    {0x244, 0x244, 1, 69}, {0x245, 0x245, 1, 71}, {0x246, 0x24E, 2, 1}, {0x370, 0x372, 2, 1}, {0x376, 0x376, 1, 1},
    {0x37F, 0x37F, 1, 116}, {0x386, 0x386, 1, 38}, {0x388, 0x38A, 1, 37}, {0x38C, 0x38C, 1, 64}, {0x38E, 0x38F, 1, 63},
    {0x391, 0x3A1, 1, 32}, {0x3A3, 0x3AB, 1, 32}, {0x3CF, 0x3CF, 1, 8}, {0x3D8, 0x3EE, 2, 1}, {0x3F4, 0x3F4, 1, -60},
    {0x3F7, 0x3F7, 1, 1}, {0x3F9, 0x3F9, 1, -7}, {0x3FA, 0x3FA, 1, 1}, {0x3FD, 0x3FF, 1, -130}, {0x400, 0x40F, 1, 80},
    {0x410, 0x42F, 1, 32}, {0x460, 0x480, 2, 1}, {0x48A, 0x4BE, 2, 1}, {0x4C0, 0x4C0, 1, 15}, {0x4C1, 0x4CD, 2, 1},
    {0x4D0, 0x52E, 2, 1}, {0x531, 0x556, 1, 48}, {0x10A0, 0x10C5, 1, 0x1C60}, {0x10C7, 0x10C7, 1, 0x1C60},
    {0x10CD, 0x10CD, 1, 0x1C60}, {0x13A0, 0x13EF, 1, 0x97D0}, {0x13F0, 0x13F5, 1, 8}, {0x1C90, 0x1CBA, 1, -3008},
    {0x1CBD, 0x1CBF, 1, -3008}, {0x1E00, 0x1E94, 2, 1}, {0x1E9E, 0x1E9E, 1, -7615}, {0x1EA0, 0x1EFE, 2, 1},
    {0x1F08, 0x1F0F, 1, -8}, {0x1F18, 0x1F1D, 1, -8}, {0x1F28, 0x1F2F, 1, -8}, {0x1F38, 0x1F3F, 1, -8},
    {0x1F48, 0x1F4D, 1, -8}, {0x1F59, 0x1F5F, 2, -8}, {0x1F68, 0x1F6F, 1, -8}, {0x1F88, 0x1F8F, 1, -8},
    {0x1F98, 0x1F9F, 1, -8}, {0x1FA8, 0x1FAF, 1, -8}, {0x1FB8, 0x1FB9, 1, -8}, {0x1FBA, 0x1FBB, 1, -74},
    {0x1FBC, 0x1FBC, 1, -9}, {0x1FC8, 0x1FCB, 1, -86}, {0x1FCC, 0x1FCC, 1, -9}, {0x1FD8, 0x1FD9, 1, -8},
    {0x1FDA, 0x1FDB, 1, -100}, {0x1FE8, 0x1FE9, 1, -8}, {0x1FEA, 0x1FEB, 1, -112}, {0x1FEC, 0x1FEC, 1, -7},
    {0x1FF8, 0x1FF9, 1, -128}, {0x1FFA, 0x1FFB, 1, -126}, {0x1FFC, 0x1FFC, 1, -9}, {0x2126, 0x2126, 1, -7517},
    {0x212A, 0x212A, 1, -8383}, {0x212B, 0x212B, 1, -8262}, {0x2132, 0x2132, 1, 28}, {0x2160, 0x216F, 1, 16},
    {0x2183, 0x2183, 1, 1}, {0x24B6, 0x24CF, 1, 26}, {0x2C00, 0x2C2F, 1, 48}, {0x2C60, 0x2C60, 1, 1},
    {0x2C62, 0x2C62, 1, -10743}, {0x2C63, 0x2C63, 1, -3814}, {0x2C64, 0x2C64, 1, -10727}, {0x2C67, 0x2C6B, 2, 1},
    {0x2C6D, 0x2C6D, 1, -10780}, {0x2C6E, 0x2C6E, 1, -10749}, {0x2C6F, 0x2C6F, 1, -10783}, {0x2C70, 0x2C70, 1, -10782},
    {0x2C72, 0x2C72, 1, 1}, {0x2C75, 0x2C75, 1, 1}, {0x2C7E, 0x2C7F, 1, -10815}, {0x2C80, 0x2CE2, 2, 1},
    {0x2CEB, 0x2CED, 2, 1}, {0x2CF2, 0x2CF2, 1, 1}, {0xA640, 0xA66C, 2, 1}, {0xA680, 0xA69A, 2, 1},
    {0xA722, 0xA72E, 2, 1}, {0xA732, 0xA76E, 2, 1}, {0xA779, 0xA77B, 2, 1}, {0xA77D, 0xA77D, 1, -35332},
    {0xA77E, 0xA786, 2, 1}, {0xA78B, 0xA78B, 1, 1}, {0xA78D, 0xA78D, 1, -42280}, {0xA790, 0xA792, 2, 1},
    {0xA796, 0xA7A8, 2, 1}, {0xA7AA, 0xA7AA, 1, -42308}, {0xA7AB, 0xA7AB, 1, -42319}, {0xA7AC, 0xA7AC, 1, -42315},
    {0xA7AD, 0xA7AD, 1, -42305}, {0xA7AE, 0xA7AE, 1, -42308}, {0xA7B0, 0xA7B0, 1, -42258}, {0xA7B1, 0xA7B1, 1, -42282},
    {0xA7B2, 0xA7B2, 1, -42261}, {0xA7B3, 0xA7B3, 1, 0x3A0}, {0xA7B4, 0xA7C2, 2, 1}, {0xA7C4, 0xA7C4, 1, -48},
    {0xA7C5, 0xA7C5, 1, -42307}, {0xA7C6, 0xA7C6, 1, -35384}, {0xA7C7, 0xA7C9, 2, 1}, {0xA7D0, 0xA7D0, 1, 1},
    {0xA7D6, 0xA7D8, 2, 1}, {0xA7F5, 0xA7F5, 1, 1}, {0xFF21, 0xFF3A, 1, 32}, {0x10400, 0x10427, 1, 40},
    {0x104B0, 0x104D3, 1, 40}, {0x10570, 0x1057A, 1, 39}, {0x1057C, 0x1058A, 1, 39}, {0x1058C, 0x10592, 1, 39},
    {0x10594, 0x10595, 1, 39}, {0x10C80, 0x10CB2, 1, 64}, {0x118A0, 0x118BF, 1, 32}, {0x16E40, 0x16E5F, 1, 32},
    {0x1E900, 0x1E921, 1, 34},
};
// One character that becomes two or three.
[[maybe_unused]] static const uint32_t gijk_upper_more[][4] = {
    {0xDF, 83, 83, 0}, {0x149, 0x2BC, 78, 0}, {0x1F0, 74, 0x30C, 0}, {0x390, 0x399, 0x308, 0x301},
    {0x3B0, 0x3A5, 0x308, 0x301}, {0x587, 0x535, 0x552, 0}, {0x1E96, 72, 0x331, 0}, {0x1E97, 84, 0x308, 0},
    {0x1E98, 87, 0x30A, 0}, {0x1E99, 89, 0x30A, 0}, {0x1E9A, 65, 0x2BE, 0}, {0x1F50, 0x3A5, 0x313, 0},
    {0x1F52, 0x3A5, 0x313, 0x300}, {0x1F54, 0x3A5, 0x313, 0x301}, {0x1F56, 0x3A5, 0x313, 0x342},
    {0x1F80, 0x1F08, 0x399, 0}, {0x1F81, 0x1F09, 0x399, 0}, {0x1F82, 0x1F0A, 0x399, 0}, {0x1F83, 0x1F0B, 0x399, 0},
    {0x1F84, 0x1F0C, 0x399, 0}, {0x1F85, 0x1F0D, 0x399, 0}, {0x1F86, 0x1F0E, 0x399, 0}, {0x1F87, 0x1F0F, 0x399, 0},
    {0x1F88, 0x1F08, 0x399, 0}, {0x1F89, 0x1F09, 0x399, 0}, {0x1F8A, 0x1F0A, 0x399, 0}, {0x1F8B, 0x1F0B, 0x399, 0},
    {0x1F8C, 0x1F0C, 0x399, 0}, {0x1F8D, 0x1F0D, 0x399, 0}, {0x1F8E, 0x1F0E, 0x399, 0}, {0x1F8F, 0x1F0F, 0x399, 0},
    {0x1F90, 0x1F28, 0x399, 0}, {0x1F91, 0x1F29, 0x399, 0}, {0x1F92, 0x1F2A, 0x399, 0}, {0x1F93, 0x1F2B, 0x399, 0},
    {0x1F94, 0x1F2C, 0x399, 0}, {0x1F95, 0x1F2D, 0x399, 0}, {0x1F96, 0x1F2E, 0x399, 0}, {0x1F97, 0x1F2F, 0x399, 0},
    {0x1F98, 0x1F28, 0x399, 0}, {0x1F99, 0x1F29, 0x399, 0}, {0x1F9A, 0x1F2A, 0x399, 0}, {0x1F9B, 0x1F2B, 0x399, 0},
    {0x1F9C, 0x1F2C, 0x399, 0}, {0x1F9D, 0x1F2D, 0x399, 0}, {0x1F9E, 0x1F2E, 0x399, 0}, {0x1F9F, 0x1F2F, 0x399, 0},
    {0x1FA0, 0x1F68, 0x399, 0}, {0x1FA1, 0x1F69, 0x399, 0}, {0x1FA2, 0x1F6A, 0x399, 0}, {0x1FA3, 0x1F6B, 0x399, 0},
    {0x1FA4, 0x1F6C, 0x399, 0}, {0x1FA5, 0x1F6D, 0x399, 0}, {0x1FA6, 0x1F6E, 0x399, 0}, {0x1FA7, 0x1F6F, 0x399, 0},
    {0x1FA8, 0x1F68, 0x399, 0}, {0x1FA9, 0x1F69, 0x399, 0}, {0x1FAA, 0x1F6A, 0x399, 0}, {0x1FAB, 0x1F6B, 0x399, 0},
    {0x1FAC, 0x1F6C, 0x399, 0}, {0x1FAD, 0x1F6D, 0x399, 0}, {0x1FAE, 0x1F6E, 0x399, 0}, {0x1FAF, 0x1F6F, 0x399, 0},
    {0x1FB2, 0x1FBA, 0x399, 0}, {0x1FB3, 0x391, 0x399, 0}, {0x1FB4, 0x386, 0x399, 0}, {0x1FB6, 0x391, 0x342, 0},
    {0x1FB7, 0x391, 0x342, 0x399}, {0x1FBC, 0x391, 0x399, 0}, {0x1FC2, 0x1FCA, 0x399, 0}, {0x1FC3, 0x397, 0x399, 0},
    {0x1FC4, 0x389, 0x399, 0}, {0x1FC6, 0x397, 0x342, 0}, {0x1FC7, 0x397, 0x342, 0x399}, {0x1FCC, 0x397, 0x399, 0},
    {0x1FD2, 0x399, 0x308, 0x300}, {0x1FD3, 0x399, 0x308, 0x301}, {0x1FD6, 0x399, 0x342, 0},
    {0x1FD7, 0x399, 0x308, 0x342}, {0x1FE2, 0x3A5, 0x308, 0x300}, {0x1FE3, 0x3A5, 0x308, 0x301},
    {0x1FE4, 0x3A1, 0x313, 0}, {0x1FE6, 0x3A5, 0x342, 0}, {0x1FE7, 0x3A5, 0x308, 0x342}, {0x1FF2, 0x1FFA, 0x399, 0},
    {0x1FF3, 0x3A9, 0x399, 0}, {0x1FF4, 0x38F, 0x399, 0}, {0x1FF6, 0x3A9, 0x342, 0}, {0x1FF7, 0x3A9, 0x342, 0x399},
    {0x1FFC, 0x3A9, 0x399, 0}, {0xFB00, 70, 70, 0}, {0xFB01, 70, 73, 0}, {0xFB02, 70, 76, 0}, {0xFB03, 70, 70, 73},
    {0xFB04, 70, 70, 76}, {0xFB05, 83, 84, 0}, {0xFB06, 83, 84, 0}, {0xFB13, 0x544, 0x546, 0},
    {0xFB14, 0x544, 0x535, 0}, {0xFB15, 0x544, 0x53B, 0}, {0xFB16, 0x54E, 0x546, 0}, {0xFB17, 0x544, 0x53D, 0},
};
// Characters with an upper or a lower form, and characters that do not end a word.
[[maybe_unused]] static const uint32_t gijk_cased[][2] = {
    {0xAA, 0xAA}, {0xB5, 0xB5}, {0xBA, 0xBA}, {0xC0, 0xD6}, {0xD8, 0xF6}, {0xF8, 0x1BA}, {0x1BC, 0x1BF}, {0x1C4, 0x293},
    {0x295, 0x2AF}, {0x370, 0x373}, {0x376, 0x377}, {0x37B, 0x37D}, {0x37F, 0x37F}, {0x386, 0x386}, {0x388, 0x38A},
    {0x38C, 0x38C}, {0x38E, 0x3A1}, {0x3A3, 0x3F5}, {0x3F7, 0x481}, {0x48A, 0x52F}, {0x531, 0x556}, {0x560, 0x588},
    {0x10A0, 0x10C5}, {0x10C7, 0x10C7}, {0x10CD, 0x10CD}, {0x10D0, 0x10FA}, {0x10FD, 0x10FF}, {0x13A0, 0x13F5},
    {0x13F8, 0x13FD}, {0x1C80, 0x1C88}, {0x1C90, 0x1CBA}, {0x1CBD, 0x1CBF}, {0x1D00, 0x1D2B}, {0x1D6B, 0x1D77},
    {0x1D79, 0x1D9A}, {0x1E00, 0x1F15}, {0x1F18, 0x1F1D}, {0x1F20, 0x1F45}, {0x1F48, 0x1F4D}, {0x1F50, 0x1F57},
    {0x1F59, 0x1F59}, {0x1F5B, 0x1F5B}, {0x1F5D, 0x1F5D}, {0x1F5F, 0x1F7D}, {0x1F80, 0x1FB4}, {0x1FB6, 0x1FBC},
    {0x1FBE, 0x1FBE}, {0x1FC2, 0x1FC4}, {0x1FC6, 0x1FCC}, {0x1FD0, 0x1FD3}, {0x1FD6, 0x1FDB}, {0x1FE0, 0x1FEC},
    {0x1FF2, 0x1FF4}, {0x1FF6, 0x1FFC}, {0x2102, 0x2102}, {0x2107, 0x2107}, {0x210A, 0x2113}, {0x2115, 0x2115},
    {0x2119, 0x211D}, {0x2124, 0x2124}, {0x2126, 0x2126}, {0x2128, 0x2128}, {0x212A, 0x212D}, {0x212F, 0x2134},
    {0x2139, 0x2139}, {0x213C, 0x213F}, {0x2145, 0x2149}, {0x214E, 0x214E}, {0x2160, 0x217F}, {0x2183, 0x2184},
    {0x24B6, 0x24E9}, {0x2C00, 0x2C7B}, {0x2C7E, 0x2CE4}, {0x2CEB, 0x2CEE}, {0x2CF2, 0x2CF3}, {0x2D00, 0x2D25},
    {0x2D27, 0x2D27}, {0x2D2D, 0x2D2D}, {0xA640, 0xA66D}, {0xA680, 0xA69B}, {0xA722, 0xA76F}, {0xA771, 0xA787},
    {0xA78B, 0xA78E}, {0xA790, 0xA7CA}, {0xA7D0, 0xA7D1}, {0xA7D3, 0xA7D3}, {0xA7D5, 0xA7D9}, {0xA7F5, 0xA7F6},
    {0xA7FA, 0xA7FA}, {0xAB30, 0xAB5A}, {0xAB60, 0xAB68}, {0xAB70, 0xABBF}, {0xFB00, 0xFB06}, {0xFB13, 0xFB17},
    {0xFF21, 0xFF3A}, {0xFF41, 0xFF5A}, {0x10400, 0x1044F}, {0x104B0, 0x104D3}, {0x104D8, 0x104FB}, {0x10570, 0x1057A},
    {0x1057C, 0x1058A}, {0x1058C, 0x10592}, {0x10594, 0x10595}, {0x10597, 0x105A1}, {0x105A3, 0x105B1},
    {0x105B3, 0x105B9}, {0x105BB, 0x105BC}, {0x10C80, 0x10CB2}, {0x10CC0, 0x10CF2}, {0x118A0, 0x118DF},
    {0x16E40, 0x16E7F}, {0x1D400, 0x1D454}, {0x1D456, 0x1D49C}, {0x1D49E, 0x1D49F}, {0x1D4A2, 0x1D4A2},
    {0x1D4A5, 0x1D4A6}, {0x1D4A9, 0x1D4AC}, {0x1D4AE, 0x1D4B9}, {0x1D4BB, 0x1D4BB}, {0x1D4BD, 0x1D4C3},
    {0x1D4C5, 0x1D505}, {0x1D507, 0x1D50A}, {0x1D50D, 0x1D514}, {0x1D516, 0x1D51C}, {0x1D51E, 0x1D539},
    {0x1D53B, 0x1D53E}, {0x1D540, 0x1D544}, {0x1D546, 0x1D546}, {0x1D54A, 0x1D550}, {0x1D552, 0x1D6A5},
    {0x1D6A8, 0x1D6C0}, {0x1D6C2, 0x1D6DA}, {0x1D6DC, 0x1D6FA}, {0x1D6FC, 0x1D714}, {0x1D716, 0x1D734},
    {0x1D736, 0x1D74E}, {0x1D750, 0x1D76E}, {0x1D770, 0x1D788}, {0x1D78A, 0x1D7A8}, {0x1D7AA, 0x1D7C2},
    {0x1D7C4, 0x1D7CB}, {0x1DF00, 0x1DF09}, {0x1DF0B, 0x1DF1E}, {0x1DF25, 0x1DF2A}, {0x1E900, 0x1E943},
    {0x1F130, 0x1F149}, {0x1F150, 0x1F169}, {0x1F170, 0x1F189},
};
[[maybe_unused]] static const uint32_t gijk_looked_through[][2] = {
    {0xA8, 0xA8}, {0xAD, 0xAD}, {0xAF, 0xAF}, {0xB4, 0xB4}, {0xB7, 0xB8}, {0x2B0, 0x36F}, {0x374, 0x375},
    {0x37A, 0x37A}, {0x384, 0x385}, {0x387, 0x387}, {0x483, 0x489}, {0x559, 0x559}, {0x55F, 0x55F}, {0x591, 0x5BD},
    {0x5BF, 0x5BF}, {0x5C1, 0x5C2}, {0x5C4, 0x5C5}, {0x5C7, 0x5C7}, {0x5F4, 0x5F4}, {0x600, 0x605}, {0x610, 0x61A},
    {0x61C, 0x61C}, {0x640, 0x640}, {0x64B, 0x65F}, {0x670, 0x670}, {0x6D6, 0x6DD}, {0x6DF, 0x6E8}, {0x6EA, 0x6ED},
    {0x70F, 0x70F}, {0x711, 0x711}, {0x730, 0x74A}, {0x7A6, 0x7B0}, {0x7EB, 0x7F5}, {0x7FA, 0x7FA}, {0x7FD, 0x7FD},
    {0x816, 0x82D}, {0x859, 0x85B}, {0x888, 0x888}, {0x890, 0x891}, {0x898, 0x89F}, {0x8C9, 0x902}, {0x93A, 0x93A},
    {0x93C, 0x93C}, {0x941, 0x948}, {0x94D, 0x94D}, {0x951, 0x957}, {0x962, 0x963}, {0x971, 0x971}, {0x981, 0x981},
    {0x9BC, 0x9BC}, {0x9C1, 0x9C4}, {0x9CD, 0x9CD}, {0x9E2, 0x9E3}, {0x9FE, 0x9FE}, {0xA01, 0xA02}, {0xA3C, 0xA3C},
    {0xA41, 0xA42}, {0xA47, 0xA48}, {0xA4B, 0xA4D}, {0xA51, 0xA51}, {0xA70, 0xA71}, {0xA75, 0xA75}, {0xA81, 0xA82},
    {0xABC, 0xABC}, {0xAC1, 0xAC5}, {0xAC7, 0xAC8}, {0xACD, 0xACD}, {0xAE2, 0xAE3}, {0xAFA, 0xAFF}, {0xB01, 0xB01},
    {0xB3C, 0xB3C}, {0xB3F, 0xB3F}, {0xB41, 0xB44}, {0xB4D, 0xB4D}, {0xB55, 0xB56}, {0xB62, 0xB63}, {0xB82, 0xB82},
    {0xBC0, 0xBC0}, {0xBCD, 0xBCD}, {0xC00, 0xC00}, {0xC04, 0xC04}, {0xC3C, 0xC3C}, {0xC3E, 0xC40}, {0xC46, 0xC48},
    {0xC4A, 0xC4D}, {0xC55, 0xC56}, {0xC62, 0xC63}, {0xC81, 0xC81}, {0xCBC, 0xCBC}, {0xCBF, 0xCBF}, {0xCC6, 0xCC6},
    {0xCCC, 0xCCD}, {0xCE2, 0xCE3}, {0xD00, 0xD01}, {0xD3B, 0xD3C}, {0xD41, 0xD44}, {0xD4D, 0xD4D}, {0xD62, 0xD63},
    {0xD81, 0xD81}, {0xDCA, 0xDCA}, {0xDD2, 0xDD4}, {0xDD6, 0xDD6}, {0xE31, 0xE31}, {0xE34, 0xE3A}, {0xE46, 0xE4E},
    {0xEB1, 0xEB1}, {0xEB4, 0xEBC}, {0xEC6, 0xEC6}, {0xEC8, 0xECE}, {0xF18, 0xF19}, {0xF35, 0xF35}, {0xF37, 0xF37},
    {0xF39, 0xF39}, {0xF71, 0xF7E}, {0xF80, 0xF84}, {0xF86, 0xF87}, {0xF8D, 0xF97}, {0xF99, 0xFBC}, {0xFC6, 0xFC6},
    {0x102D, 0x1030}, {0x1032, 0x1037}, {0x1039, 0x103A}, {0x103D, 0x103E}, {0x1058, 0x1059}, {0x105E, 0x1060},
    {0x1071, 0x1074}, {0x1082, 0x1082}, {0x1085, 0x1086}, {0x108D, 0x108D}, {0x109D, 0x109D}, {0x10FC, 0x10FC},
    {0x135D, 0x135F}, {0x1712, 0x1714}, {0x1732, 0x1733}, {0x1752, 0x1753}, {0x1772, 0x1773}, {0x17B4, 0x17B5},
    {0x17B7, 0x17BD}, {0x17C6, 0x17C6}, {0x17C9, 0x17D3}, {0x17D7, 0x17D7}, {0x17DD, 0x17DD}, {0x180B, 0x180F},
    {0x1843, 0x1843}, {0x1885, 0x1886}, {0x18A9, 0x18A9}, {0x1920, 0x1922}, {0x1927, 0x1928}, {0x1932, 0x1932},
    {0x1939, 0x193B}, {0x1A17, 0x1A18}, {0x1A1B, 0x1A1B}, {0x1A56, 0x1A56}, {0x1A58, 0x1A5E}, {0x1A60, 0x1A60},
    {0x1A62, 0x1A62}, {0x1A65, 0x1A6C}, {0x1A73, 0x1A7C}, {0x1A7F, 0x1A7F}, {0x1AA7, 0x1AA7}, {0x1AB0, 0x1ACE},
    {0x1B00, 0x1B03}, {0x1B34, 0x1B34}, {0x1B36, 0x1B3A}, {0x1B3C, 0x1B3C}, {0x1B42, 0x1B42}, {0x1B6B, 0x1B73},
    {0x1B80, 0x1B81}, {0x1BA2, 0x1BA5}, {0x1BA8, 0x1BA9}, {0x1BAB, 0x1BAD}, {0x1BE6, 0x1BE6}, {0x1BE8, 0x1BE9},
    {0x1BED, 0x1BED}, {0x1BEF, 0x1BF1}, {0x1C2C, 0x1C33}, {0x1C36, 0x1C37}, {0x1C78, 0x1C7D}, {0x1CD0, 0x1CD2},
    {0x1CD4, 0x1CE0}, {0x1CE2, 0x1CE8}, {0x1CED, 0x1CED}, {0x1CF4, 0x1CF4}, {0x1CF8, 0x1CF9}, {0x1D2C, 0x1D6A},
    {0x1D78, 0x1D78}, {0x1D9B, 0x1DFF}, {0x1FBD, 0x1FBD}, {0x1FBF, 0x1FC1}, {0x1FCD, 0x1FCF}, {0x1FDD, 0x1FDF},
    {0x1FED, 0x1FEF}, {0x1FFD, 0x1FFE}, {0x200B, 0x200F}, {0x2018, 0x2019}, {0x2024, 0x2024}, {0x2027, 0x2027},
    {0x202A, 0x202E}, {0x2060, 0x2064}, {0x2066, 0x206F}, {0x2071, 0x2071}, {0x207F, 0x207F}, {0x2090, 0x209C},
    {0x20D0, 0x20F0}, {0x2C7C, 0x2C7D}, {0x2CEF, 0x2CF1}, {0x2D6F, 0x2D6F}, {0x2D7F, 0x2D7F}, {0x2DE0, 0x2DFF},
    {0x2E2F, 0x2E2F}, {0x3005, 0x3005}, {0x302A, 0x302D}, {0x3031, 0x3035}, {0x303B, 0x303B}, {0x3099, 0x309E},
    {0x30FC, 0x30FE}, {0xA015, 0xA015}, {0xA4F8, 0xA4FD}, {0xA60C, 0xA60C}, {0xA66F, 0xA672}, {0xA674, 0xA67D},
    {0xA67F, 0xA67F}, {0xA69C, 0xA69F}, {0xA6F0, 0xA6F1}, {0xA700, 0xA721}, {0xA770, 0xA770}, {0xA788, 0xA78A},
    {0xA7F2, 0xA7F4}, {0xA7F8, 0xA7F9}, {0xA802, 0xA802}, {0xA806, 0xA806}, {0xA80B, 0xA80B}, {0xA825, 0xA826},
    {0xA82C, 0xA82C}, {0xA8C4, 0xA8C5}, {0xA8E0, 0xA8F1}, {0xA8FF, 0xA8FF}, {0xA926, 0xA92D}, {0xA947, 0xA951},
    {0xA980, 0xA982}, {0xA9B3, 0xA9B3}, {0xA9B6, 0xA9B9}, {0xA9BC, 0xA9BD}, {0xA9CF, 0xA9CF}, {0xA9E5, 0xA9E6},
    {0xAA29, 0xAA2E}, {0xAA31, 0xAA32}, {0xAA35, 0xAA36}, {0xAA43, 0xAA43}, {0xAA4C, 0xAA4C}, {0xAA70, 0xAA70},
    {0xAA7C, 0xAA7C}, {0xAAB0, 0xAAB0}, {0xAAB2, 0xAAB4}, {0xAAB7, 0xAAB8}, {0xAABE, 0xAABF}, {0xAAC1, 0xAAC1},
    {0xAADD, 0xAADD}, {0xAAEC, 0xAAED}, {0xAAF3, 0xAAF4}, {0xAAF6, 0xAAF6}, {0xAB5B, 0xAB5F}, {0xAB69, 0xAB6B},
    {0xABE5, 0xABE5}, {0xABE8, 0xABE8}, {0xABED, 0xABED}, {0xFB1E, 0xFB1E}, {0xFBB2, 0xFBC2}, {0xFE00, 0xFE0F},
    {0xFE13, 0xFE13}, {0xFE20, 0xFE2F}, {0xFE52, 0xFE52}, {0xFE55, 0xFE55}, {0xFEFF, 0xFEFF}, {0xFF07, 0xFF07},
    {0xFF0E, 0xFF0E}, {0xFF1A, 0xFF1A}, {0xFF3E, 0xFF3E}, {0xFF40, 0xFF40}, {0xFF70, 0xFF70}, {0xFF9E, 0xFF9F},
    {0xFFE3, 0xFFE3}, {0xFFF9, 0xFFFB}, {0x101FD, 0x101FD}, {0x102E0, 0x102E0}, {0x10376, 0x1037A}, {0x10780, 0x10785},
    {0x10787, 0x107B0}, {0x107B2, 0x107BA}, {0x10A01, 0x10A03}, {0x10A05, 0x10A06}, {0x10A0C, 0x10A0F},
    {0x10A38, 0x10A3A}, {0x10A3F, 0x10A3F}, {0x10AE5, 0x10AE6}, {0x10D24, 0x10D27}, {0x10EAB, 0x10EAC},
    {0x10EFD, 0x10EFF}, {0x10F46, 0x10F50}, {0x10F82, 0x10F85}, {0x11001, 0x11001}, {0x11038, 0x11046},
    {0x11070, 0x11070}, {0x11073, 0x11074}, {0x1107F, 0x11081}, {0x110B3, 0x110B6}, {0x110B9, 0x110BA},
    {0x110BD, 0x110BD}, {0x110C2, 0x110C2}, {0x110CD, 0x110CD}, {0x11100, 0x11102}, {0x11127, 0x1112B},
    {0x1112D, 0x11134}, {0x11173, 0x11173}, {0x11180, 0x11181}, {0x111B6, 0x111BE}, {0x111C9, 0x111CC},
    {0x111CF, 0x111CF}, {0x1122F, 0x11231}, {0x11234, 0x11234}, {0x11236, 0x11237}, {0x1123E, 0x1123E},
    {0x11241, 0x11241}, {0x112DF, 0x112DF}, {0x112E3, 0x112EA}, {0x11300, 0x11301}, {0x1133B, 0x1133C},
    {0x11340, 0x11340}, {0x11366, 0x1136C}, {0x11370, 0x11374}, {0x11438, 0x1143F}, {0x11442, 0x11444},
    {0x11446, 0x11446}, {0x1145E, 0x1145E}, {0x114B3, 0x114B8}, {0x114BA, 0x114BA}, {0x114BF, 0x114C0},
    {0x114C2, 0x114C3}, {0x115B2, 0x115B5}, {0x115BC, 0x115BD}, {0x115BF, 0x115C0}, {0x115DC, 0x115DD},
    {0x11633, 0x1163A}, {0x1163D, 0x1163D}, {0x1163F, 0x11640}, {0x116AB, 0x116AB}, {0x116AD, 0x116AD},
    {0x116B0, 0x116B5}, {0x116B7, 0x116B7}, {0x1171D, 0x1171F}, {0x11722, 0x11725}, {0x11727, 0x1172B},
    {0x1182F, 0x11837}, {0x11839, 0x1183A}, {0x1193B, 0x1193C}, {0x1193E, 0x1193E}, {0x11943, 0x11943},
    {0x119D4, 0x119D7}, {0x119DA, 0x119DB}, {0x119E0, 0x119E0}, {0x11A01, 0x11A0A}, {0x11A33, 0x11A38},
    {0x11A3B, 0x11A3E}, {0x11A47, 0x11A47}, {0x11A51, 0x11A56}, {0x11A59, 0x11A5B}, {0x11A8A, 0x11A96},
    {0x11A98, 0x11A99}, {0x11C30, 0x11C36}, {0x11C38, 0x11C3D}, {0x11C3F, 0x11C3F}, {0x11C92, 0x11CA7},
    {0x11CAA, 0x11CB0}, {0x11CB2, 0x11CB3}, {0x11CB5, 0x11CB6}, {0x11D31, 0x11D36}, {0x11D3A, 0x11D3A},
    {0x11D3C, 0x11D3D}, {0x11D3F, 0x11D45}, {0x11D47, 0x11D47}, {0x11D90, 0x11D91}, {0x11D95, 0x11D95},
    {0x11D97, 0x11D97}, {0x11EF3, 0x11EF4}, {0x11F00, 0x11F01}, {0x11F36, 0x11F3A}, {0x11F40, 0x11F40},
    {0x11F42, 0x11F42}, {0x13430, 0x13440}, {0x13447, 0x13455}, {0x16AF0, 0x16AF4}, {0x16B30, 0x16B36},
    {0x16B40, 0x16B43}, {0x16F4F, 0x16F4F}, {0x16F8F, 0x16F9F}, {0x16FE0, 0x16FE1}, {0x16FE3, 0x16FE4},
    {0x1AFF0, 0x1AFF3}, {0x1AFF5, 0x1AFFB}, {0x1AFFD, 0x1AFFE}, {0x1BC9D, 0x1BC9E}, {0x1BCA0, 0x1BCA3},
    {0x1CF00, 0x1CF2D}, {0x1CF30, 0x1CF46}, {0x1D167, 0x1D169}, {0x1D173, 0x1D182}, {0x1D185, 0x1D18B},
    {0x1D1AA, 0x1D1AD}, {0x1D242, 0x1D244}, {0x1DA00, 0x1DA36}, {0x1DA3B, 0x1DA6C}, {0x1DA75, 0x1DA75},
    {0x1DA84, 0x1DA84}, {0x1DA9B, 0x1DA9F}, {0x1DAA1, 0x1DAAF}, {0x1E000, 0x1E006}, {0x1E008, 0x1E018},
    {0x1E01B, 0x1E021}, {0x1E023, 0x1E024}, {0x1E026, 0x1E02A}, {0x1E030, 0x1E06D}, {0x1E08F, 0x1E08F},
    {0x1E130, 0x1E13D}, {0x1E2AE, 0x1E2AE}, {0x1E2EC, 0x1E2EF}, {0x1E4EB, 0x1E4EF}, {0x1E8D0, 0x1E8D6},
    {0x1E944, 0x1E94B}, {0x1F3FB, 0x1F3FF}, {0xE0001, 0xE0001}, {0xE0020, 0xE007F}, {0xE0100, 0xE01EF},
};
// ---- End of the letter tables ----

// The character at `*i`, which moves on to the next one.
GIJK_FN uint32_t gijk_next_character(GijkStr s, size_t *i) {
    const unsigned char *c = (const unsigned char *)s.data + *i;
    const size_t length = c[0] < 0x80 ? 1 : c[0] < 0xE0 ? 2 : c[0] < 0xF0 ? 3 : 4;
    *i += length;
    uint32_t out = length == 1 ? c[0] : c[0] & (0x7Fu >> length);
    for (size_t k = 1; k < length; ++k) out = out << 6 | (c[k] & 0x3Fu);
    return out;
}
GIJK_FN void gijk_push_character(GijkString *to, uint32_t c, const char *file, uint32_t line) {
    char out[4];
    const size_t length = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (size_t k = length; k-- > 1; c >>= 6) out[k] = (char)(0x80 | (c & 0x3F));
    static const unsigned char kFirst[] = {0, 0, 0xC0, 0xE0, 0xF0};
    out[0] = (char)(kFirst[length] | c);
    gijk_string_push(to, (GijkStr){out, length}, file, line);
}
GIJK_FN bool gijk_in_ranges(uint32_t c, const uint32_t (*ranges)[2], size_t count) {
    size_t low = 0;
    while (low < count) { // the first range that ends at c or later
        const size_t middle = low + (count - low) / 2;
        if (ranges[middle][1] < c) low = middle + 1;
        else count = middle;
    }
    return ranges[low][0] <= c && c <= ranges[low][1];
}
GIJK_FN uint32_t gijk_other_letter(uint32_t c, const GijkLetters *letters, size_t count) {
    size_t low = 0;
    while (low < count) {
        const size_t middle = low + (count - low) / 2;
        if (letters[middle].last < c) low = middle + 1;
        else count = middle;
    }
    const GijkLetters l = letters[low];
    return l.first <= c && c <= l.last && (c - l.first) % (uint32_t)l.step == 0 ? c + (uint32_t)l.distance : c;
}
#define GIJK_COUNT(array) (sizeof(array) / sizeof *(array))
// Does a letter stand next to `i`, before or after it, when marks and points between them do not count?
GIJK_FN bool gijk_letter_beside(GijkStr s, size_t i, bool before) {
    while (before ? i > 0 : i < s.len) {
        size_t at = i;
        if (before)
            do --at;
            while (((unsigned char)s.data[at] & 0xC0) == 0x80);
        i = at;
        const uint32_t c = gijk_next_character(s, &at);
        if (!before) i = at;
        const bool through = c < 0x80 ? c == '\'' || c == '.' || c == ':' || c == '^' || c == '`' : gijk_in_ranges(c, gijk_looked_through, GIJK_COUNT(gijk_looked_through) - 1);
        if (!through) return c < 0x80 ? (c | 0x20) >= 'a' && (c | 0x20) <= 'z' : gijk_in_ranges(c, gijk_cased, GIJK_COUNT(gijk_cased) - 1);
    }
    return false;
}
// Large or small letters, the same for every language of the system.
GIJK_FN GijkString gijk_str_letters(GijkStr s, bool upper, const char *file, uint32_t line) {
    GijkString out = gijk_string_with_capacity(s.len, nullptr, file, line);
    const char first = upper ? 'a' : 'A', last = upper ? 'z' : 'Z';
    for (size_t i = 0; i < s.len;) {
        size_t end = i;
        while (end < s.len && (unsigned char)s.data[end] < 0x80) ++end;
        const size_t from = out.len;
        gijk_string_push(&out, (GijkStr){s.data + i, end - i}, file, line);
        for (size_t k = from; k < out.len; ++k)
            if (out.data[k] >= first && out.data[k] <= last) out.data[k] ^= 0x20;
        i = end;
        if (i == s.len) break;
        const size_t here = i;
        const uint32_t c = gijk_next_character(s, &i);
        if (upper) {
            const uint32_t *more = nullptr;
            for (size_t k = 0; k < GIJK_COUNT(gijk_upper_more) && more == nullptr && gijk_upper_more[k][0] <= c; ++k)
                if (gijk_upper_more[k][0] == c) more = gijk_upper_more[k];
            if (more == nullptr) gijk_push_character(&out, gijk_other_letter(c, gijk_upper_letters, GIJK_COUNT(gijk_upper_letters) - 1), file, line);
            else
                for (size_t k = 1; k < 4 && more[k] != 0; ++k) gijk_push_character(&out, more[k], file, line);
        } else if (c == 0x3A3 && gijk_letter_beside(s, here, true) && !gijk_letter_beside(s, i, false)) {
            gijk_push_character(&out, 0x3C2, file, line); // a Greek word ends with another form of s
        } else {
            gijk_push_character(&out, c == 0x130 ? 'i' : gijk_other_letter(c, gijk_lower_letters, GIJK_COUNT(gijk_lower_letters) - 1), file, line);
            if (c == 0x130) gijk_push_character(&out, 0x307, file, line);
        }
    }
    return out;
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
// The value of a set, which has only keys.
typedef struct GijkNothing {
} GijkNothing;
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

// ---- Numbers from texts ----

// Gives 0, or why it failed: 1 not a number, 2 it does not fit. `most` is the largest number of the type, and `least` how
// far it goes below 0. A negative number comes as its bits.
GIJK_FN int gijk_parse_whole(GijkStr s, uint64_t most, uint64_t least, uint64_t *out) {
    const bool negative = s.len > 0 && s.data[0] == '-';
    const uint64_t limit = negative ? least : most;
    size_t i = negative || (s.len > 0 && s.data[0] == '+');
    if (i == s.len) return 1;
    uint64_t n = 0;
    bool fits = true;
    for (; i < s.len; ++i) {
        const unsigned digit = (unsigned)(unsigned char)s.data[i] - '0';
        if (digit > 9) return 1;
        fits = fits && n <= limit / 10 && digit <= limit - n * 10;
        if (fits) n = n * 10 + digit;
    }
    *out = negative ? 0 - n : n;
    return fits ? 0 : 2;
}

#if __STDC_HOSTED__
// The same for floats. strtod does the rounding. It gets the number without a ".", because its "." is another character
// in some languages, and with at most 768 digits, because the C library of Windows forgets the others.
GIJK_FN int gijk_parse_float(GijkStr s, bool single, double *out) {
    enum { MOST = 768 };
    char text[MOST + 40];
    size_t count = 0, i = 0;
    if (s.len > 0 && (s.data[0] == '-' || s.data[0] == '+')) {
        i = 1;
        if (s.data[0] == '-') text[count++] = '-';
    }
    const size_t first = count;
    int64_t power = 0, shift = 0;
    bool any = false, point = false, more = false;
    for (; i < s.len; ++i) {
        const char c = s.data[i];
        if (c == '.' && !point) {
            point = true;
            continue;
        }
        if (c < '0' || c > '9') break;
        any = true;
        if (point) --shift;
        if (count == first && c == '0') continue;
        if (count - first < MOST) {
            text[count++] = c;
        } else {
            more = more || c != '0';
            ++shift;
        }
    }
    if (!any) return 1;
    if (i < s.len) {
        if (s.data[i] != 'e' && s.data[i] != 'E') return 1;
        ++i;
        const bool down = i < s.len && s.data[i] == '-';
        if (i < s.len && (s.data[i] == '-' || s.data[i] == '+')) ++i;
        if (i == s.len) return 1;
        for (; i < s.len; ++i) {
            if (s.data[i] < '0' || s.data[i] > '9') return 1;
            if (power < 1000000000000000000 / 10) power = power * 10 + (s.data[i] - '0');
        }
        if (down) power = -power;
    }
    if (count == first) {
        text[count++] = '0';
        power = shift = 0;
    }
    // Rounding only asks on which side of the middle between two floats a number is. No middle has more than 768 digits,
    // and as the last one it has a 0 or a 5 there. So when something comes after these, one more puts it on the right side.
    if (more && (text[count - 1] == '0' || text[count - 1] == '5')) ++text[count - 1];
    power += shift;
    if (power > 100000) power = 100000;
    if (power < -100000) power = -100000;
    snprintf(text + count, sizeof text - count, "e%d", (int)power);
    *out = single ? (double)strtof(text, nullptr) : strtod(text, nullptr);
    return *out > (single ? FLT_MAX : DBL_MAX) || *out < (single ? -FLT_MAX : -DBL_MAX) ? 2 : 0;
}

#endif

// What an error says about a text that is no number. A long text is cut, because it is a message for people.
GIJK_FN void gijk_show_not_a_number(GijkString *to, GijkStr text, const char *why, const char *file, uint32_t line) {
    size_t end = text.len;
    if (end > 60) {
        end = 60;
        while (!gijk_starts_character(text, end)) --end;
    }
    gijk_show_quoted(to, (GijkStr){text.data, end}, file, line);
    if (end < text.len) gijk_show_str(to, GIJK_STR("..."), file, line);
    gijk_show_str(to, (GijkStr){why, __builtin_strlen(why)}, file, line);
}
GIJK_FN void gijk_show_not_number(GijkString *to, GijkStr text, const char *file, uint32_t line) {
#if __STDC_HOSTED__
    double x = 0;
    const bool fraction = gijk_parse_float(text, false, &x) != 1; // so somebody asked for a whole number
#else
    const bool fraction = false;
#endif
    gijk_show_not_a_number(to, text, fraction ? " is not a whole number" : " is not a number", file, line);
}
GIJK_FN void gijk_show_too_large(GijkString *to, GijkStr text, const char *file, uint32_t line) {
    gijk_show_not_a_number(to, text, text.len > 0 && text.data[0] == '-' ? " is too small for its type" : " is too large for its type", file, line);
}

#if __STDC_HOSTED__
// printf writes the "." of the language of the system when a C program asked for that. Gijk always writes ".".
GIJK_FN size_t gijk_own_point(char *text, size_t len) {
    size_t out = 0;
    for (size_t i = 0; i < len; ++i) {
        const char c = text[i];
        const bool known = (c >= '0' && c <= '9') || c == '-' || c == '+' || c == 'e';
        if (known) text[out++] = c;
        else if (out == 0 || text[out - 1] != '.') text[out++] = '.'; // it can have several bytes
    }
    return out;
}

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
    len = (int)gijk_own_point(text, (size_t)len);
    bool plain = true;
    for (int i = 0; i < len; ++i) plain = plain && text[i] != '.' && text[i] != 'e';
    if (plain) {
        text[len++] = '.';
        text[len++] = '0';
    }
    gijk_show_str(to, (GijkStr){text, (size_t)len}, file, line);
}
// ---- std.test ----

[[noreturn]] GIJK_COLD void gijk_check_failed(GijkString *text, const char *file, uint32_t line) {
    gijk_string_push(text, (GijkStr){"", 1}, file, line); // the zero byte for C
    gijk_trap(text->data, file, line);
}
GIJK_FN void gijk_check_true(bool x, GijkStr code, const char *file, uint32_t line) {
    if (x) return;
    GijkString text = gijk_string_new(nullptr);
    gijk_string_push(&text, GIJK_STR("this is not true: "), file, line);
    gijk_string_push(&text, code, file, line);
    gijk_check_failed(&text, file, line);
}
// A long text is cut to what is around `place`, where the two texts start to differ.
GIJK_COLD void gijk_show_near(GijkString *to, GijkStr s, size_t place, const char *file, uint32_t line) {
    size_t from = 0, end = s.len;
    if (s.len > 200) {
        from = place > 60 ? place - 60 : 0;
        end = s.len - from > 200 ? from + 200 : s.len;
        while (!gijk_starts_character(s, from)) --from;
        while (!gijk_starts_character(s, end)) --end;
    }
    if (from > 0) gijk_string_push(to, GIJK_STR("... "), file, line);
    gijk_show_quoted(to, (GijkStr){s.data == nullptr ? nullptr : s.data + from, end - from}, file, line);
    if (end < s.len) gijk_string_push(to, GIJK_STR(" ..."), file, line);
}
GIJK_FN void gijk_check_text(GijkStr got, GijkStr want, const char *file, uint32_t line) {
    if (gijk_str_equal(got, want)) return;
    size_t place = 0;
    while (place < got.len && place < want.len && got.data[place] == want.data[place]) ++place;
    GijkString text = gijk_string_new(nullptr);
    gijk_string_push(&text, GIJK_STR("the texts are not equal\n  got:      "), file, line);
    gijk_show_near(&text, got, place, file, line);
    gijk_string_push(&text, GIJK_STR("\n  expected: "), file, line);
    gijk_show_near(&text, want, place, file, line);
    gijk_check_failed(&text, file, line);
}
GIJK_FN void gijk_check_near(double got, double want, double distance, bool single, const char *file, uint32_t line) {
    if (got == want || (got - want <= distance && want - got <= distance)) return;
    GijkString text = gijk_string_new(nullptr);
    gijk_string_push(&text, GIJK_STR("the numbers are too far apart\n  got:      "), file, line);
    gijk_show_float(&text, got, single, file, line);
    gijk_string_push(&text, GIJK_STR("\n  expected: "), file, line);
    gijk_show_float(&text, want, single, file, line);
    gijk_string_push(&text, GIJK_STR(", at most "), file, line);
    gijk_show_float(&text, distance, single, file, line);
    gijk_string_push(&text, GIJK_STR(" away"), file, line);
    gijk_check_failed(&text, file, line);
}

GIJK_FN void gijk_show_f64(GijkString *to, double x, const char *file, uint32_t line) { gijk_show_float(to, x, false, file, line); }
GIJK_FN void gijk_show_f32(GijkString *to, float x, const char *file, uint32_t line) { gijk_show_float(to, x, true, file, line); }

// `digits` digits after the ".", rounded as in C: the exact number to the nearest one, and halves to the even digit.
GIJK_FN GijkString gijk_fixed(double x, size_t digits, const char *file, uint32_t line) {
    GijkString out = gijk_string_new(nullptr);
    if (x != x || x > DBL_MAX || x < -DBL_MAX) {
        gijk_show_float(&out, x, false, file, line);
        return out;
    }
    char text[1500]; // 309 digits before the ".", and no float has more than 1074 after it
    const size_t exact = digits < 1100 ? digits : 1100;
    gijk_string_push(&out, (GijkStr){text, gijk_own_point(text, (size_t)snprintf(text, sizeof text, "%.*f", (int)exact, x))}, file, line);
    if (digits > exact && !gijk_string_try_reserve(&out, out.len + (digits - exact))) gijk_trap_memory(file, line);
    for (size_t i = exact; i < digits; ++i) out.data[out.len++] = '0';
    return out;
}

// ---- Texts of the system ----

// Adds bytes that may not be UTF-8. Every part that is not becomes one replacement character.
GIJK_FN void gijk_push_any(GijkString *to, GijkStr s, const char *file, uint32_t line) {
    while (s.len > 0) {
        size_t fine = 0;
        while (fine < s.len && (unsigned char)s.data[fine] < 0x80) ++fine;
        size_t part = 0;
        for (size_t k = 2; k <= 4 && fine < s.len && k <= s.len - fine && part == 0; ++k)
            if (gijk_is_utf8((GijkStr){s.data + fine, k})) part = k;
        gijk_string_push(to, (GijkStr){s.data, fine + part}, file, line);
        s = gijk_str_from(s, fine + part);
        if (part > 0 || s.len == 0) continue;
        gijk_string_push(to, GIJK_STR("\xEF\xBF\xBD"), file, line);
        do s = gijk_str_from(s, 1);
        while (s.len > 0 && ((unsigned char)s.data[0] & 0xC0) == 0x80);
    }
}

#ifdef _WIN32
// The name of a file for Windows, which wants UTF-16. The caller frees it. Null when it cannot be a name.
GIJK_FN wchar_t *gijk_wide_path(GijkStr path) {
    if (path.len == 0 || path.len > 100000 || gijk_str_contains(path, (GijkStr){"", 1})) return nullptr;
    wchar_t *out = malloc((path.len + 1) * sizeof *out);
    if (out == nullptr) return nullptr;
    out[MultiByteToWideChar(65001, 0, path.data, (int)path.len, out, (int)path.len)] = 0;
    return out;
}
// Adds UTF-16. Half a character becomes a replacement character.
GIJK_FN void gijk_push_wide(GijkString *to, const wchar_t *text, size_t len, const char *file, uint32_t line) {
    while (len > 0) {
        size_t part = len < 100000 ? len : 100000;
        if (part < len && (text[part - 1] & 0xFC00) == 0xD800) --part;
        if (!gijk_string_try_reserve(to, to->len + part * 3)) gijk_trap_memory(file, line);
        to->len += (size_t)WideCharToMultiByte(65001, 0, text, (int)part, to->data + to->len, (int)(part * 3), nullptr, nullptr);
        text += part;
        len -= part;
    }
}
#endif

// ---- Input ----

#ifdef _WIN32
// A line that somebody types in a console window. Only this way every language works.
GIJK_FN int64_t gijk_read_console(void *console, GijkString *out, const char *file, uint32_t line) {
    size_t len = 0, room = 0;
    wchar_t *text = nullptr;
    int64_t why = 0;
    while (len == 0 || text[len - 1] != '\n') {
        if (room - len < 1024) {
            wchar_t *more = room > SIZE_MAX / 8 ? nullptr : realloc(text, (room * 2 + 2048) * sizeof *text);
            if (more == nullptr) {
                why = 3;
                break;
            }
            text = more;
            room = room * 2 + 2048;
        }
        unsigned long got = 0;
        if (ReadConsoleW(console, text + len, 1024, &got, nullptr) == 0) why = 3;
        if (got == 0) break;
        len += got;
    }
    if (why == 0 && (len == 0 || text[0] == 0x1A)) why = 1; // Ctrl and Z
    if (why == 0) {
        if (text[len - 1] == '\n') --len;
        if (len > 0 && text[len - 1] == '\r') --len;
        gijk_push_wide(out, text, len, file, line);
    }
    free(text);
    return why;
}
#endif

// The next line of the input, without its end. Gives 0, or 1 at the end, 2 when the line is not UTF-8, 3 when reading failed.
// It uses the stdin of C, which reads in blocks, so a C program that calls Gijk code loses no input.
GIJK_FN int64_t gijk_read_line(GijkString *out, const char *file, uint32_t line) {
#ifdef _WIN32
    unsigned long mode = 0;
    void *console = (void *)_get_osfhandle(_fileno(stdin));
    if (GetConsoleMode(console, &mode) != 0) {
        fflush(stdout);
        return gijk_read_console(console, out, file, line);
    }
#define GIJK_GETC() _getc_nolock(stdin)
    _lock_file(stdin);
#elif defined(__linux__) || defined(__APPLE__)
#define GIJK_GETC() getc_unlocked(stdin)
    flockfile(stdin);
#else
#define GIJK_GETC() getc(stdin)
#endif
    int64_t why = 0;
    int c = 0;
    for (;;) {
        errno = 0;
        while ((c = GIJK_GETC()) != EOF && c != '\n') {
            if (out->len == out->capacity && !gijk_string_try_reserve(out, out->len + 1)) break;
            out->data[out->len++] = (char)c;
        }
        if (c != EOF || !ferror(stdin) || errno != EINTR) break;
        clearerr(stdin); // a signal came
    }
    if (c == EOF) why = ferror(stdin) ? 3 : out->len == 0 ? 1 : 0;
    else if (c != '\n') why = 3; // the line does not fit in memory
#undef GIJK_GETC
#ifdef _WIN32
    _unlock_file(stdin);
#elif defined(__linux__) || defined(__APPLE__)
    funlockfile(stdin);
#endif
    (void)file;
    (void)line;
    if (why != 0) return why;
    if (c == '\n' && out->len > 0 && out->data[out->len - 1] == '\r') --out->len;
    return gijk_is_utf8(gijk_as_str(out)) ? 0 : 2;
}
GIJK_FN void gijk_show_question(GijkStr question, const char *file, uint32_t line) {
    gijk_show_str(nullptr, question, file, line);
    fflush(stdout);
}

// The words after the name of the program. A library has none.
GIJK_SHARED struct {
    int count;
    void *words; // char ** or wchar_t **
} gijk_arguments = {0, nullptr};

GIJK_FN size_t gijk_argument_count(const char *, uint32_t) { return gijk_arguments.count > 1 ? (size_t)gijk_arguments.count - 1 : 0; }
GIJK_FN void gijk_argument(size_t i, GijkString *out, const char *file, uint32_t line) {
#ifdef _WIN32
    const wchar_t *word = ((wchar_t **)gijk_arguments.words)[i + 1];
    gijk_push_wide(out, word, wcslen(word), file, line);
#else
    const char *word = ((char **)gijk_arguments.words)[i + 1];
    gijk_push_any(out, (GijkStr){word, strlen(word)}, file, line);
#endif
}

// ---- Time ----

GIJK_FN int64_t gijk_unix_time(const char *, uint32_t) { return (int64_t)time(nullptr); }

// Seconds since some moment, on a clock that nobody sets.
GIJK_FN double gijk_seconds(const char *, uint32_t) {
#ifdef _WIN32
    int64_t now = 0, second = 1;
    QueryPerformanceCounter((union _LARGE_INTEGER *)&now);
    QueryPerformanceFrequency((union _LARGE_INTEGER *)&second);
    return (double)now / (double)second;
#elif defined(CLOCK_MONOTONIC)
    struct timespec now = {0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1e9;
#else
    return (double)clock() / CLOCKS_PER_SEC;
#endif
}
// Waits at least so long. A negative time and nan are no time at all.
GIJK_FN void gijk_sleep(double seconds, const char *file, uint32_t line) {
    const double end = gijk_seconds(file, line) + seconds;
    for (double left = seconds; left > 0; left = end - gijk_seconds(file, line)) {
        const double part = left < 1000 ? left : 1000;
#ifdef _WIN32
        Sleep((unsigned long)(part * 1000) + 1);
#elif defined(__linux__) || defined(__APPLE__)
        const struct timespec wait = {(time_t)part, (long)((part - (double)(time_t)part) * 1e9)};
        nanosleep(&wait, nullptr);
#else
        (void)part;
#endif
    }
}
GIJK_FN void gijk_show_date(GijkString *to, const int64_t parts[6], const char *file, uint32_t line) {
    static const char kAfter[6][5] = {"-", "-", " ", ":", ":", " UTC"};
    for (int i = 0; i < 6; ++i) {
        if (parts[i] >= 0 && parts[i] < 10) gijk_show_str(to, GIJK_STR("0"), file, line);
        gijk_show_i64(to, parts[i], file, line);
        gijk_show_str(to, (GijkStr){kAfter[i], __builtin_strlen(kAfter[i])}, file, line);
    }
}

// ---- Random numbers ----

// SplitMix64. Good for games and samples, not for secrets.
GIJK_FN uint64_t gijk_random_next(int64_t *state) {
    uint64_t z = (uint64_t)*state + 0x9E3779B97F4A7C15;
    *state = (int64_t)z;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EB;
    return z ^ (z >> 31);
}
// Where a new row of random numbers starts. Every thread has its own, which begins at a random value of the system.
GIJK_FN int64_t gijk_random_start(const char *, uint32_t) {
    [[maybe_unused]] static _Thread_local int64_t state = 0;
    [[maybe_unused]] static _Thread_local bool ready = false;
    if (!ready) {
        uint64_t bits[2] = {0, 0};
        if (!gijk_system_random(bits)) bits[0] = (uint64_t)time(nullptr) ^ (uint64_t)(uintptr_t)&state; // the best that is left
        state = (int64_t)(bits[0] ^ bits[1]);
        ready = true;
    }
    return (int64_t)gijk_random_next(&state);
}
// Every number from a to b is as likely as the others: the few values at the top that would repeat some of them are not used.
GIJK_FN int64_t gijk_random_between(int64_t *state, int64_t a, int64_t b, const char *, uint32_t) {
    const uint64_t low = (uint64_t)(a < b ? a : b), high = (uint64_t)(a < b ? b : a), count = high - low + 1;
    uint64_t n = gijk_random_next(state);
    if (count == 0) return (int64_t)(low + n); // all of them
    const uint64_t extra = (0 - count) % count; // 2 to the power of 64, modulo count
    while (n > UINT64_MAX - extra) n = gijk_random_next(state);
    return (int64_t)(low + n % count);
}
GIJK_FN double gijk_random_float(int64_t *state, const char *, uint32_t) { return (double)(gijk_random_next(state) >> 11) * 0x1p-53; }

// ---- Files ----

// Every function gives 0, or why it failed: 1 not found, 2 not allowed, 3 not UTF-8 text, 4 anything else, 5 a folder
// with something in it, 6 no room on the disk.
GIJK_FN int64_t gijk_why_file(int why) {
    switch (why) {
    case 0: return 0;
    case ENOENT: case ENOTDIR: return 1;
    case EACCES: case EPERM: case EROFS: return 2;
    case ENOTEMPTY: return 5;
    case ENOSPC: return 6;
#ifdef EDQUOT
    case EDQUOT: return 6;
#endif
#if EEXIST != ENOTEMPTY
    case EEXIST: return 5; // some systems say this for a folder that is not empty
#endif
    default: return 4;
    }
}

// The name of a file for C. Null when it cannot be a name: an empty one, or one with a zero byte, which would end it early.
#ifdef _WIN32
typedef wchar_t GijkPathLetter;
GIJK_FN wchar_t *gijk_path(GijkStr path) { return gijk_wide_path(path); }
#else
typedef char GijkPathLetter;
GIJK_FN char *gijk_path(GijkStr path) {
    if (path.len == 0 || gijk_str_contains(path, (GijkStr){"", 1})) return nullptr;
    char *out = malloc(path.len + 1);
    if (out == nullptr) return nullptr;
    memcpy(out, path.data, path.len);
    out[path.len] = 0;
    return out;
}
#endif

// 0 nothing, 1 a file or anything else, 2 a folder, 3 a link to a folder
GIJK_FN int gijk_kind_of_path(const GijkPathLetter *name) {
#ifdef _WIN32
    const unsigned long about = GetFileAttributesW(name);
    if (about == 0xFFFFFFFF) return 0;
    return (about & 0x10) == 0 ? 1 : (about & 0x400) == 0 ? 2 : 3;
#else
    struct stat about, target;
    if (lstat(name, &about) != 0) return 0;
    if (S_ISLNK(about.st_mode)) return stat(name, &target) == 0 && S_ISDIR(target.st_mode) ? 3 : 1;
    return S_ISDIR(about.st_mode) ? 2 : 1;
#endif
}

// Writes a file, or adds to its end.
GIJK_FN int64_t gijk_write_file(GijkStr path, GijkStr text, bool append, const char *, uint32_t) {
    GijkPathLetter *name = gijk_path(path);
    if (name == nullptr) return 1;
    FILE *f = nullptr;
    errno = 0;
#ifdef _WIN32
    _wfopen_s(&f, name, append ? L"ab" : L"wb");
    if (f == nullptr && errno == EACCES && gijk_kind_of_path(name) >= 2) errno = EISDIR;
#else
    f = fopen(name, append ? "ab" : "wb");
#endif
    int why = f == nullptr ? errno : 0;
    free(name);
    if (f == nullptr) return why == 0 ? 4 : gijk_why_file(why);
    if (text.len > 0 && fwrite(text.data, 1, text.len, f) != text.len) why = errno == 0 ? EIO : errno;
    errno = 0;
    if (fclose(f) != 0 && why == 0) why = errno == 0 ? EIO : errno; // a full disk may show only now
    return gijk_why_file(why);
}
GIJK_FN bool gijk_path_exists(GijkStr path, const char *, uint32_t) {
    GijkPathLetter *name = gijk_path(path);
    if (name == nullptr) return false;
#ifdef _WIN32
    const bool there = GetFileAttributesW(name) != 0xFFFFFFFF;
#else
    struct stat about;
    const bool there = stat(name, &about) == 0;
#endif
    free(name);
    return there;
}
// Deletes a file, a link or an empty folder. Never what is in a folder, and never what a link leads to.
GIJK_FN int64_t gijk_remove_path(GijkStr path, const char *, uint32_t) {
    GijkPathLetter *name = gijk_path(path);
    if (name == nullptr) return 1;
    const int kind = gijk_kind_of_path(name);
    errno = 0;
#ifdef _WIN32
    const int result = kind >= 2 ? _wrmdir(name) : _wremove(name);
#else
    const int result = kind == 2 ? rmdir(name) : unlink(name);
#endif
    const int why = result == 0 ? 0 : errno == 0 ? EIO : errno;
    free(name);
    return gijk_why_file(why);
}
// Makes a folder and the ones above it. It is no mistake when they are there already.
GIJK_FN int64_t gijk_make_folder(GijkStr path, const char *, uint32_t) {
    GijkPathLetter *name = gijk_path(path);
    if (name == nullptr) return 1;
    int why = 0;
    for (size_t i = 1;; ++i) {
        const GijkPathLetter c = name[i - 1] == 0 ? 0 : name[i];
#ifdef _WIN32
        if (c != 0 && c != '/' && c != '\\') continue;
#else
        if (c != 0 && c != '/') continue;
#endif
        name[i] = 0;
        errno = 0;
#ifdef _WIN32
        const int result = _wmkdir(name);
#else
        const int result = mkdir(name, 0777);
#endif
        why = result == 0 ? 0 : errno;
        if (why != 0 && gijk_kind_of_path(name) >= 2) why = 0;
        if (why == EEXIST) why = ENOTDIR; // a file has this name
        if (c == 0) break;
        name[i] = c;
    }
    free(name);
    return why == ENOTDIR ? 4 : gijk_why_file(why);
}
// Adds the names in a folder, in any order. Each one has a letter before it, d for a folder and f for the others, l for a
// link to a folder, and a "/" after it, which no name can have.
GIJK_FN int64_t gijk_list_folder(GijkStr path, GijkString *out, const char *file, uint32_t line) {
#ifdef _WIN32
    if (path.len == 0) return 1;
    GijkString all = gijk_str_copy(path, nullptr, file, line);
    gijk_string_push(&all, GIJK_STR("/*"), file, line);
    wchar_t *name = gijk_path(gijk_as_str(&all));
    gijk_string_drop(&all);
    if (name == nullptr) return 1;
    struct _wfinddata64_t found;
    errno = 0;
    const intptr_t folder = _wfindfirst64(name, &found);
    const int why = errno;
    free(name);
    if (folder == -1) return why == 0 ? 4 : gijk_why_file(why == EINVAL ? ENOENT : why);
    do {
        if (wcscmp(found.name, L".") == 0 || wcscmp(found.name, L"..") == 0) continue;
        gijk_string_push(out, (found.attrib & 0x10) == 0 ? GIJK_STR("f") : (found.attrib & 0x400) == 0 ? GIJK_STR("d") : GIJK_STR("l"), file, line);
        gijk_push_wide(out, found.name, wcslen(found.name), file, line);
        gijk_string_push(out, GIJK_STR("/"), file, line);
    } while (_wfindnext64(folder, &found) == 0);
    _findclose(folder);
    return 0;
#else
    char *name = gijk_path(path);
    if (name == nullptr) return 1;
    errno = 0;
    DIR *folder = opendir(name);
    int why = errno;
    free(name);
    if (folder == nullptr) return gijk_why_file(why);
    for (;;) {
        errno = 0;
        const struct dirent *found = readdir(folder);
        why = errno;
        if (found == nullptr) break;
        if (strcmp(found->d_name, ".") == 0 || strcmp(found->d_name, "..") == 0) continue;
        struct stat about = {0}, target = {0};
        const bool known = fstatat(dirfd(folder), found->d_name, &about, AT_SYMLINK_NOFOLLOW) == 0;
        const bool link = known && S_ISLNK(about.st_mode) && fstatat(dirfd(folder), found->d_name, &target, 0) == 0 && S_ISDIR(target.st_mode);
        gijk_string_push(out, link ? GIJK_STR("l") : known && S_ISDIR(about.st_mode) ? GIJK_STR("d") : GIJK_STR("f"), file, line);
        gijk_push_any(out, (GijkStr){found->d_name, strlen(found->d_name)}, file, line);
        gijk_string_push(out, GIJK_STR("/"), file, line);
    }
    closedir(folder);
    return gijk_why_file(why);
#endif
}
// Does a name fit a pattern with * for any letters, ? for one, and [abc], [a-z] or [!abc] for one of some?
GIJK_FN bool gijk_name_fits(GijkStr pattern, GijkStr name, const char *, uint32_t) {
    size_t p = 0, n = 0, star = SIZE_MAX, after = 0;
    while (n < name.len) {
        size_t next_p = p, next_n = n;
        bool fits = false;
        if (p < pattern.len && pattern.data[p] == '*') {
            star = p++;
            after = n;
            continue;
        }
        if (p < pattern.len) {
            const uint32_t want = gijk_next_character(pattern, &next_p), have = gijk_next_character(name, &next_n);
            fits = want == have || want == '?';
            if (want == '[') {
                size_t i = next_p;
                const bool other = i < pattern.len && pattern.data[i] == '!';
                if (other) ++i;
                bool any = false, closed = false;
                for (const size_t start = i; i < pattern.len;) {
                    const uint32_t from = gijk_next_character(pattern, &i);
                    if (from == ']' && i - 1 > start) {
                        closed = true;
                        break;
                    }
                    uint32_t to = from;
                    if (i + 1 < pattern.len && pattern.data[i] == '-' && pattern.data[i + 1] != ']') {
                        ++i;
                        to = gijk_next_character(pattern, &i);
                    }
                    any = any || (from <= have && have <= to);
                }
                if (closed) {
                    fits = any != other;
                    next_p = i;
                }
            }
        }
        if (fits) {
            p = next_p;
            n = next_n;
        } else if (star != SIZE_MAX) { // the last * takes one more character
            p = star + 1;
            gijk_next_character(name, &after);
            n = after;
        } else {
            return false;
        }
    }
    while (p < pattern.len && pattern.data[p] == '*') ++p;
    return p == pattern.len;
}

// Adds a whole file to `out`. Gives 0, or why it failed: 1 not found, 2 not allowed, 3 not UTF-8 text, 4 anything else.
GIJK_FN int64_t gijk_read_file(GijkStr path, GijkString *out, const char *file, uint32_t line) {
    if (path.len == 0 || gijk_str_contains(path, (GijkStr){"", 1})) return 1; // a zero byte would end the name early
#ifdef _WIN32
    wchar_t *name = gijk_wide_path(path);
    if (name == nullptr) return 4;
    FILE *f = nullptr;
    errno = 0;
    _wfopen_s(&f, name, L"rb"); // _wfopen gives a warning there
    // For a folder, Windows says "not allowed". Other systems open it, and reading fails.
    struct _stat64 about;
    if (f == nullptr && errno == EACCES && _wstat64(name, &about) == 0 && (about.st_mode & _S_IFDIR) != 0) errno = EISDIR;
    const int why = errno;
    free(name);
#else
    GijkString name = gijk_string_with_capacity(path.len + 1, nullptr, file, line);
    gijk_string_push(&name, path, file, line);
    name.data[path.len] = '\0';
    errno = 0;
    FILE *f = fopen(name.data, "rb");
    const int why = errno;
    gijk_string_drop(&name);
#endif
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

#ifdef _WIN32
// Splits the command line as every program there does. `main` only gets letters of one language.
GIJK_FN void gijk_read_arguments(void) {
    const wchar_t *from = GetCommandLineW();
    const size_t len = wcslen(from);
    wchar_t **words = malloc((len / 2 + 2) * sizeof *words + (len + 1) * sizeof(wchar_t)), *to = (wchar_t *)(words + len / 2 + 2);
    if (words == nullptr) return;
    int count = 0;
    while (*from != 0) {
        words[count] = to;
        bool quoted = false;
        for (; *from != 0 && (quoted || (*from != ' ' && *from != '\t')); ++from) {
            size_t slashes = 0;
            while (count > 0 && from[slashes] == '\\') ++slashes; // the name of the program has no such rules
            if (slashes > 0) {
                const bool quote = from[slashes] == '"';
                for (size_t i = 0; i < (quote ? slashes / 2 : slashes); ++i) *to++ = '\\';
                from += slashes;
                if (quote && slashes % 2 == 1) *to++ = '"';
                else --from;
            } else if (*from != '"') {
                *to++ = *from;
            } else if (quoted && count > 0 && from[1] == '"') {
                *to++ = *from++;
            } else {
                quoted = !quoted;
            }
        }
        *to++ = 0;
        ++count;
        while (*from == ' ' || *from == '\t') ++from;
    }
    gijk_arguments.count = count;
    gijk_arguments.words = words; // for as long as the program runs
}
#endif

GIJK_FN void gijk_start(int argument_count, char **arguments, const GijkFunction *functions, size_t count) {
#ifdef _WIN32
    (void)argument_count;
    (void)arguments;
    gijk_read_arguments();
    _setmode(_fileno(stdin), _O_BINARY); // a line ends in "\n" everywhere
    _setmode(_fileno(stdout), _O_BINARY);
    gijk_console_before = GetConsoleOutputCP(); // 0 without a console
    if (gijk_console_before != 0) SetConsoleOutputCP(65001);
#else
    gijk_arguments.count = argument_count;
    gijk_arguments.words = arguments;
#endif
    gijk_watch_stack(functions, count);
}
// For `gijk test`: which test to run. The test itself sees no arguments.
GIJK_FN int gijk_test_number(void) {
    if (gijk_arguments.count < 2) return -1;
    int number = 0;
#ifdef _WIN32
    for (const wchar_t *c = ((wchar_t **)gijk_arguments.words)[1]; *c != 0; ++c) number = number * 10 + (int)(*c - '0');
#else
    for (const char *c = ((char **)gijk_arguments.words)[1]; *c != 0; ++c) number = number * 10 + (*c - '0');
#endif
    gijk_arguments.count = 1;
    return number;
}
// The exit code of a program that did its work. It is 1 when its output could not be written, such as on a full disk.
GIJK_FN int gijk_finish(void) {
    const bool written = fflush(stdout) == 0 && !ferror(stdout);
    gijk_leave_console();
    if (written) return 0;
    fputs("error: the output could not be written\n", stderr);
    return 1;
}
// An error that reached the end of `main`.
GIJK_COLD int gijk_failed(GijkString *message) {
    fflush(stdout);
    fprintf(stderr, "error: %.*s\n", (int)(message->len < 100000 ? message->len : 100000), message->len == 0 ? "" : message->data);
    gijk_leave_console();
    gijk_string_drop(message);
    return 1;
}
#endif

#endif // GIJK_RT_H
