/* Calls the Gijk parser from darkhttpd. The functions have the names, arguments and results of the original ones, so nothing
 * else in darkhttpd.c changes. NEW(x) is x, except in compare.c, which holds both parsers in one program. */
#include "request.h"
#ifndef NEW
#define NEW(name) name
#endif

static char *copy_part(const struct connection *conn, Part part) {
    return part.found ? split_string(conn->request, part.start, part.start + part.len) : NULL;
}

static int NEW(parse_request)(struct connection *conn) {
    const Request r = parse_request_bytes((const uint8_t *)conn->request, conn->request_length);
    conn->method = copy_part(conn, r.method);
    strntoupper(conn->method, r.method.len);
    conn->url = copy_part(conn, r.url);
    if (!r.ok) return 0;
    if (r.version_11) conn->conn_close = 0;
    if (r.connection != Connection_NotSaid) conn->conn_close = r.connection == Connection_Close;
    if (!want_keepalive) conn->conn_close = 1;
    conn->referer = copy_part(conn, r.referer);
    conn->user_agent = copy_part(conn, r.user_agent);
    conn->authorization = copy_part(conn, r.authorization);
    if (trusted_ip != NULL) conn->forwarded_for = copy_part(conn, r.forwarded_for);
    if (r.range_begin_given) { conn->range_begin_given = 1; conn->range_begin = (off_t)r.range_begin; }
    if (r.range_end_given) { conn->range_end_given = 1; conn->range_end = (off_t)r.range_end; }
    return 1;
}

/* `field` is "\nHost: " and such. The Gijk function wants the name in small letters and without the line break. */
static char *NEW(parse_field)(const struct connection *conn, const char *field) {
    uint8_t name[64];
    const size_t len = strlen(field + 1);
    assert(len <= sizeof name);
    for (size_t i = 0; i < len; i++) name[i] = (uint8_t)tolower((unsigned char)field[i + 1]);
    return copy_part(conn, request_field((const uint8_t *)conn->request, conn->request_length, name, len));
}

static char *NEW(urldecode)(const char *url) {
    char *out = xstrdup(url);
    out[decode_url((uint8_t *)out, strlen(out))] = '\0';
    return out;
}

static void NEW(normalize_path)(char *url) { url[without_host((uint8_t *)url, strlen(url))] = '\0'; }

static char *NEW(make_safe_url)(char *url) {
    size_t len;
    if (!safe_url((uint8_t *)url, strlen(url), &len)) return NULL;
    url[len] = '\0';
    return url;
}
