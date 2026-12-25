// Tests of runtime/gijk_rt.h in plain C. Runs with sanitizers, with clang and gcc.
#include "../runtime/gijk_rt.h"

#include <locale.h>
#include <setjmp.h>

static int failures = 0;
#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            ++failures;                                                                                                \
            printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);                                             \
        }                                                                                                              \
    } while (0)

// ---- Traps ----

static jmp_buf back;
static char trapped[256];
static uint32_t trapped_line;
static void remember(const GijkTrap *trap) {
    snprintf(trapped, sizeof trapped, "%s", trap->message);
    trapped_line = trap->line;
    longjmp(back, 1); // only for tests: a real hook returns
}
#define TRAPS(expression, text)                                                                                        \
    do {                                                                                                               \
        trapped[0] = '\0';                                                                                             \
        if (setjmp(back) == 0) (void)(expression);                                                                     \
        if (strcmp(trapped, text) != 0) {                                                                              \
            ++failures;                                                                                                \
            printf("%s:%d: got the trap \"%s\"\n", __FILE__, __LINE__, trapped);                                       \
        }                                                                                                              \
    } while (0)

// ---- A heap that counts, and can run out ----

static size_t live_bytes = 0, live_blocks = 0, allowed = SIZE_MAX;
static void *count_allocate(size_t size, size_t align) {
    if (size > allowed) return nullptr;
    void *p = gijk_system_allocate(size, align);
    CHECK((uintptr_t)p % align == 0);
    live_bytes += size;
    ++live_blocks;
    return p;
}
static void count_release(void *memory, size_t size, size_t align) {
    live_bytes -= size;
    --live_blocks;
    gijk_system_release(memory, size, align);
}

typedef struct Empty {} Empty; // size 0, but 4 on Windows
typedef struct Wide {
    alignas(64) unsigned char bytes[64];
} Wide;

typedef struct List_i64 List_i64;
GIJK_LIST_TYPE(List_i64, int64_t)
GIJK_LIST_FUNCTIONS(List_i64, int64_t)
typedef struct List_Empty List_Empty;
GIJK_LIST_TYPE(List_Empty, Empty)
GIJK_LIST_FUNCTIONS(List_Empty, Empty)
typedef struct List_Wide List_Wide;
GIJK_LIST_TYPE(List_Wide, Wide)
GIJK_LIST_FUNCTIONS(List_Wide, Wide)
typedef struct Slice_i64 Slice_i64;
GIJK_SLICE_TYPE(Slice_i64, int64_t)
GIJK_SLICE_FUNCTIONS(Slice_i64, int64_t)

typedef struct Map_u64 Map_u64;
GIJK_MAP_TYPE(Map_u64, uint64_t, uint64_t)
GIJK_MAP_ENTRY(Map_u64, uint64_t, uint64_t)
GIJK_MAP_FUNCTIONS(Map_u64, uint64_t, uint64_t, uint64_t, GIJK_HASH_NUMBER, GIJK_SAME_NUMBER)
// Every key lands in the same place, which is the hardest case for removing.
#define BAD_HASH(n) ((uint64_t)((n) % 3))
typedef struct Map_bad Map_bad;
GIJK_MAP_TYPE(Map_bad, uint64_t, uint64_t)
GIJK_MAP_ENTRY(Map_bad, uint64_t, uint64_t)
GIJK_MAP_FUNCTIONS(Map_bad, uint64_t, uint64_t, uint64_t, BAD_HASH, GIJK_SAME_NUMBER)
typedef struct Map_text Map_text;
GIJK_MAP_TYPE(Map_text, GijkString, Empty)
GIJK_MAP_ENTRY(Map_text, GijkString, Empty)
GIJK_MAP_FUNCTIONS(Map_text, GijkString, Empty, GijkStr, gijk_hash_str, GIJK_SAME_STRING)

typedef struct Pool_i64 Pool_i64;
GIJK_POOL_TYPE(Pool_i64, int64_t)
GIJK_POOL_SLOT(Pool_i64, int64_t)
GIJK_POOL_FUNCTIONS(Pool_i64, int64_t)

static void numbers(void) {
    CHECK(gijk_u8_add(200, 55, GIJK_HERE) == 255);
    TRAPS(gijk_u8_add(200, 100, GIJK_HERE), "200 + 100 does not fit in `u8`");
    TRAPS(gijk_i8_add(100, 100, GIJK_HERE), "100 + 100 does not fit in `i8`");
    TRAPS(gijk_i64_sub(INT64_MIN, 1, GIJK_HERE), "-9223372036854775808 - 1 does not fit in `i64`");
    TRAPS(gijk_u32_sub(1, 2, GIJK_HERE), "1 - 2 does not fit in `u32`");
    TRAPS(gijk_i32_mul(65536, -65536, GIJK_HERE), "65536 * -65536 does not fit in `i32`");
    TRAPS(gijk_i32_div(1, 0, GIJK_HERE), "a number is divided by zero");
    TRAPS(gijk_i32_div(INT32_MIN, -1, GIJK_HERE), "-2147483648 / -1 does not fit in `i32`");
    TRAPS(gijk_i64_div(INT64_MIN, -1, GIJK_HERE), "-9223372036854775808 / -1 does not fit in `i64`");
    CHECK(gijk_i8_div(-7, 2, GIJK_HERE) == -3 && gijk_i8_rem(-7, 2, GIJK_HERE) == -1);
    CHECK(gijk_i64_rem(INT64_MIN, -1, GIJK_HERE) == 0 && gijk_u8_div(255, 255, GIJK_HERE) == 1);
    TRAPS(gijk_i16_neg(INT16_MIN, GIJK_HERE), "32768 does not fit in `i16`");
    CHECK(gijk_u16_wrap_mul(65535, 65535) == 1 && gijk_i8_wrap_add(127, 1) == -128 && gijk_i64_wrap_sub(INT64_MIN, 1) == INT64_MAX);
    CHECK(gijk_i32_shl(-1, 31, GIJK_HERE) == INT32_MIN && gijk_i8_shr(-128, 7, GIJK_HERE) == -1 && gijk_u8_shl(255, 4, GIJK_HERE) == 240);
    TRAPS(gijk_u8_shl(1, 8, GIJK_HERE), "a shift is larger than the number of bits");
    TRAPS(gijk_i64_shr(1, -1, GIJK_HERE), "a shift is larger than the number of bits");
    TRAPS(gijk_u8_from_i64(-1, GIJK_HERE), "-1 does not fit in `u8`");
    TRAPS(gijk_i64_from_u64(UINT64_MAX, GIJK_HERE), "18446744073709551615 does not fit in `i64`");
    CHECK(gijk_i8_from_f64(-128.9, GIJK_HERE) == -128 && gijk_u8_from_f64(255.9, GIJK_HERE) == 255 && gijk_u8_from_f64(-0.5, GIJK_HERE) == 0);
    CHECK(gijk_i64_from_f64(-0x1p63, GIJK_HERE) == INT64_MIN);
    TRAPS(gijk_i64_from_f64(0x1p63, GIJK_HERE), "this number does not fit in `i64`");
    TRAPS(gijk_i32_from_f64(NAN, GIJK_HERE), "this number does not fit in `i32`");
    TRAPS(gijk_index(5, 3, GIJK_HERE), "the index is 5, but there are only 3 items");
    const uint32_t line = __LINE__ + 1;
    TRAPS(gijk_index(0, 0, GIJK_HERE), "the index is 0, but there are only 0 items");
    CHECK(trapped_line == line);
}

static void regions(void) {
    GijkRegion r = {0};
    unsigned char *all[200];
    for (size_t i = 0; i < 200; ++i) {
        const size_t align = (size_t)1 << (i % 7); // 1 to 64
        all[i] = gijk_region_allocate(&r, i * 7 % 300, align);
        CHECK(all[i] != nullptr && (uintptr_t)all[i] % align == 0);
        memset(all[i], (int)i, i * 7 % 300);
    }
    for (size_t i = 0; i < 200; ++i)
        for (size_t k = 0; k < i * 7 % 300; ++k) CHECK(all[i][k] == (unsigned char)i);
    CHECK(gijk_region_allocate(&r, 5000000, 64) != nullptr);
    CHECK(gijk_region_allocate(&r, SIZE_MAX, 8) == nullptr && gijk_region_allocate(&r, SIZE_MAX - 20, 8) == nullptr);
    CHECK(gijk_region_allocate(&r, (size_t)PTRDIFF_MAX, 8) == nullptr);
    gijk_region_reset(&r);
    CHECK(live_blocks <= 1);
    CHECK(gijk_region_allocate(&r, 10, 1) != nullptr);
    gijk_region_close(&r);
    CHECK(live_blocks == 0);
}

GIJK_STACK_REGION_TYPE(Small, 128)

static void stack_regions(void) {
    Small s;
    gijk_stack_region_open(&s.region, s.bytes, sizeof s.bytes);
    // An exact fit works, one byte more does not, and a failed call changes nothing.
    CHECK(gijk_region_allocate(&s.region, 129, 1) == nullptr);
    unsigned char *whole = gijk_region_allocate(&s.region, 128, 64);
    CHECK(whole == s.bytes);
    memset(whole, 1, 128);
    CHECK(gijk_region_allocate(&s.region, 1, 1) == nullptr && gijk_region_allocate(&s.region, 0, 1) != nullptr);
    gijk_region_reset(&s.region);
    CHECK(gijk_region_allocate(&s.region, 1, 1) == s.bytes);
    CHECK(gijk_region_allocate(&s.region, 65, 64) == nullptr); // 1 + 63 to skip + 65 is one too many
    CHECK(gijk_region_allocate(&s.region, 64, 64) == s.bytes + 64);
    CHECK(gijk_region_allocate(&s.region, SIZE_MAX, 64) == nullptr);
    gijk_region_reset(&s.region);

    List_i64 l = List_i64_new(&s.region);
    for (int64_t i = 0; i < 8; ++i) List_i64_append(&l, i, GIJK_HERE); // 32 bytes, then 64
    CHECK(!List_i64_try_append(&l, 8) && l.len == 8 && l.items[7] == 7);
    TRAPS(List_i64_append(&l, 8, GIJK_HERE), "there is not enough memory");
    List_i64_release(&l);
    CHECK(live_blocks == 0);
}

static void lists(void) {
    List_i64 l = List_i64_new(nullptr);
    for (int64_t i = 0; i < 1000; ++i) List_i64_append(&l, i * i, GIJK_HERE);
    CHECK(l.len == 1000 && l.items[999] == 998001);
    Slice_i64 s = Slice_i64_cut((Slice_i64){l.items, l.len}, 10, 20, GIJK_HERE);
    CHECK(s.len == 10 && s.items[0] == 100);
    Slice_i64_swap(s, 0, 9, GIJK_HERE);
    Slice_i64_swap(s, 1, 1, GIJK_HERE);
    CHECK(s.items[0] == 361 && s.items[9] == 100 && s.items[1] == 121);
    TRAPS((Slice_i64_swap(s, 0, 10, GIJK_HERE), 0), "the index is 10, but there are only 10 items");
    TRAPS(Slice_i64_cut(s, 3, 2, GIJK_HERE), "the range is 3..2, but it cannot go backwards");
    TRAPS(Slice_i64_cut(s, 3, 11, GIJK_HERE), "the range is 3..11, but there are only 10 items");
    CHECK(Slice_i64_cut((Slice_i64){nullptr, 0}, 0, 0, GIJK_HERE).len == 0);
    TRAPS(List_i64_with_capacity(SIZE_MAX / 4, nullptr, GIJK_HERE), "there is not enough memory"); // the size overflows
    TRAPS(List_i64_with_capacity(SIZE_MAX / 8, nullptr, GIJK_HERE), "there is not enough memory");
    allowed = 100;
    const size_t len = l.len;
    l.len = l.capacity; // pretend that it is full
    CHECK(!List_i64_try_append(&l, 1) && l.items[999] == 998001);
    l.len = len;
    allowed = SIZE_MAX;
    List_i64_release(&l);

    List_Wide w = List_Wide_new(nullptr);
    for (int i = 0; i < 20; ++i) {
        List_Wide_append(&w, (Wide){{(unsigned char)i}}, GIJK_HERE);
        CHECK((uintptr_t)w.items % 64 == 0);
    }
    CHECK(w.items[19].bytes[0] == 19);
    List_Wide_release(&w);

    List_i64 three = List_i64_of((int64_t[]){1, 2, 3}, 3, nullptr, GIJK_HERE);
    CHECK(three.len == 3 && *List_i64_at(&three, 2, GIJK_HERE) == 3);
    TRAPS(List_i64_at(&three, 3, GIJK_HERE), "the index is 3, but there are only 3 items");
    List_i64_release(&three);

#ifndef _WIN32
    static_assert(sizeof(Empty) == 0);
#endif
    List_Empty e = List_Empty_new(nullptr);
    for (int i = 0; i < 1000; ++i) List_Empty_append(&e, (Empty){}, GIJK_HERE);
    CHECK(e.len == 1000 && live_blocks == (sizeof(Empty) == 0 ? 0 : 1));
    List_Empty_release(&e);
    CHECK(live_blocks == 0 && live_bytes == 0);
}

static bool is(GijkStr a, const char *b) { return gijk_str_equal(a, (GijkStr){b, strlen(b)}); }

static void joined(GijkPieces p, const char *want) {
    char out[200] = "";
    GijkStr piece;
    while (gijk_next_piece(&p, &piece)) snprintf(out + strlen(out), sizeof out - strlen(out), "[%.*s]", (int)piece.len, piece.data);
    if (strcmp(out, want) != 0) {
        ++failures;
        printf("got %s, want %s\n", out, want);
    }
}

static void texts(void) {
    GijkString s = GIJK_STRING("literal");
    CHECK(live_blocks == 0);
    gijk_string_push(&s, GIJK_STR(" and more"), GIJK_HERE);
    CHECK(is(gijk_as_str(&s), "literal and more"));
    for (int i = 0; i < 6; ++i) gijk_string_push(&s, gijk_as_str(&s), GIJK_HERE); // a text can be added to itself
    CHECK(s.len == 16 * 64 && memcmp(s.data + 16 * 63, "literal and more", 16) == 0);
    GijkString t = gijk_str_copy(gijk_str_cut(gijk_as_str(&s), 0, 7, GIJK_HERE), nullptr, GIJK_HERE);
    CHECK(is(gijk_as_str(&t), "literal") && t.capacity == 7);
    gijk_string_drop(&s);
    gijk_string_drop(&t);
    gijk_string_drop(&t);
    CHECK(live_blocks == 0);

    CHECK(is(gijk_str_trim(GIJK_STR(" \t a b\r\n")), "a b") && gijk_str_trim(GIJK_STR("  ")).len == 0 && gijk_str_trim((GijkStr){nullptr, 0}).len == 0);
    CHECK(gijk_str_contains(GIJK_STR("abcabd"), GIJK_STR("abd")) && !gijk_str_contains(GIJK_STR("ab"), GIJK_STR("abc")));
    CHECK(gijk_str_compare(GIJK_STR("a"), GIJK_STR("ab")) < 0 && gijk_str_compare(GIJK_STR("z"), GIJK_STR("\xC3\xA9")) < 0);
    joined(gijk_str_lines(GIJK_STR("a\nb\r\n\nc")), "[a][b][][c]");
    joined(gijk_str_lines(GIJK_STR("a\n")), "[a]");
    joined(gijk_str_lines(GIJK_STR("")), "");
    joined(gijk_str_words(GIJK_STR("  one\ttwo \n three ")), "[one][two][three]");
    joined(gijk_str_words(GIJK_STR(" ")), "");
    joined(gijk_str_split(GIJK_STR("a,,b,"), GIJK_STR(","), GIJK_HERE), "[a][][b][]");
    joined(gijk_str_split(GIJK_STR(""), GIJK_STR(","), GIJK_HERE), "[]");
    TRAPS(gijk_str_split(GIJK_STR("a"), GIJK_STR(""), GIJK_HERE), "a text cannot be split at an empty text");
    TRAPS(gijk_str_cut(GIJK_STR("\xC3\xA9"), 0, 1, GIJK_HERE), "this range would cut a character into pieces");

    CHECK(gijk_is_utf8(GIJK_STR("a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80")));
    const char *bad[] = {"\x80", "\xC0\x80", "\xC3", "\xE0\x80\x80", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xE2\x82"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) CHECK(!gijk_is_utf8((GijkStr){bad[i], strlen(bad[i])}));
}

static void shown(void) {
    const struct {
        double x;
        const char *text;
    } doubles[] = {{0.1, "0.1"}, {0.1 + 0.2, "0.30000000000000004"}, {1, "1.0"}, {-0.0, "-0.0"}, {1e300, "1e+300"}, {100, "100.0"},
                   {NAN, "nan"}, {-INFINITY, "-inf"}, {5e-324, "4.94065645841247e-324"}, {DBL_MAX, "1.7976931348623157e+308"}};
    for (size_t i = 0; i < sizeof doubles / sizeof *doubles; ++i) {
        GijkString s = gijk_string_new(nullptr);
        gijk_show_f64(&s, doubles[i].x, GIJK_HERE);
        if (!is(gijk_as_str(&s), doubles[i].text)) {
            ++failures;
            printf("got %.*s, want %s\n", (int)s.len, s.data, doubles[i].text);
        }
        gijk_string_drop(&s);
    }
    GijkString s = gijk_string_new(nullptr);
    gijk_show_f32(&s, 0.1f, GIJK_HERE);
    gijk_show_i64(&s, INT64_MIN, GIJK_HERE);
    gijk_show_u64(&s, UINT64_MAX, GIJK_HERE);
    gijk_show_bool(&s, true, GIJK_HERE);
    gijk_show_quoted(&s, GIJK_STR("a\"\n"), GIJK_HERE);
    CHECK(is(gijk_as_str(&s), "0.1-922337203685477580818446744073709551615true\"a\\\"\\n\""));
    gijk_string_drop(&s);
}

static void hashes(void) {
    // The first test vectors of the SipHash authors, for one round and three final rounds.
    const uint64_t key[2] = {0x0706050403020100, 0x0f0e0d0c0b0a0908};
    const unsigned char data[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    CHECK(gijk_siphash13(key, data, 0) == 0xabac0158050fc4dc);
    CHECK(gijk_siphash13(key, data, 1) == 0xc9f49bf37d57ca93);
    CHECK(gijk_siphash13(key, data, 2) == 0x82cb9b024dc7d44d);
    CHECK(gijk_siphash13(key, data, 8) == 0x369095118d299a8e);
}

#define EXERCISE_MAP(MAP)                                                                                              \
    do {                                                                                                               \
        enum { KEYS = 97 };                                                                                            \
        uint64_t model[KEYS] = {0}; /* 0: not there */                                                                 \
        size_t count = 0;                                                                                              \
        MAP m = MAP##_new(nullptr);                                                                                    \
        uint64_t random = 1;                                                                                           \
        for (int round = 0; round < 20000; ++round) {                                                                  \
            random = random * 6364136223846793005u + 1442695040888963407u;                                             \
            const uint64_t key = (random >> 33) % KEYS, value = (random >> 20) % 1000 + 1;                             \
            const size_t at = MAP##_find(&m, key);                                                                     \
            CHECK((at != SIZE_MAX) == (model[key] != 0));                                                              \
            if (at != SIZE_MAX) CHECK(m.entries[at].key == key && m.entries[at].value == model[key]);                  \
            if (at == SIZE_MAX) {                                                                                      \
                CHECK(MAP##_try_put(&m, key, key, value));                                                             \
                model[key] = value;                                                                                    \
                ++count;                                                                                               \
            } else if (random >> 63) {                                                                                 \
                CHECK(MAP##_take(&m, at).value == model[key]);                                                         \
                model[key] = 0;                                                                                        \
                --count;                                                                                               \
            }                                                                                                          \
            CHECK(m.len == count);                                                                                     \
        }                                                                                                              \
        for (uint64_t k = 0; k < KEYS; ++k) CHECK((MAP##_find(&m, k) != SIZE_MAX) == (model[k] != 0));                 \
        MAP##_forget(&m);                                                                                              \
        CHECK(MAP##_find(&m, 1) == SIZE_MAX && MAP##_try_put(&m, 1, 1, 1) && m.len == 1);                              \
        MAP##_release(&m);                                                                                             \
        CHECK(live_blocks == 0);                                                                                       \
    } while (0)

static void maps(void) {
    EXERCISE_MAP(Map_u64);
    EXERCISE_MAP(Map_bad);
    Map_text t = Map_text_with_capacity(100, nullptr, GIJK_HERE);
    CHECK(Map_text_try_put(&t, GIJK_STRING("a"), GIJK_STR("a"), (Empty){}));
    CHECK(Map_text_find(&t, GIJK_STR("a")) == 0 && Map_text_find(&t, GIJK_STR("")) == SIZE_MAX);
    Map_text_release(&t);
    allowed = 40;
    Map_u64 m = Map_u64_new(nullptr);
    CHECK(!Map_u64_try_put(&m, 1, 1, 1) && m.len == 0 && Map_u64_find(&m, 1) == SIZE_MAX);
    allowed = SIZE_MAX;
    CHECK(Map_u64_try_put(&m, 1, 1, 1));
    Map_u64_release(&m);
    CHECK(live_blocks == 0 && live_bytes == 0);
}

static void pools(void) {
    Pool_i64 p = Pool_i64_new(nullptr);
    const GijkHandle a = Pool_i64_insert(&p, 10, GIJK_HERE), b = Pool_i64_insert(&p, 20, GIJK_HERE);
    CHECK(a.generation == 1 && *Pool_i64_find(&p, a) == 10 && *Pool_i64_find(&p, b) == 20);
    CHECK(Pool_i64_find(&p, (GijkHandle){0, 0}) == nullptr && Pool_i64_find(&p, (GijkHandle){9, 1}) == nullptr);
    Pool_i64_free_slot(&p, a.index);
    CHECK(Pool_i64_find(&p, a) == nullptr && p.len == 1);
    const GijkHandle c = Pool_i64_insert(&p, 30, GIJK_HERE);
    CHECK(c.index == a.index && c.generation == 2 && Pool_i64_find(&p, a) == nullptr && *Pool_i64_find(&p, c) == 30);
    // A slot whose counter is full is never used again.
    p.slots[c.index].generation = UINT32_MAX;
    const GijkHandle last = {c.index, UINT32_MAX};
    CHECK(*Pool_i64_find(&p, last) == 30);
    Pool_i64_free_slot(&p, last.index);
    CHECK(Pool_i64_find(&p, last) == nullptr);
    CHECK(Pool_i64_insert(&p, 40, GIJK_HERE).index == 2);
    Pool_i64_release(&p);
    CHECK(live_blocks == 0);
}

static void files(const char *self) {
    GijkString text = gijk_string_new(nullptr);
    CHECK(gijk_read_file((GijkStr){self, strlen(self)}, &text, GIJK_HERE) == 0);
    CHECK(gijk_str_contains(gijk_as_str(&text), GIJK_STR("static void files")));
    CHECK(gijk_read_file(GIJK_STR("no such file"), &text, GIJK_HERE) == 1);
    CHECK(gijk_read_file(GIJK_STR("a\0b"), &text, GIJK_HERE) == 1);
    gijk_string_drop(&text);
    CHECK(live_blocks == 0);
}

static GijkStr text_of(const char *s) { return (GijkStr){s, strlen(s)}; }
static uint64_t dice = 7;
static uint32_t roll(uint32_t sides) { // xorshift, so that every system tests the same
    dice ^= dice << 13;
    dice ^= dice >> 7;
    dice ^= dice << 17;
    return (uint32_t)(dice >> 32) % sides;
}

// Random floats and texts, compared with the C library.
static void numbers_from_texts(void) {
    for (int i = 0; i < 200000; ++i) {
        char s[80];
        size_t n = 0;
        if (roll(3) == 0) s[n++] = '-';
        for (uint32_t k = roll(22) + 1; k > 0; --k) s[n++] = (char)('0' + roll(10));
        if (roll(2) == 0) {
            s[n++] = '.';
            for (uint32_t k = roll(22); k > 0; --k) s[n++] = (char)('0' + roll(10));
        }
        s[n] = '\0';
        if (roll(2) == 0) snprintf(s + n, sizeof s - n, "e%d", (int)roll(700) - 350);
        const double want = strtod(s, nullptr);
        double got = 0;
        const int why = gijk_parse_float(text_of(s), false, &got);
        if (why != (isinf(want) ? 2 : 0) || memcmp(&got, &want, sizeof got) != 0) {
            ++failures;
            printf("%s became %a and not %a\n", s, got, want);
        }
        const float small = strtof(s, nullptr);
        CHECK(gijk_parse_float(text_of(s), true, &got) == (isinf(small) ? 2 : 0) && (float)got == small);
    }
    // The middle between two floats with the most digits that one can have, and numbers right next to it.
    static const char kMiddle[] =
        "4450147717014402519147642514041536040154035526813977478576753526612026656834995141370812682920646108"
        "4782164986440754321120225206002480547543836695927855394428741579816730655978088636997294650082209345"
        "4616939395562405743247311393587179131470373640557744498962306030263523273266659389190686273844438061"
        "6107575389880823487415619645161481977761103235814238004297518803831784302964163849780526625404514642"
        "3695015437229044481924252633972472775537202836761223314045275532818152963888710721086727474559560291"
        "8620135732098423503356981704302231953474664667838396644265370703825667756978382676143106568194200775"
        "7987254481373453326795218299668699662689759353306938183118260379798229042249564761094682019551181352"
        "19258317189939548603786162277173854562306587467901408672332763671875";
    char near[900];
    const struct { char last; const char *rest; double want; } sides[] = {
        {'5', "e-1075", 0x1.0000000000000p-1021}, {'5', "0000e-1079", 0x1.0000000000000p-1021}, {'5', "1e-1076", 0x1.0000000000000p-1021}, {'5', "00000000001e-1086", 0x1.0000000000000p-1021},
        {'4', "e-1075", 0x1.fffffffffffffp-1022}, {'4', "9999999999e-1085", 0x1.fffffffffffffp-1022}, {'6', "e-1075", 0x1.0000000000000p-1021}, {'6', "1e-1076", 0x1.0000000000000p-1021}};
    for (size_t i = 0; i < sizeof sides / sizeof *sides; ++i) {
        double got = 0;
        snprintf(near, sizeof near, "%s%s", kMiddle, sides[i].rest);
        near[sizeof kMiddle - 2] = sides[i].last;
        CHECK(gijk_parse_float(text_of(near), false, &got) == 0 && got == sides[i].want);
    }
    // Any bytes at all.
    for (int i = 0; i < 200000; ++i) {
        static const char kLikely[] = "0019-+.eE ,x\xC3\xA9";
        char s[12];
        const size_t n = roll(sizeof s);
        for (size_t k = 0; k < n; ++k) s[k] = roll(20) == 0 ? (char)roll(256) : kLikely[roll(sizeof kLikely - 1)];
        double x = 0;
        uint64_t whole = 0;
        const int as_whole = gijk_parse_whole((GijkStr){s, n}, INT64_MAX, (uint64_t)INT64_MAX + 1, &whole);
        const int as_float = gijk_parse_float((GijkStr){s, n}, false, &x);
        CHECK(as_whole != 0 || (as_float == 0 && x == (double)(int64_t)whole));
        GijkString out = gijk_string_new(nullptr);
        gijk_push_any(&out, (GijkStr){s, n}, GIJK_HERE);
        CHECK(gijk_is_utf8(gijk_as_str(&out)) && (gijk_is_utf8((GijkStr){s, n}) == gijk_str_equal(gijk_as_str(&out), (GijkStr){s, n})));
        gijk_string_drop(&out);
    }
    CHECK(live_blocks == 0);
}

// A C program may ask for the numbers of a language where 1.5 is "1,5". Gijk writes and reads "1.5" anyway.
static void other_languages(void) {
    static const char *const kGerman[] = {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "de-DE"};
    for (size_t i = 0; i < 4; ++i)
        if (setlocale(LC_ALL, kGerman[i]) != nullptr) break;
    double x = 0;
    CHECK(gijk_parse_float(GIJK_STR("1.5"), false, &x) == 0 && x == 1.5);
    CHECK(gijk_parse_float(GIJK_STR("1,5"), false, &x) == 1);
    GijkString out = gijk_fixed(1234567.125, 2, GIJK_HERE);
    gijk_show_str(&out, GIJK_STR(" "), GIJK_HERE);
    gijk_show_f64(&out, 0.1, GIJK_HERE);
    CHECK(gijk_str_equal(gijk_as_str(&out), GIJK_STR("1234567.12 0.1")));
    gijk_string_drop(&out);
    setlocale(LC_ALL, "C");
}

int main(int argc, char **argv) {
    gijk_trap_hook = remember;
    gijk_heap = (GijkHeap){count_allocate, count_release};
    numbers();
    regions();
    stack_regions();
    lists();
    texts();
    shown();
    hashes();
    maps();
    pools();
    numbers_from_texts();
    other_languages();
    if (argc > 1) files(argv[1]);
    if (failures == 0) puts("all checks passed");
    return failures != 0;
}
