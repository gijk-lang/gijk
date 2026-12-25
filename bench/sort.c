// The same as bench/sort.gijk with qsort of C. Build: clang -O2 bench/sort.c -o sort_c
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int by_size(const void *a, const void *b) {
    const int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return (x > y) - (x < y);
}
static uint64_t next(uint64_t *state) { // as Random of Gijk
    uint64_t z = *state += 0x9E3779B97F4A7C15;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EB;
    return z ^ (z >> 31);
}
int main(void) {
    enum { N = 1000000 };
    int64_t *numbers = malloc(N * sizeof *numbers), *copy = malloc(N * sizeof *copy);
    if (numbers == NULL || copy == NULL) return 1;
    uint64_t state = 1;
    for (int i = 0; i < N; ++i) numbers[i] = (int64_t)(next(&state) % 2000000000001) - 1000000000000;
    for (int i = 0; i < 11; ++i) {
        memcpy(copy, numbers, N * sizeof *copy);
        struct timespec a, b;
        timespec_get(&a, TIME_UTC);
        qsort(copy, N, sizeof *copy, by_size);
        timespec_get(&b, TIME_UTC);
        printf("%.1f ms, first %lld\n", (double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) / 1e6, (long long)copy[0]);
    }
    free(numbers);
    free(copy);
}
