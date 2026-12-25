// A header with everything that gijk reads, and everything that it leaves out.
#ifndef SHAPES_H
#define SHAPES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "shapes_types.h"

#define SHAPES_VERSION "2.0 {beta} \"x\""
#define SHAPES_LIMIT (1u << 4)
#define SHAPES_BIG 0x1234567890ABCDEF
#define SHAPES_HALF 0.5
#define SHAPES_MASK (~(SHAPES_LIMIT - 1))
#define SHAPES_YES true
#define SHAPES_API extern
#define SHAPES_MAX(a, b) ((a) > (b) ? (a) : (b))
#define SHAPES_LIST {1, 2}
#define value 7
#define len 8

typedef struct {
    point corner[2];
    enum mood match;
    bool from;
    uint8_t bytes[4];
    const char *name;
} shape;

struct bits {
    int small : 3;
};
typedef union {
    int a;
    float b;
} either;
struct with_either {
    either e;
};
struct hidden;

shape shape_turn(shape s, long long in);
point point_add(point a, point b);
size_t shape_size(void);
double shape_sum(const shape *all, size_t);
bool shape_flip(bool b, signed char c, unsigned char u, short s, float f);
const char *shape_name(enum mood m);
const char *shape_nothing(void);
int shape_text_length(const char *text, const char *other);
void shape_fill(int *into, size_t n, int with);
struct hidden *hidden_new(int n);
int hidden_get(const struct hidden *h);
void hidden_free(struct hidden *h);
void (*shape_hook(void))(int);
int shape_print(const char *format, ...);
long double shape_long(long double x);
either shape_either(either e);
extern int shape_count;

#endif
