// The headers of the system come first, because shapes.h has a macro `len` that breaks the ones of macOS.
#include <stdlib.h>
#include <string.h>
#include "shapes.h"

struct hidden {
    int n;
};
int shape_count;

shape shape_turn(shape s, long long in) {
    const point p = s.corner[0];
    s.corner[0] = s.corner[1];
    s.corner[1] = p;
    s.match = s.match == HAPPY ? SAD : HAPPY;
    s.from = !s.from;
    s.bytes[3] = (uint8_t)in;
    s.name = "turned";
    return s;
}
point point_add(point a, point b) { return (point){a.x + b.x, a.y + b.y}; }
size_t shape_size(void) { return sizeof(shape); }
double shape_sum(const shape *all, size_t n) {
    double sum = 0;
    for (size_t i = 0; i < n; ++i) sum += all[i].corner[0].x + all[i].corner[1].x;
    return sum;
}
bool shape_flip(bool b, signed char c, unsigned char u, short s, float f) { return !b && c == -1 && u == 255 && s == -300 && f == 0.5f; }
const char *shape_name(enum mood m) { return m == HAPPY ? "happy" : m == SAD ? "sad" : "\xFF"; }
const char *shape_nothing(void) { return NULL; }
int shape_text_length(const char *text, const char *other) { return (int)strlen(text) * 1000 + (int)strlen(other); }
void shape_fill(int *into, size_t n, int with) {
    for (size_t i = 0; i < n; ++i) into[i] = with;
}
struct hidden *hidden_new(int n) {
    struct hidden *h = malloc(sizeof *h);
    if (h != NULL) h->n = n;
    return h;
}
int hidden_get(const struct hidden *h) { return h->n; }
void hidden_free(struct hidden *h) { free(h); }
void (*shape_hook(void))(int) { return NULL; }
int shape_print(const char *format, ...) { return format[0]; }
long double shape_long(long double x) { return x; }
either shape_either(either e) { return e; }
