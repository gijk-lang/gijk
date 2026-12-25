// Finds the ends of lines, and the starts and ends of blocks with ":". All three have no width.
#include "tree_sitter/alloc.h"
#include "tree_sitter/parser.h"

#include <string.h>

enum { NEWLINE, INDENT, DEDENT, NEVER };
enum { MAX_DEPTH = 200 };

typedef struct {
    uint16_t columns[MAX_DEPTH]; // how far the open blocks are to the right
    uint8_t depth;
} Scanner;

void *tree_sitter_gijk_external_scanner_create(void) { return ts_calloc(1, sizeof(Scanner)); }
void tree_sitter_gijk_external_scanner_destroy(void *payload) { ts_free(payload); }

unsigned tree_sitter_gijk_external_scanner_serialize(void *payload, char *buffer) {
    const Scanner *s = payload;
    const unsigned size = s->depth * (unsigned)sizeof s->columns[0];
    memcpy(buffer, s->columns, size);
    return size;
}

void tree_sitter_gijk_external_scanner_deserialize(void *payload, const char *buffer, unsigned length) {
    Scanner *s = payload;
    s->depth = (uint8_t)(length / sizeof s->columns[0]);
    if (length > 0) memcpy(s->columns, buffer, length);
}

// Steps over a block comment after its first "/". False when it is something else.
static bool comment(TSLexer *lexer) {
    if (lexer->lookahead != '*') return false;
    lexer->advance(lexer, false);
    for (unsigned depth = 1; depth > 0;) {
        if (lexer->eof(lexer)) return true;
        const int32_t c = lexer->lookahead;
        lexer->advance(lexer, false);
        if (c == '*' && lexer->lookahead == '/') {
            --depth;
            lexer->advance(lexer, false);
        } else if (c == '/' && lexer->lookahead == '*') {
            ++depth;
            lexer->advance(lexer, false);
        }
    }
    return true;
}

bool tree_sitter_gijk_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid) {
    Scanner *s = payload;
    if (valid[NEVER]) return false; // after a mistake, everything counts as valid
    if (!valid[NEWLINE] && !valid[INDENT] && !valid[DEDENT]) return false;

    lexer->mark_end(lexer);
    bool line_ended = false, code = false;
    uint32_t column = 0;
    while (!code) {
        const int32_t c = lexer->lookahead;
        if (lexer->eof(lexer)) {
            line_ended = true;
            column = 0;
            break;
        }
        if (c == '\n') {
            line_ended = true;
            column = 0;
            lexer->advance(lexer, false);
        } else if (c == ' ' || c == '\r' || c == '\t') {
            ++column;
            lexer->advance(lexer, false);
        } else if (c == '/') {
            const uint32_t start = column;
            lexer->advance(lexer, false);
            if (lexer->lookahead == '/') {
                while (!lexer->eof(lexer) && lexer->lookahead != '\n') lexer->advance(lexer, false);
            } else if (comment(lexer)) {
                while (lexer->lookahead == ' ' || lexer->lookahead == '\r') lexer->advance(lexer, false);
                if (!lexer->eof(lexer) && lexer->lookahead != '\n' && lexer->lookahead != '/') { // code behind a comment
                    column = start;
                    code = true;
                }
            } else {
                return false;
            }
        } else {
            code = true;
        }
    }

    const uint16_t block = s->depth > 0 ? s->columns[s->depth - 1] : 0;
    if (!line_ended) {
        if (!valid[NEWLINE] || lexer->lookahead != '}') return false;
        lexer->result_symbol = NEWLINE; // { return 1 }
        return true;
    }
    if (valid[INDENT]) {
        if (column <= block || column > UINT16_MAX || s->depth == MAX_DEPTH) return false;
        s->columns[s->depth++] = (uint16_t)column;
        lexer->result_symbol = INDENT;
        return true;
    }
    if (valid[NEWLINE]) {
        if (lexer->lookahead == '.') { // the next line goes on with ".name"
            lexer->advance(lexer, false);
            if (lexer->lookahead != '{') return false;
        }
        lexer->result_symbol = NEWLINE;
        return true;
    }
    if (column < block) {
        --s->depth;
        lexer->result_symbol = DEDENT;
        return true;
    }
    return false;
}
