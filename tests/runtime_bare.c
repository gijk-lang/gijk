// The runtime without an operating system: compiled with -ffreestanding, and for wasm32.
#include "../runtime/gijk_rt.h"

#if __STDC_HOSTED__
#error "compile this with -ffreestanding"
#endif

typedef struct List_i32 List_i32;
GIJK_LIST_TYPE(List_i32, int32_t)
GIJK_LIST_FUNCTIONS(List_i32, int32_t)
typedef struct Map_i32 Map_i32;
GIJK_MAP_TYPE(Map_i32, uint64_t, int32_t)
GIJK_MAP_ENTRY(Map_i32, uint64_t, int32_t)
GIJK_MAP_FUNCTIONS(Map_i32, uint64_t, int32_t, uint64_t, GIJK_HASH_NUMBER, GIJK_SAME_NUMBER)

alignas(64) static unsigned char memory[1 << 16];
static size_t used = 0;
static void *take(size_t size, size_t align) {
    const size_t start = (used + align - 1) & ~(align - 1);
    if (start > sizeof memory || size > sizeof memory - start) return nullptr;
    used = start + size;
    return memory + start;
}
static void give_back(void *p, size_t size, size_t align) { (void)p, (void)size, (void)align; }

// 0 + 1 + ... + 99 = 4950
int32_t gijk_bare_test(void) {
    gijk_heap = (GijkHeap){take, give_back};
    List_i32 l = List_i32_new(nullptr);
    Map_i32 m = Map_i32_new(nullptr);
    for (int32_t i = 0; i < 100; ++i) {
        List_i32_append(&l, i, GIJK_HERE);
        if (!Map_i32_try_put(&m, (uint64_t)i, (uint64_t)i, i)) return -1;
    }
    int32_t sum = 0;
    for (size_t i = 0; i < l.len; ++i) {
        const size_t at = Map_i32_find(&m, (uint64_t)l.items[gijk_index(i, l.len, GIJK_HERE)]);
        if (at == SIZE_MAX) return -2;
        sum = gijk_i32_add(sum, m.entries[at].value, GIJK_HERE);
    }
    // Multiplying 64 bits must not need a library either.
    return (int32_t)gijk_i64_div(gijk_i64_mul(sum, 1000000007, GIJK_HERE), 1000000007, GIJK_HERE);
}

// What every freestanding C program must bring.
#define PLAIN [[gnu::used, gnu::optimize("no-tree-loop-distribute-patterns")]]
#ifdef __clang__
#undef PLAIN
#define PLAIN [[gnu::used, clang::no_builtin]]
#endif
PLAIN void *memcpy(void *restrict to, const void *restrict from, size_t n) {
    for (size_t i = 0; i < n; ++i) ((unsigned char *)to)[i] = ((const unsigned char *)from)[i];
    return to;
}
PLAIN void *memmove(void *to, const void *from, size_t n) {
    unsigned char *t = to;
    const unsigned char *f = from;
    if ((uintptr_t)t < (uintptr_t)f) for (size_t i = 0; i < n; ++i) t[i] = f[i];
    else while (n-- > 0) t[n] = f[n];
    return to;
}
PLAIN void *memset(void *to, int value, size_t n) {
    for (size_t i = 0; i < n; ++i) ((unsigned char *)to)[i] = (unsigned char)value;
    return to;
}
PLAIN int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; ++i)
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
