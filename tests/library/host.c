// Uses everything in shop.gijk. This file is both C99 and C++. With a word after its name it breaks one rule instead.
#include "shop.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

static void show(const char *name, const char *text, size_t len) { printf("%s: %.*s (%d)\n", name, (int)len, text, (int)len); }

static void use_everything(void) {
    printf("add: %d\n", (int)add(20, 22));
    printf("is_even: %d %d\n", is_even(4), is_even(UINT64_MAX));
    printf("mixed: %.2f\n", mixed(-8, 16, 0.25f, 32, -64));
    printf("next: %d %d\n", next(Color_Red) == Color_Green, next(Color_Blue) == Color_Red);
    printf("twice: %d\n", (int)twice(21));
    printf("same_handle: %d\n", same_handle(UINT64_C(0x1234567890ABCDEF)) == UINT64_C(0x1234567890ABCDEF));

    Shape s;
    memset(&s, 0, sizeof s);
    s.color = Color_Green;
    s.filled = true;
    s.corners.items[1].x = 3;
    s.class_ = 7;
    const Shape t = turned(s);
    printf("turned: %d %d %g %d\n", t.color == Color_Green, t.filled, t.corners.items[0].x, t.class_);

    const int64_t numbers[4] = {7, 8, 9, -11};
    printf("sum: %" PRId64 " %" PRId64 "\n", sum(numbers, 4), sum(NULL, 0));
    int64_t half[4], rest = 0;
    share(half, 4, &rest, numbers, 4);
    printf("share: %" PRId64 " %" PRId64 " %" PRId64 " %" PRId64 ", %" PRId64 "\n", half[0], half[1], half[2], half[3], rest);
    // Next to each other is not on top of each other.
    int64_t both[4] = {0, 0, 40, 41};
    share(both, 2, &rest, both + 2, 2);
    printf("share: %" PRId64 " %" PRId64 "\n", both[0], both[1]);
    share(both, 0, &rest, both, 4);

    Shape shapes[2] = {s, t};
    printf("filled: %d\n", (int)filled(shapes, 2));
    paint(shapes, 2, Color_Blue);
    printf("paint: %d %d\n", shapes[0].color == Color_Blue, shapes[1].color == Color_Blue);
    Point p = {1, 2};
    swap(&p);
    printf("swap: %g %g\n", p.x, p.y);
    const Array3_f32 v = {{1, 2, 3}};
    printf("length: %g\n", (double)length(&v));

    const char text[] = "au caf\xC3\xA9";
    size_t len;
    const char *word = first_word(text, strlen(text), &len);
    printf("first_word: %d %d\n", word == text, (int)len);
    word = first_word(NULL, 0, &len);
    printf("first_word: %d\n", (int)len);
    word = color_name(Color_Green, &len);
    show("color_name", word, len);
    const int64_t *last = tail(numbers, 4, 3, &len);
    printf("tail: %d %d\n", last == numbers + 3, (int)len);

    char *hello = greet("Ada", 3, &len);
    show("greet", hello, len);
    printf("a zero byte at the end: %d\n", strlen(hello) == len);
    shop_free(hello);
    double *halved = halves(numbers, 4, &len);
    printf("halves: %g %g (%d)\n", halved[0], halved[3], (int)len);
    shop_free(halved);
    halved = halves(NULL, 0, &len);
    printf("halves: %d\n", (int)len);
    shop_free(halved);
    shop_free(NULL);

    size_t at = 77;
    printf("find: %d", find(numbers, 4, 9, &at));
    printf(" %d, %d", (int)at, find(numbers, 4, 5, &at));
    printf(" %d\n", (int)at);
    char *owned = NULL;
    printf("nickname: %d %d\n", nickname("Bo", 2, &owned, &len), owned == NULL);
    if (nickname("Barbara", 7, &owned, &len)) show("nickname", owned, len);
    shop_free(owned);

    int64_t cost = -1;
    printf("price: %d", (int)price("120", 3, &cost));
    printf(" %" PRId64 "\n", cost);
    printf("price: %d %d %d", price("", 0, &cost) == PriceError_Empty, price("12x", 3, &cost) == PriceError_BadDigit, price("5000", 4, &cost) == PriceError_TooLarge);
    printf(" %" PRId64 "\n", cost);
    printf("check: %d %d %d\n", (int)check(3), check(-3) == Plain_Negative, check(3000) == Plain_Huge);
    owned = NULL;
    printf("label: %d %d\n", label(-1, &owned, &len) == Plain_Negative, owned == NULL);
    if (label(5, &owned, &len) == 0) show("label", owned, len);
    shop_free(owned);
    Point *points = NULL;
    printf("words: %d %d\n", (int)words("", 0, &points, &len), points == NULL);
    printf("words: %d", (int)words("x", 1, &points, &len));
    printf(" %g (%d)\n", points[1].y, (int)len);
    shop_free(points);
    printf("names: %d", (int)names("abc", 3, 10, 100, 1000, 10000, 100000, &cost));
    printf(" %" PRId64 "\n", cost);
}

static void hook(const GijkTrap *trap) {
    printf("the hook got: %s (%s:%d)\n", trap->message, trap->file, (int)trap->line);
    fflush(stdout);
}

// Each of these stops the program.
static void break_a_rule(const char *rule) {
    int64_t numbers[4] = {1, 2, 3, 4}, rest = 0;
    size_t len;
    Shape s;
    Point p = {1, 2};
    memset(&s, 0, sizeof s);
    s.color = Color_Red;
    if (strcmp(rule, "null-items") == 0) sum(NULL, 1);
    if (strcmp(rule, "null-text") == 0) first_word(NULL, 5, &len);
    if (strcmp(rule, "null-pointer") == 0) swap(NULL);
    if (strcmp(rule, "null-result") == 0) price("1", 1, NULL);
    if (strcmp(rule, "null-result-len") == 0) first_word("a", 1, NULL);
    if (strcmp(rule, "not-aligned") == 0) sum((const int64_t *)(const void *)((const char *)numbers + 1), 1);
    if (strcmp(rule, "too-many") == 0) sum(numbers, SIZE_MAX / 8);
    if (strcmp(rule, "not-utf8") == 0) greet("a\xFF", 2, &len);
    if (strcmp(rule, "two-changed") == 0) share(numbers, 4, &numbers[3], numbers, 0);
    if (strcmp(rule, "changed-and-read") == 0) share(numbers, 2, &rest, numbers + 1, 2);
    if (strcmp(rule, "no-such-color") == 0) next((Color)3 == Color_Blue ? (Color)0 : Color_Red);
    if (strcmp(rule, "no-such-color-inside") == 0) {
        memset(&s.color, 0, sizeof s.color);
        paint(&s, 1, Color_Red);
    }
    if (strcmp(rule, "no-such-bool") == 0) {
        memset(&s.filled, 2, 1);
        filled(&s, 1);
    }
    if (strcmp(rule, "in-gijk") == 0) tail(numbers, 4, 5, &len);
    if (strcmp(rule, "hook") == 0) {
        gijk_set_trap_hook(hook);
        swap(NULL);
    }
    if (strcmp(rule, "hook-taken-back") == 0) {
        gijk_set_trap_hook(hook);
        gijk_set_trap_hook(NULL);
        swap(NULL);
    }
    printf("not stopped: %g\n", p.x);
}

int main(int argc, char **argv) {
    if (argc > 1) break_a_rule(argv[1]);
    else use_everything();
    return 0;
}
