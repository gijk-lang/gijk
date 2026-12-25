/* The original parser and the Gijk one in one program. Every difference stops it.
 *
 *   compare                    runs the cases below and random requests
 *   compare speed [rounds]     measures both
 *   with -DFUZZ                a target for libFuzzer
 */
#define main darkhttpd_main
#include "darkhttpd.c"
#undef main
#define NEW(name) gijk_##name
#include "glue.h"

static void differ(const char *what, const char *input, size_t len) {
    fprintf(stderr, "different: %s\ninput:", what);
    for (size_t i = 0; i < len; i++) fprintf(stderr, " %02x", (unsigned char)input[i]);
    fprintf(stderr, "\n");
    abort();
}
static int same(const char *a, const char *b) { return a == NULL || b == NULL ? a == b : strcmp(a, b) == 0; }

/* The server parses a request when it ends with an empty line, so every one here does. */
static struct connection *request_of(const char *data, size_t len) {
    struct connection *c = new_connection();
    c->request = xmalloc(len + 3);
    memcpy(c->request, data, len);
    memcpy(c->request + len, "\n\n", 3);
    c->request_length = len + 2;
    return c;
}
static void drop(struct connection *c) {
    c->http_code = 0; /* no log */
    free_connection(c);
    free(c);
}

static void compare_url(const char *url) {
    char *a = urldecode(url), *b = gijk_urldecode(url);
    if (!same(a, b)) differ("urldecode", url, strlen(url));
    normalize_path(a);
    gijk_normalize_path(b);
    if (!same(a, b)) differ("normalize_path", url, strlen(url));
    if (!same(make_safe_url(a), gijk_make_safe_url(b))) differ("make_safe_url", url, strlen(url));
    free(a);
    free(b);
}

static void compare(const char *data, size_t len) {
    struct connection *a = request_of(data, len), *b = request_of(data, len);
    const int fine = parse_request(a);
    if (fine != gijk_parse_request(b)) differ("the result", data, len);
#define SAME(field) if (!same(a->field, b->field)) differ(#field, data, len)
    SAME(method); SAME(url); SAME(referer); SAME(user_agent); SAME(authorization); SAME(forwarded_for);
#define EQUAL(field) if (a->field != b->field) differ(#field, data, len)
    EQUAL(conn_close); EQUAL(range_begin); EQUAL(range_end); EQUAL(range_begin_given); EQUAL(range_end_given);
    static const char *const kFields[] = {"\nHost: ", "\nX-Forwarded-Proto: ", "\nIf-Modified-Since: "};
    for (size_t i = 0; i < 3; i++) {
        char *x = parse_field(a, kFields[i]), *y = gijk_parse_field(b, kFields[i]);
        if (!same(x, y)) differ(kFields[i] + 1, data, len);
        free(x);
        free(y);
    }
    if (a->url != NULL) compare_url(a->url);
    drop(a);
    drop(b);
}

static void prepare(void) { trusted_ip = "0.0.0.0"; }

#ifdef FUZZ
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    prepare();
    compare((const char *)data, size);
    char *url = xmalloc(size + 1); /* the same bytes as an address */
    memcpy(url, data, size);
    url[size] = '\0';
    compare_url(url);
    free(url);
    return 0;
}
#else
static const char *const kCases[] = {
    "", " ", "GET", "GET ", "GET /", "GET / HTTP/1.1", "get /a%20b HTTP/1.0\r\nHost: x", "GET / HTTP/1.2", "GET / HTTP/1.1 more", "GET  /  HTTP/1.1 ",
    "GET http://a.b:80/x/../y HTTP/1.1\r\nConnection: Close\r\nReferer: r\r\nUser-Agent: u u\r\n",
    "GET /%2e%2e/%2E%2e/etc HTTP/1.1\r\nCONNECTION: keep-alive", "GET /a/b/../../../c", "GET /..", "GET /.", "GET /a/./b//c/..", "GET //", "GET /...", "GET /%", "GET /%4", "GET /%41%4g%zz%00x",
    "GET / HTTP/1.1\nRange: bytes=1-2", "GET / HTTP/1.1\nRange: bytes=-2", "GET / HTTP/1.1\nRange: bytes=5-", "GET / HTTP/1.1\nRange: bytes=1-2,3-4", "GET / HTTP/1.1\nRange: bytes=1-2x",
    "GET / HTTP/1.1\nRange: bytes=99999999999999999999-9223372036854775807", "GET / HTTP/1.1\nRange: bytes=9223372036854775808-", "GET / HTTP/1.1\nRange: bytes=", "GET / HTTP/1.1\nRange: bytes=x",
    "GET / HTTP/1.1\nAuthorization: Basic abc\nX-Forwarded-For: 1.2.3.4\nReferer: \n", "GET / HTTP/1.1\n\nReferer: after", "\nReferer: first", "GET https://host", "GET http:///x"};

static uint32_t seed = 1;
static uint32_t roll(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }

/* Random requests from pieces that a parser cares about. */
static void random_requests(int count) {
    static const char *const kPieces[] = {"GET", "get", "HEAD", " ", " ", "/", "/", "/", ".", "..", "/../", "%2e", "%2F", "%", "%0", "%00", "%41", "http://", "https://", "HTTP/1.1", "HTTP/1.0", "HTTP/1.", "\r\n", "\n",
        "\nReferer: ", "\nRange: bytes=", "\nrange: bytes=", "\nConnection: ", "\nHost: ", "\nUser-Agent: ", "close", "Keep-Alive", "0", "12", "-", ",", "9223372036854775807", "x", "index.html", "\xff\xfe", "\t"};
    char text[1000];
    for (int i = 0; i < count; i++) {
        size_t len = 0;
        if (roll(2) == 0) len = (size_t)sprintf(text, "GET /");
        for (uint32_t k = roll(24); k > 0; k--) {
            if (roll(12) == 0) { text[len++] = (char)roll(256); continue; }
            const char *piece = kPieces[roll(sizeof kPieces / sizeof *kPieces)];
            memcpy(text + len, piece, strlen(piece));
            len += strlen(piece);
        }
        compare(text, len);
    }
}

static double clock_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e9 + (double)t.tv_nsec; }
static int by_size(const void *a, const void *b) { const double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }

static const char kBrowser[] =
    "GET /blog/2026/12/a-longer-page%20name/../index.html?from=start HTTP/1.1\r\nHost: www.example.com\r\n"
    "User-Agent: Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/143.0.0.0 Safari/537.36\r\n"
    "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,image/avif,image/webp,*/*;q=0.8\r\nAccept-Language: en-US,en;q=0.5\r\n"
    "Accept-Encoding: gzip, deflate, br, zstd\r\nReferer: https://www.example.com/blog/\r\nConnection: keep-alive\r\n"
    "Upgrade-Insecure-Requests: 1\r\nSec-Fetch-Dest: document\r\nSec-Fetch-Mode: navigate\r\nSec-Fetch-Site: same-origin\r\nRange: bytes=0-1023\r\n";

/* Nanoseconds for one request, with the steps that the server takes for each one. */
static void speed(const char *name, const char *text, int rounds) {
    enum { TIMES = 20000 };
    double took[2][101];
    if (rounds > 101) rounds = 101;
    for (int r = 0; r < rounds; r++)
        for (int k = 0; k < 2; k++) {
            const int gijk = (r + k) % 2;
            const double start = clock_ns();
            for (int i = 0; i < TIMES; i++) {
                struct connection *c = request_of(text, strlen(text));
                if (gijk ? gijk_parse_request(c) : parse_request(c)) {
                    char *url = gijk ? gijk_urldecode(c->url) : urldecode(c->url);
                    if (gijk) { gijk_normalize_path(url); gijk_make_safe_url(url); }
                    else { normalize_path(url); make_safe_url(url); }
                    free(url);
                }
                drop(c);
            }
            took[gijk][r] = (clock_ns() - start) / TIMES;
        }
    for (int k = 0; k < 2; k++) {
        qsort(took[k], (size_t)rounds, sizeof(double), by_size);
        printf("%-18s %-5s %7.0f ns (from %.0f to %.0f)\n", name, k ? "Gijk" : "C", took[k][rounds / 2], took[k][0], took[k][rounds - 1]);
    }
}

int main(int argc, char **argv) {
    prepare();
    if (argc > 1 && strcmp(argv[1], "speed") == 0) {
        const int rounds = argc > 2 ? atoi(argv[2]) : 31;
        speed("small request", "GET / HTTP/1.1\r\nHost: localhost\r\n", rounds);
        speed("browser request", kBrowser, rounds);
        return 0;
    }
    for (size_t i = 0; i < sizeof kCases / sizeof *kCases; i++) {
        compare(kCases[i], strlen(kCases[i]));
        compare_url(kCases[i]);
    }
    compare(kBrowser, strlen(kBrowser));
    random_requests(1000000);
    printf("no difference\n");
    return 0;
}
#endif
