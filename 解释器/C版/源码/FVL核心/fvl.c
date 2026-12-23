#include "fvl.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void fvl_error_init(FvlError *error) {
    error->line = 0;
    error->message = NULL;
}

void fvl_error_free(FvlError *error) {
    clear_error_msg(&error->message);
    error->line = 0;
}

static bool fvl_error_set(FvlError *error, int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) formatted = strdup("unknown FVL error");
    clear_error_msg(&error->message);
    error->line = line;
    error->message = formatted;
    return false;
}

void fvl_layout_init(FvlLayout *layout) {
    memset(layout, 0, sizeof(*layout));
    arena_init(&layout->arena);
}

void fvl_layout_free(FvlLayout *layout) {
    arena_free(&layout->arena);
    memset(layout, 0, sizeof(*layout));
    arena_init(&layout->arena);
}

const FvlTone *fvl_find_tone(const FvlLayout *layout, const char *name) {
    for (size_t i = 0; i < layout->tone_count; i++) {
        if (str_eq_cstr(layout->tones[i].name, name)) return &layout->tones[i];
    }
    return NULL;
}

const FvlStyle *fvl_find_style(const FvlLayout *layout, const char *name) {
    for (size_t i = 0; i < layout->style_count; i++) {
        if (str_eq_cstr(layout->styles[i].name, name)) return &layout->styles[i];
    }
    return NULL;
}

const FvlElement *fvl_find_element(const FvlLayout *layout, const char *id) {
    for (size_t i = 0; i < layout->element_count; i++) {
        if (str_eq_cstr(layout->elements[i].id, id)) {
            return &layout->elements[i];
        }
    }
    return NULL;
}

/* --------------------------------------------------------------- FVL lexer */

typedef enum {
    FTOK_WORD,
    FTOK_NUMBER,
    FTOK_TEXT,
    FTOK_SYMBOL,
    FTOK_EOF
} FvlTokenKind;

typedef struct {
    FvlTokenKind kind;
    int line;
    Str text;
    int64_t number;
} FvlToken;

typedef struct {
    FvlToken *items;
    size_t count;
    size_t cap;
} FvlTokenVec;

static bool fvl_token_push(FvlTokenVec *tokens, FvlToken token) {
    if (tokens->count == tokens->cap) {
        size_t cap = tokens->cap == 0 ? 128 : tokens->cap * 2;
        FvlToken *next = realloc(tokens->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        tokens->items = next;
        tokens->cap = cap;
    }
    tokens->items[tokens->count++] = token;
    return true;
}

static bool fvl_is_word_start(uint32_t cp) {
    return cp_is_alpha(cp) || cp == '_';
}

static bool fvl_is_word_continue(uint32_t cp) {
    return cp_is_alnum(cp) || cp == '_';
}

static bool fvl_lex(Arena *arena, const char *source, size_t length,
                    FvlTokenVec *out, FvlError *error) {
    memset(out, 0, sizeof(*out));
    if (!utf8_valid(source, length)) {
        return fvl_error_set(error, 1, "source is not valid UTF-8");
    }
    size_t pos = 0;
    int line = 1;
    while (pos < length) {
        size_t before = pos;
        uint32_t cp = 0;
        if (utf8_next(source, length, &pos, &cp) == 0) {
            return fvl_error_set(error, line, "source is not valid UTF-8");
        }
        if (cp == '\n') {
            line++;
            continue;
        }
        if (cp_is_space(cp)) {
            continue;
        }
        if (cp == '#') {
            while (pos < length && source[pos] != '\n') pos++;
            continue;
        }
        if (cp == '"') {
            int start_line = line;
            Buf text;
            buf_init(&text);
            bool closed = false;
            while (pos < length) {
                uint32_t ch = 0;
                if (utf8_next(source, length, &pos, &ch) == 0) {
                    buf_free(&text);
                    return fvl_error_set(error, line,
                                         "source is not valid UTF-8");
                }
                if (ch == '"') {
                    closed = true;
                    break;
                }
                if (ch == '\n') break;
                if (ch == '\\') {
                    if (pos >= length) break;
                    uint32_t esc = 0;
                    if (utf8_next(source, length, &pos, &esc) == 0) {
                        buf_free(&text);
                        return fvl_error_set(error, line,
                                             "source is not valid UTF-8");
                    }
                    switch (esc) {
                        case 'n': buf_append_char(&text, '\n'); break;
                        case 't': buf_append_char(&text, '\t'); break;
                        case 'r': buf_append_char(&text, '\r'); break;
                        case '\\': buf_append_char(&text, '\\'); break;
                        case '"': buf_append_char(&text, '"'); break;
                        default: {
                            Buf shown;
                            buf_init(&shown);
                            buf_append_cp(&shown, esc);
                            bool ok = fvl_error_set(
                                error, start_line,
                                "unknown string escape '\\%s'",
                                shown.data == NULL ? "" : shown.data);
                            buf_free(&shown);
                            buf_free(&text);
                            return ok;
                        }
                    }
                    continue;
                }
                buf_append_cp(&text, ch);
            }
            if (!closed) {
                buf_free(&text);
                return fvl_error_set(error, start_line,
                                     "unterminated string literal");
            }
            FvlToken token = {0};
            token.kind = FTOK_TEXT;
            token.line = start_line;
            token.text = str_from_bytes(arena, text.data == NULL ? "" : text.data,
                                        text.len);
            buf_free(&text);
            fvl_token_push(out, token);
            continue;
        }
        if (cp >= '0' && cp <= '9') {
            size_t start = before;
            while (pos < length && source[pos] >= '0' && source[pos] <= '9') {
                pos++;
            }
            size_t next_pos = pos;
            uint32_t next_cp = 0;
            if (next_pos < length &&
                utf8_next(source, length, &next_pos, &next_cp) != 0 &&
                (cp_is_alpha(next_cp) || next_cp == '_')) {
                return fvl_error_set(error, line, "invalid number literal");
            }
            char *digits = arena_strndup(arena, source + start, pos - start);
            errno = 0;
            char *end = NULL;
            long long value = strtoll(digits, &end, 10);
            if (errno == ERANGE || end == digits || *end != '\0') {
                return fvl_error_set(error, line,
                                     "number literal is too large");
            }
            FvlToken token = {0};
            token.kind = FTOK_NUMBER;
            token.line = line;
            token.number = (int64_t)value;
            fvl_token_push(out, token);
            continue;
        }
        if (fvl_is_word_start(cp)) {
            size_t start = before;
            while (pos < length) {
                size_t p = pos;
                uint32_t next_cp = 0;
                if (utf8_next(source, length, &p, &next_cp) == 0 ||
                    !fvl_is_word_continue(next_cp)) break;
                pos = p;
            }
            FvlToken token = {0};
            token.kind = FTOK_WORD;
            token.line = line;
            token.text = str_from_bytes(arena, source + start, pos - start);
            fvl_token_push(out, token);
            continue;
        }
        bool pair = pos < length;
        char a = (char)cp;
        char b = pair ? source[pos] : '\0';
        if ((a == '=' && b == '=') || (a == '!' && b == '=') ||
            (a == '<' && b == '=') || (a == '>' && b == '=') ||
            (a == '&' && b == '&') || (a == '|' && b == '|')) {
            char symbol[2] = {a, b};
            FvlToken token = {0};
            token.kind = FTOK_SYMBOL;
            token.line = line;
            token.text = str_from_bytes(arena, symbol, 2);
            fvl_token_push(out, token);
            pos++;
            continue;
        }
        if (strchr("{}()[],=+-*/%<>!;", (int)a) != NULL && cp < 128) {
            char symbol[1] = {a};
            FvlToken token = {0};
            token.kind = FTOK_SYMBOL;
            token.line = line;
            token.text = str_from_bytes(arena, symbol, 1);
            fvl_token_push(out, token);
            continue;
        }
        Buf shown;
        buf_init(&shown);
        buf_append_cp(&shown, cp);
        bool ok = fvl_error_set(error, line, "unexpected character '%s'",
                                shown.data == NULL ? "" : shown.data);
        buf_free(&shown);
        return ok;
    }
    FvlToken eof = {0};
    eof.kind = FTOK_EOF;
    eof.line = line;
    fvl_token_push(out, eof);
    return true;
}

/* ----------------------------------------------------------- FVL AST/parser */

typedef enum {
    FEXPR_NUMBER,
    FEXPR_TEXT,
    FEXPR_BOOL,
    FEXPR_NONE,
    FEXPR_VAR,
    FEXPR_UNARY,
    FEXPR_BINARY,
    FEXPR_CALL
} FvlExprKind;

typedef struct FvlExpr FvlExpr;
typedef struct FvlStmt FvlStmt;

typedef struct {
    FvlStmt *items;
    size_t count;
} FvlStmtList;

struct FvlExpr {
    FvlExprKind kind;
    int line;
    int64_t number;
    Str text;
    Str op;
    bool boolean;
    FvlExpr *left;
    FvlExpr *right;
    Str name;
    FvlExpr **args;
    size_t argc;
};

typedef enum {
    FSTMT_LET,
    FSTMT_SET,
    FSTMT_IF,
    FSTMT_WHILE,
    FSTMT_FUNCTION,
    FSTMT_RETURN,
    FSTMT_EXPRESSION
} FvlStmtKind;

struct FvlStmt {
    FvlStmtKind kind;
    int line;
    Str name;
    FvlExpr *value;
    bool has_value;
    FvlStmtList then_body;
    FvlStmtList else_body;
    FvlStmtList body;
    Str *params;
    size_t param_count;
};

typedef struct {
    Str title;
    int64_t cols;
    int64_t rows;
    FvlStmtList body;
} FvlProgram;

typedef struct {
    unsigned char *items;
    size_t count;
    size_t cap;
    size_t item_size;
} FWorkVec;

static FWorkVec fwork_vec(size_t item_size) {
    FWorkVec vec = {0};
    vec.item_size = item_size;
    return vec;
}

static void *fwork_push(FWorkVec *vec) {
    if (vec->count == vec->cap) {
        size_t cap = vec->cap == 0 ? 16 : vec->cap * 2;
        unsigned char *next = realloc(vec->items, cap * vec->item_size);
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        vec->items = next;
        vec->cap = cap;
    }
    void *slot = vec->items + vec->count * vec->item_size;
    memset(slot, 0, vec->item_size);
    vec->count++;
    return slot;
}

static void *fwork_finish(Arena *arena, FWorkVec *vec) {
    void *result = NULL;
    if (vec->count > 0) {
        result = arena_memdup(arena, vec->items, vec->count * vec->item_size);
    }
    free(vec->items);
    memset(vec, 0, sizeof(*vec));
    return result;
}

typedef struct {
    FvlToken *items;
    size_t count;
    size_t pos;
    Arena *arena;
    FvlError *error;
} FvlParser;

static FvlToken *fvl_peek(FvlParser *parser) {
    if (parser->pos < parser->count) return &parser->items[parser->pos];
    return &parser->items[parser->count - 1];
}

static FvlToken fvl_bump(FvlParser *parser) {
    FvlToken tok = *fvl_peek(parser);
    if (parser->pos + 1 < parser->count) parser->pos++;
    return tok;
}

static bool fvl_at_eof(FvlParser *parser) {
    return fvl_peek(parser)->kind == FTOK_EOF;
}

static bool fvl_at_word(FvlParser *parser, const char *word) {
    FvlToken *tok = fvl_peek(parser);
    return tok->kind == FTOK_WORD && str_eq_cstr(tok->text, word);
}

static bool fvl_at_symbol(FvlParser *parser, const char *symbol) {
    FvlToken *tok = fvl_peek(parser);
    return tok->kind == FTOK_SYMBOL && str_eq_cstr(tok->text, symbol);
}

static bool fvl_eat_word(FvlParser *parser, const char *word) {
    if (fvl_at_word(parser, word)) {
        fvl_bump(parser);
        return true;
    }
    return false;
}

static bool fvl_eat_symbol(FvlParser *parser, const char *symbol) {
    if (fvl_at_symbol(parser, symbol)) {
        fvl_bump(parser);
        return true;
    }
    return false;
}

static void fvl_describe(Buf *out, FvlToken *tok) {
    switch (tok->kind) {
        case FTOK_WORD:
            buf_append_char(out, '\'');
            buf_append_bytes(out, tok->text.data, tok->text.len);
            buf_append_char(out, '\'');
            break;
        case FTOK_NUMBER:
            buf_printf(out, "%" PRId64, tok->number);
            break;
        case FTOK_TEXT:
            buf_append_cstr(out, "a string");
            break;
        case FTOK_SYMBOL:
            buf_append_char(out, '\'');
            buf_append_bytes(out, tok->text.data, tok->text.len);
            buf_append_char(out, '\'');
            break;
        case FTOK_EOF:
            buf_append_cstr(out, "end of file");
            break;
    }
}

static bool fvl_parser_error(FvlParser *parser, int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) formatted = strdup("unknown FVL parse error");
    clear_error_msg(&parser->error->message);
    parser->error->line = line;
    parser->error->message = formatted;
    return false;
}

static int fvl_line(FvlParser *parser) {
    return fvl_peek(parser)->line;
}

static bool fvl_expect_symbol(FvlParser *parser, const char *symbol,
                              const char *context) {
    if (fvl_at_symbol(parser, symbol)) {
        fvl_bump(parser);
        return true;
    }
    Buf found;
    buf_init(&found);
    fvl_describe(&found, fvl_peek(parser));
    bool result = fvl_parser_error(parser, fvl_line(parser),
                                   "expected '%s' %s, found %s", symbol, context,
                                   found.data == NULL ? "" : found.data);
    buf_free(&found);
    return result;
}

static bool fvl_expect_name(FvlParser *parser, const char *context, Str *out) {
    FvlToken *tok = fvl_peek(parser);
    if (tok->kind == FTOK_WORD) {
        *out = fvl_bump(parser).text;
        return true;
    }
    Buf found;
    buf_init(&found);
    fvl_describe(&found, tok);
    bool result = fvl_parser_error(parser, tok->line,
                                   "expected a name %s, found %s", context,
                                   found.data == NULL ? "" : found.data);
    buf_free(&found);
    return result;
}

static bool fvl_expect_int(FvlParser *parser, const char *context,
                           int64_t *out) {
    FvlToken *tok = fvl_peek(parser);
    if (tok->kind == FTOK_NUMBER) {
        *out = fvl_bump(parser).number;
        return true;
    }
    Buf found;
    buf_init(&found);
    fvl_describe(&found, tok);
    bool result = fvl_parser_error(parser, tok->line,
                                   "expected an integer %s, found %s", context,
                                   found.data == NULL ? "" : found.data);
    buf_free(&found);
    return result;
}

static bool fvl_expect_text(FvlParser *parser, const char *context, Str *out) {
    FvlToken *tok = fvl_peek(parser);
    if (tok->kind == FTOK_TEXT) {
        *out = fvl_bump(parser).text;
        return true;
    }
    Buf found;
    buf_init(&found);
    fvl_describe(&found, tok);
    bool result = fvl_parser_error(parser, tok->line,
                                   "expected a string %s, found %s", context,
                                   found.data == NULL ? "" : found.data);
    buf_free(&found);
    return result;
}

static FvlExpr *fvl_make_expr(Arena *arena, FvlExprKind kind, int line) {
    FvlExpr *expr = arena_alloc(arena, sizeof(*expr));
    expr->kind = kind;
    expr->line = line;
    return expr;
}

static FvlStmt *fvl_make_stmt(Arena *arena, FvlStmtKind kind, int line) {
    FvlStmt *stmt = arena_alloc(arena, sizeof(*stmt));
    stmt->kind = kind;
    stmt->line = line;
    return stmt;
}

static bool fvl_parse_expr(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_stmt(FvlParser *parser, FvlStmt **out);

static bool fvl_parse_block(FvlParser *parser, FvlStmtList *out) {
    if (!fvl_expect_symbol(parser, "{", "to open a block")) return false;
    FWorkVec body = fwork_vec(sizeof(FvlStmt));
    while (!fvl_at_symbol(parser, "}")) {
        if (fvl_at_eof(parser)) {
            free(body.items);
            return fvl_parser_error(parser, fvl_line(parser),
                                    "unterminated block: expected '}'");
        }
        FvlStmt *stmt = NULL;
        if (!fvl_parse_stmt(parser, &stmt)) {
            free(body.items);
            return false;
        }
        *(FvlStmt *)fwork_push(&body) = *stmt;
    }
    fvl_bump(parser);
    out->count = body.count;
    out->items = fwork_finish(parser->arena, &body);
    return true;
}

static bool fvl_parse_stmt(FvlParser *parser, FvlStmt **out) {
    int line = fvl_line(parser);
    if (fvl_eat_word(parser, "let")) {
        Str name = {0};
        if (!fvl_expect_name(parser, "after 'let'", &name)) return false;
        if (!fvl_expect_symbol(parser, "=", "after the variable name")) {
            return false;
        }
        FvlExpr *value = NULL;
        if (!fvl_parse_expr(parser, &value)) return false;
        if (!fvl_expect_symbol(parser, ";", "after the let statement")) {
            return false;
        }
        FvlStmt *stmt = fvl_make_stmt(parser->arena, FSTMT_LET, line);
        stmt->name = name;
        stmt->value = value;
        *out = stmt;
        return true;
    }
    if (fvl_eat_word(parser, "set")) {
        Str name = {0};
        if (!fvl_expect_name(parser, "after 'set'", &name)) return false;
        if (!fvl_expect_symbol(parser, "=", "after the variable name")) {
            return false;
        }
        FvlExpr *value = NULL;
        if (!fvl_parse_expr(parser, &value)) return false;
        if (!fvl_expect_symbol(parser, ";", "after the set statement")) {
            return false;
        }
        FvlStmt *stmt = fvl_make_stmt(parser->arena, FSTMT_SET, line);
        stmt->name = name;
        stmt->value = value;
        *out = stmt;
        return true;
    }
    if (fvl_eat_word(parser, "if")) {
        FvlExpr *cond = NULL;
        if (!fvl_parse_expr(parser, &cond)) return false;
        FvlStmtList then_body = {0};
        if (!fvl_parse_block(parser, &then_body)) return false;
        FvlStmtList else_body = {0};
        if (fvl_eat_word(parser, "else")) {
            if (fvl_at_word(parser, "if")) {
                FvlStmt *nested = NULL;
                if (!fvl_parse_stmt(parser, &nested)) return false;
                FvlStmt *items = arena_alloc(parser->arena, sizeof(*items));
                *items = *nested;
                else_body.items = items;
                else_body.count = 1;
            } else if (!fvl_parse_block(parser, &else_body)) {
                return false;
            }
        }
        FvlStmt *stmt = fvl_make_stmt(parser->arena, FSTMT_IF, line);
        stmt->value = cond;
        stmt->then_body = then_body;
        stmt->else_body = else_body;
        *out = stmt;
        return true;
    }
    if (fvl_eat_word(parser, "while")) {
        FvlExpr *cond = NULL;
        if (!fvl_parse_expr(parser, &cond)) return false;
        FvlStmtList body = {0};
        if (!fvl_parse_block(parser, &body)) return false;
        FvlStmt *stmt = fvl_make_stmt(parser->arena, FSTMT_WHILE, line);
        stmt->value = cond;
        stmt->body = body;
        *out = stmt;
        return true;
    }
    if (fvl_eat_word(parser, "fn")) {
        Str name = {0};
        if (!fvl_expect_name(parser, "after 'fn'", &name)) return false;
        if (!fvl_expect_symbol(parser, "(", "after the function name")) {
            return false;
        }
        FWorkVec params = fwork_vec(sizeof(Str));
        if (!fvl_at_symbol(parser, ")")) {
            for (;;) {
                Str param = {0};
                if (!fvl_expect_name(parser, "as a parameter", &param)) {
                    free(params.items);
                    return false;
                }
                *(Str *)fwork_push(&params) = param;
                if (fvl_eat_symbol(parser, ",")) continue;
                break;
            }
        }
        if (!fvl_expect_symbol(parser, ")", "to close the parameter list")) {
            free(params.items);
            return false;
        }
        FvlStmtList body = {0};
        if (!fvl_parse_block(parser, &body)) {
            free(params.items);
            return false;
        }
        FvlStmt *stmt = fvl_make_stmt(parser->arena, FSTMT_FUNCTION, line);
        stmt->name = name;
        size_t param_count = params.count;
        stmt->params = fwork_finish(parser->arena, &params);
        stmt->param_count = param_count;
        stmt->body = body;
        *out = stmt;
        return true;
    }
    if (fvl_eat_word(parser, "return")) {
        FvlExpr *value = NULL;
        bool has_value = false;
        if (!fvl_at_symbol(parser, ";")) {
            if (!fvl_parse_expr(parser, &value)) return false;
            has_value = true;
        }
        if (!fvl_expect_symbol(parser, ";", "after the return statement")) {
            return false;
        }
        FvlStmt *stmt = fvl_make_stmt(parser->arena, FSTMT_RETURN, line);
        stmt->value = value;
        stmt->has_value = has_value;
        *out = stmt;
        return true;
    }
    FvlExpr *value = NULL;
    if (!fvl_parse_expr(parser, &value)) return false;
    if (!fvl_expect_symbol(parser, ";", "after the expression statement")) {
        return false;
    }
    FvlStmt *stmt = fvl_make_stmt(parser->arena, FSTMT_EXPRESSION, line);
    stmt->value = value;
    *out = stmt;
    return true;
}

static bool fvl_parse_or(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_and(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_equality(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_comparison(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_additive(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_multiplicative(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_unary(FvlParser *parser, FvlExpr **out);
static bool fvl_parse_primary(FvlParser *parser, FvlExpr **out);

static bool fvl_parse_expr(FvlParser *parser, FvlExpr **out) {
    return fvl_parse_or(parser, out);
}

static FvlExpr *fvl_binary(FvlParser *parser, int line, const char *op,
                           FvlExpr *left, FvlExpr *right) {
    FvlExpr *expr = fvl_make_expr(parser->arena, FEXPR_BINARY, line);
    expr->op = str_from_cstr(parser->arena, op);
    expr->left = left;
    expr->right = right;
    return expr;
}

static bool fvl_parse_or(FvlParser *parser, FvlExpr **out) {
    int line = fvl_line(parser);
    FvlExpr *left = NULL;
    if (!fvl_parse_and(parser, &left)) return false;
    while (fvl_eat_symbol(parser, "||")) {
        FvlExpr *right = NULL;
        if (!fvl_parse_and(parser, &right)) return false;
        left = fvl_binary(parser, line, "||", left, right);
    }
    *out = left;
    return true;
}

static bool fvl_parse_and(FvlParser *parser, FvlExpr **out) {
    int line = fvl_line(parser);
    FvlExpr *left = NULL;
    if (!fvl_parse_equality(parser, &left)) return false;
    while (fvl_eat_symbol(parser, "&&")) {
        FvlExpr *right = NULL;
        if (!fvl_parse_equality(parser, &right)) return false;
        left = fvl_binary(parser, line, "&&", left, right);
    }
    *out = left;
    return true;
}

static bool fvl_parse_equality(FvlParser *parser, FvlExpr **out) {
    int line = fvl_line(parser);
    FvlExpr *left = NULL;
    if (!fvl_parse_comparison(parser, &left)) return false;
    for (;;) {
        const char *op = NULL;
        if (fvl_eat_symbol(parser, "==")) op = "==";
        else if (fvl_eat_symbol(parser, "!=")) op = "!=";
        else break;
        FvlExpr *right = NULL;
        if (!fvl_parse_comparison(parser, &right)) return false;
        left = fvl_binary(parser, line, op, left, right);
    }
    *out = left;
    return true;
}

static bool fvl_parse_comparison(FvlParser *parser, FvlExpr **out) {
    int line = fvl_line(parser);
    FvlExpr *left = NULL;
    if (!fvl_parse_additive(parser, &left)) return false;
    for (;;) {
        const char *op = NULL;
        if (fvl_eat_symbol(parser, "<=")) op = "<=";
        else if (fvl_eat_symbol(parser, "<")) op = "<";
        else if (fvl_eat_symbol(parser, ">=")) op = ">=";
        else if (fvl_eat_symbol(parser, ">")) op = ">";
        else break;
        FvlExpr *right = NULL;
        if (!fvl_parse_additive(parser, &right)) return false;
        left = fvl_binary(parser, line, op, left, right);
    }
    *out = left;
    return true;
}

static bool fvl_parse_additive(FvlParser *parser, FvlExpr **out) {
    int line = fvl_line(parser);
    FvlExpr *left = NULL;
    if (!fvl_parse_multiplicative(parser, &left)) return false;
    for (;;) {
        const char *op = NULL;
        if (fvl_eat_symbol(parser, "+")) op = "+";
        else if (fvl_eat_symbol(parser, "-")) op = "-";
        else break;
        FvlExpr *right = NULL;
        if (!fvl_parse_multiplicative(parser, &right)) return false;
        left = fvl_binary(parser, line, op, left, right);
    }
    *out = left;
    return true;
}

static bool fvl_parse_multiplicative(FvlParser *parser, FvlExpr **out) {
    int line = fvl_line(parser);
    FvlExpr *left = NULL;
    if (!fvl_parse_unary(parser, &left)) return false;
    for (;;) {
        const char *op = NULL;
        if (fvl_eat_symbol(parser, "*")) op = "*";
        else if (fvl_eat_symbol(parser, "/")) op = "/";
        else if (fvl_eat_symbol(parser, "%")) op = "%";
        else break;
        FvlExpr *right = NULL;
        if (!fvl_parse_unary(parser, &right)) return false;
        left = fvl_binary(parser, line, op, left, right);
    }
    *out = left;
    return true;
}

static bool fvl_parse_unary(FvlParser *parser, FvlExpr **out) {
    int line = fvl_line(parser);
    const char *op = NULL;
    if (fvl_eat_symbol(parser, "-")) {
        op = "-";
    } else if (fvl_eat_symbol(parser, "!")) {
        op = "!";
    }
    if (op != NULL) {
        FvlExpr *inner = NULL;
        if (!fvl_parse_unary(parser, &inner)) return false;
        FvlExpr *expr = fvl_make_expr(parser->arena, FEXPR_UNARY, line);
        expr->op = str_from_cstr(parser->arena, op);
        expr->left = inner;
        *out = expr;
        return true;
    }
    return fvl_parse_primary(parser, out);
}

static bool fvl_parse_primary(FvlParser *parser, FvlExpr **out) {
    FvlToken tok = *fvl_peek(parser);
    int line = tok.line;
    if (tok.kind == FTOK_NUMBER) {
        fvl_bump(parser);
        FvlExpr *expr = fvl_make_expr(parser->arena, FEXPR_NUMBER, line);
        expr->number = tok.number;
        *out = expr;
        return true;
    }
    if (tok.kind == FTOK_TEXT) {
        fvl_bump(parser);
        FvlExpr *expr = fvl_make_expr(parser->arena, FEXPR_TEXT, line);
        expr->text = tok.text;
        *out = expr;
        return true;
    }
    if (tok.kind == FTOK_SYMBOL && str_eq_cstr(tok.text, "(")) {
        fvl_bump(parser);
        FvlExpr *inner = NULL;
        if (!fvl_parse_expr(parser, &inner)) return false;
        if (!fvl_expect_symbol(parser, ")",
                               "to close the parenthesised expression")) {
            return false;
        }
        *out = inner;
        return true;
    }
    if (tok.kind == FTOK_WORD) {
        fvl_bump(parser);
        if (str_eq_cstr(tok.text, "true") || str_eq_cstr(tok.text, "false") ||
            str_eq_cstr(tok.text, "none")) {
            FvlExpr *expr;
            if (str_eq_cstr(tok.text, "none")) {
                expr = fvl_make_expr(parser->arena, FEXPR_NONE, line);
            } else {
                expr = fvl_make_expr(parser->arena, FEXPR_BOOL, line);
                expr->boolean = str_eq_cstr(tok.text, "true");
            }
            *out = expr;
            return true;
        }
        if (fvl_at_symbol(parser, "(")) {
            fvl_bump(parser);
            FWorkVec args = fwork_vec(sizeof(FvlExpr *));
            if (!fvl_at_symbol(parser, ")")) {
                for (;;) {
                    FvlExpr *arg = NULL;
                    if (!fvl_parse_expr(parser, &arg)) {
                        free(args.items);
                        return false;
                    }
                    *(FvlExpr **)fwork_push(&args) = arg;
                    if (fvl_eat_symbol(parser, ",")) continue;
                    break;
                }
            }
            if (!fvl_expect_symbol(parser, ")", "to close the function call")) {
                free(args.items);
                return false;
            }
            FvlExpr *expr = fvl_make_expr(parser->arena, FEXPR_CALL, line);
            expr->name = tok.text;
            expr->argc = args.count;
            expr->args = fwork_finish(parser->arena, &args);
            *out = expr;
            return true;
        }
        FvlExpr *expr = fvl_make_expr(parser->arena, FEXPR_VAR, line);
        expr->text = tok.text;
        *out = expr;
        return true;
    }
    Buf found;
    buf_init(&found);
    fvl_describe(&found, &tok);
    bool result = fvl_parser_error(parser, line,
                                   "expected an expression, found %s",
                                   found.data == NULL ? "" : found.data);
    buf_free(&found);
    return result;
}

static bool fvl_parse_program(FvlParser *parser, FvlProgram *out) {
    if (!fvl_at_word(parser, "sheet")) {
        Buf found;
        buf_init(&found);
        fvl_describe(&found, fvl_peek(parser));
        bool result = fvl_parser_error(
            parser, fvl_line(parser),
            "expected 'sheet \"name\" width height;' at the start of the program, found %s",
            found.data == NULL ? "" : found.data);
        buf_free(&found);
        return result;
    }
    int sheet_line = fvl_line(parser);
    fvl_bump(parser);
    Str title = {0};
    if (!fvl_expect_text(parser, "after 'sheet'", &title)) return false;
    int64_t cols = 0, rows = 0;
    if (!fvl_expect_int(parser, "after the sheet title", &cols)) return false;
    if (!fvl_expect_int(parser, "after the sheet width", &rows)) return false;
    if (!fvl_expect_symbol(parser, ";", "after the sheet declaration")) {
        return false;
    }
    if (cols <= 0 || rows <= 0) {
        return fvl_parser_error(parser, sheet_line,
                                "sheet width and height must be positive");
    }
    FWorkVec body = fwork_vec(sizeof(FvlStmt));
    while (!fvl_at_eof(parser)) {
        FvlStmt *stmt = NULL;
        if (!fvl_parse_stmt(parser, &stmt)) {
            free(body.items);
            return false;
        }
        *(FvlStmt *)fwork_push(&body) = *stmt;
    }
    out->title = title;
    out->cols = cols;
    out->rows = rows;
    out->body.count = body.count;
    out->body.items = fwork_finish(parser->arena, &body);
    return true;
}

/* ------------------------------------------------------------- FVL values */

typedef enum {
    FVAL_NUMBER,
    FVAL_TEXT,
    FVAL_BOOL,
    FVAL_NONE
} FvlValueKind;

typedef struct {
    FvlValueKind kind;
    int64_t number;
    Str text;
    bool boolean;
} FvlValue;

static FvlValue fval_number(int64_t number) {
    FvlValue value = {0};
    value.kind = FVAL_NUMBER;
    value.number = number;
    return value;
}

static FvlValue fval_text(Str text) {
    FvlValue value = {0};
    value.kind = FVAL_TEXT;
    value.text = text;
    return value;
}

static FvlValue fval_bool(bool boolean) {
    FvlValue value = {0};
    value.kind = FVAL_BOOL;
    value.boolean = boolean;
    return value;
}

static FvlValue fval_none(void) {
    FvlValue value = {0};
    value.kind = FVAL_NONE;
    return value;
}

static const char *fval_kind_name(const FvlValue *value) {
    switch (value->kind) {
        case FVAL_NUMBER: return "number";
        case FVAL_TEXT: return "text";
        case FVAL_BOOL: return "boolean";
        case FVAL_NONE: return "none";
    }
    return "none";
}

typedef struct {
    Str name;
    FvlValue value;
} FvlBinding;

typedef struct {
    FvlBinding *items;
    size_t count;
    size_t cap;
} FvlScope;

typedef struct {
    FvlScope *items;
    size_t count;
    size_t cap;
} FvlScopes;

typedef struct {
    Str name;
    Str *params;
    size_t param_count;
    FvlStmtList body;
} FvlFunction;

typedef struct {
    Arena *arena;
    FvlError *error;
    FvlTone *tones;
    size_t tone_count;
    size_t tone_cap;
    FvlStyle *styles;
    size_t style_count;
    size_t style_cap;
    FvlElement *elements;
    size_t element_count;
    size_t element_cap;
    FvlWire *wires;
    size_t wire_count;
    size_t wire_cap;
    FvlFunction **functions;
    size_t function_count;
    size_t function_cap;
    FvlScopes scopes;
    uint64_t steps;
    size_t depth;
} FvlState;

typedef struct {
    bool is_return;
    FvlValue value;
} FvlFlow;

static bool fvl_state_error(FvlState *state, int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) formatted = strdup("unknown FVL runtime error");
    clear_error_msg(&state->error->message);
    state->error->line = line;
    state->error->message = formatted;
    return false;
}

static bool fvl_tick(FvlState *state, int line) {
    state->steps++;
    if (state->steps > UINT64_C(5000000)) {
        return fvl_state_error(
            state, line, "step limit exceeded (possible infinite loop)");
    }
    return true;
}

static void fvl_scope_push(FvlScopes *scopes) {
    if (scopes->count == scopes->cap) {
        size_t cap = scopes->cap == 0 ? 8 : scopes->cap * 2;
        FvlScope *next = realloc(scopes->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        scopes->items = next;
        scopes->cap = cap;
    }
    memset(&scopes->items[scopes->count], 0, sizeof(FvlScope));
    scopes->count++;
}

static void fvl_scope_pop(FvlScopes *scopes) {
    FvlScope *scope = &scopes->items[--scopes->count];
    free(scope->items);
    memset(scope, 0, sizeof(*scope));
}

static void fvl_scopes_free(FvlScopes *scopes) {
    while (scopes->count > 0) fvl_scope_pop(scopes);
    free(scopes->items);
    scopes->items = NULL;
    scopes->cap = 0;
}

static bool fvl_scope_contains(FvlScope *scope, Str name) {
    for (size_t i = 0; i < scope->count; i++) {
        if (str_eq(scope->items[i].name, name)) return true;
    }
    return false;
}

static void fvl_scope_insert(FvlScope *scope, Str name, FvlValue value) {
    for (size_t i = 0; i < scope->count; i++) {
        if (str_eq(scope->items[i].name, name)) {
            scope->items[i].value = value;
            return;
        }
    }
    if (scope->count == scope->cap) {
        size_t cap = scope->cap == 0 ? 8 : scope->cap * 2;
        FvlBinding *next = realloc(scope->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        scope->items = next;
        scope->cap = cap;
    }
    scope->items[scope->count].name = name;
    scope->items[scope->count].value = value;
    scope->count++;
}

static FvlBinding *fvl_lookup(FvlScopes *scopes, Str name) {
    for (size_t i = scopes->count; i > 0; i--) {
        FvlScope *scope = &scopes->items[i - 1];
        for (size_t j = scope->count; j > 0; j--) {
            if (str_eq(scope->items[j - 1].name, name)) {
                return &scope->items[j - 1];
            }
        }
    }
    return NULL;
}

static FvlFunction *fvl_find_function(FvlState *state, Str name) {
    for (size_t i = 0; i < state->function_count; i++) {
        if (str_eq(state->functions[i]->name, name)) return state->functions[i];
    }
    return NULL;
}

static bool fvl_expect_bool(FvlState *state, FvlValue value, int line,
                            const char *context, bool *out) {
    if (value.kind == FVAL_BOOL) {
        *out = value.boolean;
        return true;
    }
    return fvl_state_error(state, line,
                           "%s expects a boolean, got %s", context,
                           fval_kind_name(&value));
}

static bool fvl_exec_stmts(FvlState *state, FvlStmtList stmts, FvlFlow *flow);
static bool fvl_eval(FvlState *state, FvlExpr *expr, FvlValue *out);
static bool fvl_call(FvlState *state, Str name, FvlValue *args, size_t argc,
                     int line, FvlValue *out);

static bool fvl_exec_scoped(FvlState *state, FvlStmtList stmts, FvlFlow *flow) {
    fvl_scope_push(&state->scopes);
    bool ok = fvl_exec_stmts(state, stmts, flow);
    fvl_scope_pop(&state->scopes);
    return ok;
}

static bool fvl_exec_stmt(FvlState *state, FvlStmt *stmt, FvlFlow *flow) {
    *flow = (FvlFlow){0};
    if (!fvl_tick(state, stmt->line)) return false;
    FvlValue value;
    switch (stmt->kind) {
        case FSTMT_LET:
            if (!fvl_eval(state, stmt->value, &value)) return false;
            {
                FvlScope *scope = &state->scopes.items[state->scopes.count - 1];
                if (fvl_scope_contains(scope, stmt->name)) {
                    return fvl_state_error(
                        state, stmt->line,
                        "variable '%.*s' is already declared in this scope",
                        (int)stmt->name.len, stmt->name.data);
                }
                fvl_scope_insert(scope, stmt->name, value);
            }
            return true;
        case FSTMT_SET:
            if (!fvl_eval(state, stmt->value, &value)) return false;
            {
                FvlBinding *binding = fvl_lookup(&state->scopes, stmt->name);
                if (binding == NULL) {
                    return fvl_state_error(
                        state, stmt->line,
                        "cannot assign to undefined variable '%.*s'",
                        (int)stmt->name.len, stmt->name.data);
                }
                binding->value = value;
            }
            return true;
        case FSTMT_IF:
            if (!fvl_eval(state, stmt->value, &value)) return false;
            {
                bool truth = false;
                if (!fvl_expect_bool(state, value, stmt->line, "'if' condition",
                                     &truth)) return false;
                FvlStmtList body = truth ? stmt->then_body : stmt->else_body;
                if (body.count == 0) return true;
                return fvl_exec_scoped(state, body, flow);
            }
        case FSTMT_WHILE:
            for (;;) {
                if (!fvl_eval(state, stmt->value, &value)) return false;
                bool truth = false;
                if (!fvl_expect_bool(state, value, stmt->line,
                                     "'while' condition", &truth)) return false;
                if (!truth) break;
                FvlFlow body_flow = {0};
                if (!fvl_exec_scoped(state, stmt->body, &body_flow)) {
                    return false;
                }
                if (body_flow.is_return) {
                    *flow = body_flow;
                    return true;
                }
            }
            return true;
        case FSTMT_FUNCTION:
            if (fvl_find_function(state, stmt->name) != NULL) {
                return fvl_state_error(
                    state, stmt->line, "function '%.*s' is already defined",
                    (int)stmt->name.len, stmt->name.data);
            }
            {
                FvlFunction *function = arena_alloc(state->arena,
                                                    sizeof(*function));
                function->name = stmt->name;
                function->params = stmt->params;
                function->param_count = stmt->param_count;
                function->body = stmt->body;
                if (state->function_count == state->function_cap) {
                    size_t cap = state->function_cap == 0 ? 16 : state->function_cap * 2;
                    FvlFunction **next = realloc(state->functions,
                                                cap * sizeof(*next));
                    if (next == NULL) {
                        fprintf(stderr, "Flux: slut på minne\n");
                        exit(1);
                    }
                    state->functions = next;
                    state->function_cap = cap;
                }
                state->functions[state->function_count++] = function;
            }
            return true;
        case FSTMT_RETURN:
            value = fval_none();
            if (stmt->has_value && !fvl_eval(state, stmt->value, &value)) {
                return false;
            }
            flow->is_return = true;
            flow->value = value;
            return true;
        case FSTMT_EXPRESSION:
            return fvl_eval(state, stmt->value, &value);
    }
    return fvl_state_error(state, stmt->line, "unknown statement");
}

static bool fvl_exec_stmts(FvlState *state, FvlStmtList stmts, FvlFlow *flow) {
    *flow = (FvlFlow){0};
    for (size_t i = 0; i < stmts.count; i++) {
        FvlFlow current = {0};
        if (!fvl_exec_stmt(state, &stmts.items[i], &current)) return false;
        if (current.is_return) {
            *flow = current;
            return true;
        }
    }
    return true;
}

static FvlValue fvl_string_concat(FvlState *state, FvlValue left,
                                  FvlValue right, int line, bool *ok) {
    (void)line;
    *ok = true;
    return fval_text(str_concat(state->arena, left.text, right.text));
}

static bool fvl_eval_binary(FvlState *state, const char *op, FvlExpr *left,
                            FvlExpr *right, int line, FvlValue *out) {
    FvlValue a, b;
    if (strcmp(op, "||") == 0 || strcmp(op, "&&") == 0) {
        if (!fvl_eval(state, left, &a)) return false;
        bool truth = false;
        if (!fvl_expect_bool(state, a, line, strcmp(op, "||") == 0
                             ? "'||'" : "'&&'", &truth)) return false;
        if (strcmp(op, "||") == 0 && truth) {
            *out = fval_bool(true);
            return true;
        }
        if (strcmp(op, "&&") == 0 && !truth) {
            *out = fval_bool(false);
            return true;
        }
        if (!fvl_eval(state, right, &b)) return false;
        if (!fvl_expect_bool(state, b, line, strcmp(op, "||") == 0
                             ? "'||'" : "'&&'", &truth)) return false;
        *out = fval_bool(truth);
        return true;
    }
    if (!fvl_eval(state, left, &a) || !fvl_eval(state, right, &b)) return false;
    if (strcmp(op, "==") == 0 || strcmp(op, "!=") == 0) {
        bool equal = false;
        if (a.kind == b.kind) {
            switch (a.kind) {
                case FVAL_NUMBER: equal = a.number == b.number; break;
                case FVAL_TEXT: equal = str_eq(a.text, b.text); break;
                case FVAL_BOOL: equal = a.boolean == b.boolean; break;
                case FVAL_NONE: equal = true; break;
            }
        }
        *out = fval_bool(strcmp(op, "==") == 0 ? equal : !equal);
        return true;
    }
    if (strcmp(op, "<") == 0 || strcmp(op, "<=") == 0 ||
        strcmp(op, ">") == 0 || strcmp(op, ">=") == 0) {
        if (a.kind != FVAL_NUMBER || b.kind != FVAL_NUMBER) {
            return fvl_state_error(
                state, line,
                "operator '%s' expects two numbers, got %s and %s", op,
                fval_kind_name(&a), fval_kind_name(&b));
        }
        bool result = strcmp(op, "<") == 0 ? a.number < b.number
                    : strcmp(op, "<=") == 0 ? a.number <= b.number
                    : strcmp(op, ">") == 0 ? a.number > b.number
                    : a.number >= b.number;
        *out = fval_bool(result);
        return true;
    }
    if (strcmp(op, "+") == 0) {
        if (a.kind == FVAL_NUMBER && b.kind == FVAL_NUMBER) {
            int64_t result;
            if (__builtin_add_overflow(a.number, b.number, &result)) {
                return fvl_state_error(state, line, "number overflow");
            }
            *out = fval_number(result);
            return true;
        }
        if (a.kind == FVAL_TEXT && b.kind == FVAL_TEXT) {
            bool ok = true;
            *out = fvl_string_concat(state, a, b, line, &ok);
            return ok;
        }
        return fvl_state_error(
            state, line,
            "operator '+' expects two numbers or two texts, got %s and %s",
            fval_kind_name(&a), fval_kind_name(&b));
    }
    if (strcmp(op, "-") == 0 || strcmp(op, "*") == 0 ||
        strcmp(op, "/") == 0 || strcmp(op, "%") == 0) {
        if (a.kind != FVAL_NUMBER || b.kind != FVAL_NUMBER) {
            return fvl_state_error(
                state, line,
                "operator '%s' expects two numbers, got %s and %s", op,
                fval_kind_name(&a), fval_kind_name(&b));
        }
        int64_t result = 0;
        bool overflow = false;
        if (strcmp(op, "-") == 0) {
            overflow = __builtin_sub_overflow(a.number, b.number, &result);
        } else if (strcmp(op, "*") == 0) {
            overflow = __builtin_mul_overflow(a.number, b.number, &result);
        } else {
            if (b.number == 0) {
                return fvl_state_error(state, line, "division by zero");
            }
            if (a.number == INT64_MIN && b.number == -1) {
                overflow = true;
            } else if (strcmp(op, "/") == 0) {
                result = a.number / b.number;
            } else {
                result = a.number % b.number;
            }
        }
        if (overflow) {
            return fvl_state_error(state, line, "number overflow");
        }
        *out = fval_number(result);
        return true;
    }
    return fvl_state_error(state, line, "unknown operator '%s'", op);
}

static bool fvl_eval(FvlState *state, FvlExpr *expr, FvlValue *out) {
    if (!fvl_tick(state, expr->line)) return false;
    switch (expr->kind) {
        case FEXPR_NUMBER: *out = fval_number(expr->number); return true;
        case FEXPR_TEXT: *out = fval_text(expr->text); return true;
        case FEXPR_BOOL: *out = fval_bool(expr->boolean); return true;
        case FEXPR_NONE: *out = fval_none(); return true;
        case FEXPR_VAR: {
            FvlBinding *binding = fvl_lookup(&state->scopes, expr->text);
            if (binding == NULL) {
                return fvl_state_error(
                    state, expr->line, "undefined variable '%.*s'",
                    (int)expr->text.len, expr->text.data);
            }
            *out = binding->value;
            return true;
        }
        case FEXPR_UNARY: {
            FvlValue inner;
            if (!fvl_eval(state, expr->left, &inner)) return false;
            if (str_eq_cstr(expr->op, "-")) {
                if (inner.kind != FVAL_NUMBER) {
                    return fvl_state_error(
                        state, expr->line,
                        "unary '-' expects a number, got %s",
                        fval_kind_name(&inner));
                }
                if (inner.number == INT64_MIN) {
                    return fvl_state_error(state, expr->line,
                                           "number overflow");
                }
                *out = fval_number(-inner.number);
                return true;
            }
            if (inner.kind != FVAL_BOOL) {
                return fvl_state_error(
                    state, expr->line, "'!' expects a boolean, got %s",
                    fval_kind_name(&inner));
            }
            *out = fval_bool(!inner.boolean);
            return true;
        }
        case FEXPR_BINARY:
            return fvl_eval_binary(state, expr->op.data, expr->left, expr->right,
                                   expr->line, out);
        case FEXPR_CALL: {
            size_t argc = expr->argc;
            FWorkVec args = fwork_vec(sizeof(FvlValue));
            for (size_t i = 0; i < argc; i++) {
                FvlValue value;
                if (!fvl_eval(state, expr->args[i], &value)) {
                    free(args.items);
                    return false;
                }
                *(FvlValue *)fwork_push(&args) = value;
            }
            bool ok = fvl_call(state, expr->name, (FvlValue *)args.items,
                               args.count, expr->line, out);
            free(args.items);
            return ok;
        }
    }
    return fvl_state_error(state, expr->line, "unknown expression");
}

static bool fvl_arity(FvlState *state, const char *name, size_t argc,
                      size_t expected, int line) {
    if (argc == expected) return true;
    return fvl_state_error(state, line,
                           "function '%s' expects %zu argument(s), got %zu",
                           name, expected, argc);
}

static bool fvl_text_arg(FvlState *state, FvlValue *value, const char *what,
                         int line, Str *out) {
    if (value->kind == FVAL_TEXT) {
        *out = value->text;
        return true;
    }
    return fvl_state_error(state, line, "%s must be text, got %s", what,
                           fval_kind_name(value));
}

static bool fvl_optional_text_arg(FvlState *state, FvlValue *value,
                                  const char *what, int line, bool *has,
                                  Str *out) {
    if (value->kind == FVAL_NONE) {
        *has = false;
        return true;
    }
    if (value->kind == FVAL_TEXT) {
        *has = true;
        *out = value->text;
        return true;
    }
    return fvl_state_error(state, line, "%s must be text or none, got %s",
                           what, fval_kind_name(value));
}

static bool fvl_bool_arg(FvlState *state, FvlValue *value, const char *what,
                         int line, bool *out) {
    if (value->kind == FVAL_BOOL) {
        *out = value->boolean;
        return true;
    }
    return fvl_state_error(state, line, "%s must be a boolean, got %s", what,
                           fval_kind_name(value));
}

static bool fvl_parse_i64(const char *text, size_t len, int64_t *out) {
    size_t i = 0;
    bool negative = false;
    if (i < len && (text[i] == '+' || text[i] == '-')) {
        negative = text[i] == '-';
        i++;
    }
    if (i == len) return false;
    uint64_t limit = negative ? (uint64_t)INT64_MAX + 1 : (uint64_t)INT64_MAX;
    uint64_t value = 0;
    for (; i < len; i++) {
        char c = text[i];
        if (c < '0' || c > '9') return false;
        unsigned digit = (unsigned)(c - '0');
        if (value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
    }
    if (negative) {
        if (value == (uint64_t)INT64_MAX + 1) *out = INT64_MIN;
        else *out = -(int64_t)value;
    } else {
        *out = (int64_t)value;
    }
    return true;
}

static bool fvl_length_arg(FvlState *state, FvlValue *value, const char *what,
                           int line, FvlLength *out) {
    if (value->kind == FVAL_NUMBER) {
        if (value->number < 0) {
            return fvl_state_error(
                state, line, "%s must not be negative, got %" PRId64, what,
                value->number);
        }
        out->kind = FVL_CELLS;
        out->value = value->number;
        return true;
    }
    if (value->kind == FVAL_TEXT &&
        value->text.len > 0 && value->text.data[value->text.len - 1] == '%') {
        int64_t number = 0;
        if (!fvl_parse_i64(value->text.data, value->text.len - 1, &number) ||
            number < 0) {
            return fvl_state_error(state, line, "invalid percentage '%.*s'",
                                   (int)value->text.len, value->text.data);
        }
        out->kind = FVL_PERCENT;
        out->value = number;
        return true;
    }
    return fvl_state_error(
        state, line,
        "%s must be a cell count or a percentage such as '100%%', got %s",
        what, fval_kind_name(value));
}

static bool fvl_parse_hex(FvlState *state, Str text, int line, FvlTone *tone) {
    if (text.len != 7 || text.data[0] != '#') {
        return fvl_state_error(state, line,
                               "invalid colour '%.*s': expected #rrggbb",
                               (int)text.len, text.data);
    }
    for (size_t i = 1; i < 7; i++) {
        char c = text.data[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) {
            return fvl_state_error(state, line,
                                   "invalid colour '%.*s': expected #rrggbb",
                                   (int)text.len, text.data);
        }
    }
    unsigned values[3] = {0, 0, 0};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 2; j++) {
            char c = text.data[1 + i * 2 + j];
            unsigned digit = c >= '0' && c <= '9' ? (unsigned)(c - '0')
                           : c >= 'a' && c <= 'f' ? (unsigned)(c - 'a' + 10)
                           : (unsigned)(c - 'A' + 10);
            values[i] = values[i] * 16 + digit;
        }
    }
    tone->r = (unsigned char)values[0];
    tone->g = (unsigned char)values[1];
    tone->b = (unsigned char)values[2];
    return true;
}

static bool fvl_populate_builtin(FvlState *state, Str name, FvlValue *args,
                                 size_t argc, int line, FvlValue *out) {
    if (str_eq_cstr(name, "tone")) {
        if (!fvl_arity(state, "tone", argc, 2, line)) return false;
        Str tone_name, hex;
        if (!fvl_text_arg(state, &args[0], "tone name", line, &tone_name) ||
            !fvl_text_arg(state, &args[1], "tone colour", line, &hex)) {
            return false;
        }
        FvlTone parsed;
        if (!fvl_parse_hex(state, hex, line, &parsed)) return false;
        parsed.name = tone_name;
        bool replaced = false;
        for (size_t i = 0; i < state->tone_count; i++) {
            if (str_eq(state->tones[i].name, tone_name)) {
                state->tones[i] = parsed;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            if (state->tone_count == state->tone_cap) {
                size_t cap = state->tone_cap == 0 ? 16 : state->tone_cap * 2;
                FvlTone *next = arena_alloc(state->arena, cap * sizeof(*next));
                if (state->tone_count > 0) {
                    memcpy(next, state->tones,
                           state->tone_count * sizeof(*next));
                }
                state->tones = next;
                state->tone_cap = cap;
            }
            state->tones[state->tone_count++] = parsed;
        }
        *out = fval_none();
        return true;
    }
    if (str_eq_cstr(name, "style")) {
        if (!fvl_arity(state, "style", argc, 5, line)) return false;
        Str style_name;
        if (!fvl_text_arg(state, &args[0], "style name", line, &style_name)) {
            return false;
        }
        FvlStyle spec = {0};
        spec.name = style_name;
        spec.line = line;
        if (!fvl_optional_text_arg(state, &args[1], "style foreground", line,
                                   &spec.has_fg, &spec.fg) ||
            !fvl_optional_text_arg(state, &args[2], "style background", line,
                                   &spec.has_bg, &spec.bg) ||
            !fvl_optional_text_arg(state, &args[3], "style border", line,
                                   &spec.has_border, &spec.border) ||
            !fvl_bool_arg(state, &args[4], "style bold", line, &spec.bold)) {
            return false;
        }
        bool replaced = false;
        for (size_t i = 0; i < state->style_count; i++) {
            if (str_eq(state->styles[i].name, style_name)) {
                state->styles[i] = spec;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            if (state->style_count == state->style_cap) {
                size_t cap = state->style_cap == 0 ? 16 : state->style_cap * 2;
                FvlStyle *next = arena_alloc(state->arena, cap * sizeof(*next));
                if (state->style_count > 0) {
                    memcpy(next, state->styles,
                           state->style_count * sizeof(*next));
                }
                state->styles = next;
                state->style_cap = cap;
            }
            state->styles[state->style_count++] = spec;
        }
        *out = fval_none();
        return true;
    }
    if (str_eq_cstr(name, "component")) {
        if (!fvl_arity(state, "component", argc, 14, line)) return false;
        static const char *KINDS[] = {
            "ruta", "yta", "panel", "text", "knapp", "flik", "fält",
            "redigerare", "graf", "index", "utdata", "lampa", "status",
            "adress"
        };
        Str kind;
        if (!fvl_text_arg(state, &args[0], "component kind", line, &kind)) {
            return false;
        }
        bool valid_kind = false;
        for (size_t i = 0; i < sizeof(KINDS) / sizeof(KINDS[0]); i++) {
            if (str_eq_cstr(kind, KINDS[i])) valid_kind = true;
        }
        if (!valid_kind) {
            return fvl_state_error(state, line,
                                   "unknown component kind '%.*s'",
                                   (int)kind.len, kind.data);
        }
        Str id;
        if (!fvl_text_arg(state, &args[1], "component id", line, &id)) {
            return false;
        }
        if (id.len == 0) {
            return fvl_state_error(state, line,
                                   "component id must not be empty");
        }
        FvlElement element = {0};
        element.kind = kind;
        element.id = id;
        if (!fvl_length_arg(state, &args[2], "component x", line, &element.x) ||
            !fvl_length_arg(state, &args[3], "component y", line, &element.y) ||
            !fvl_length_arg(state, &args[4], "component width", line,
                            &element.w) ||
            !fvl_length_arg(state, &args[5], "component height", line,
                            &element.h) ||
            !fvl_text_arg(state, &args[6], "component label", line,
                          &element.label) ||
            !fvl_text_arg(state, &args[7], "component style", line,
                          &element.style) ||
            !fvl_text_arg(state, &args[8], "component action", line,
                          &element.action) ||
            !fvl_text_arg(state, &args[9], "component data", line,
                          &element.data) ||
            !fvl_text_arg(state, &args[10], "component align", line,
                          &element.align)) {
            return false;
        }
        if (!str_eq_cstr(element.align, "vänster") &&
            !str_eq_cstr(element.align, "mitten") &&
            !str_eq_cstr(element.align, "höger")) {
            return fvl_state_error(
                state, line,
                "component align must be vänster, mitten or höger, got '%.*s'",
                (int)element.align.len, element.align.data);
        }
        if (args[11].kind == FVAL_NONE) {
            element.has_border = false;
        } else if (args[11].kind == FVAL_BOOL) {
            element.has_border = true;
            element.border = args[11].boolean;
        } else {
            return fvl_state_error(
                state, line,
                "component border must be true, false or none, got %s",
                fval_kind_name(&args[11]));
        }
        if (!fvl_text_arg(state, &args[12], "component note", line,
                          &element.note) ||
            !fvl_text_arg(state, &args[13], "component glyph", line,
                          &element.glyph)) {
            return false;
        }
        element.line = line;
        if (state->element_count == state->element_cap) {
            size_t cap = state->element_cap == 0 ? 16 : state->element_cap * 2;
            FvlElement *next = arena_alloc(state->arena, cap * sizeof(*next));
            if (state->element_count > 0) {
                memcpy(next, state->elements,
                       state->element_count * sizeof(*next));
            }
            state->elements = next;
            state->element_cap = cap;
        }
        state->elements[state->element_count++] = element;
        *out = fval_none();
        return true;
    }
    if (str_eq_cstr(name, "wire")) {
        if (!fvl_arity(state, "wire", argc, 2, line)) return false;
        FvlWire wire = {0};
        if (!fvl_text_arg(state, &args[0], "wire name", line, &wire.name) ||
            !fvl_text_arg(state, &args[1], "wire target", line, &wire.target)) {
            return false;
        }
        if (state->wire_count == state->wire_cap) {
            size_t cap = state->wire_cap == 0 ? 8 : state->wire_cap * 2;
            FvlWire *next = arena_alloc(state->arena, cap * sizeof(*next));
            if (state->wire_count > 0) {
                memcpy(next, state->wires, state->wire_count * sizeof(*next));
            }
            state->wires = next;
            state->wire_cap = cap;
        }
        state->wires[state->wire_count++] = wire;
        *out = fval_none();
        return true;
    }
    if (str_eq_cstr(name, "str")) {
        if (!fvl_arity(state, "str", argc, 1, line)) return false;
        Buf text;
        buf_init(&text);
        if (args[0].kind == FVAL_NUMBER) {
            buf_printf(&text, "%" PRId64, args[0].number);
        } else if (args[0].kind == FVAL_TEXT) {
            buf_append_bytes(&text, args[0].text.data, args[0].text.len);
        } else if (args[0].kind == FVAL_BOOL) {
            buf_append_cstr(&text, args[0].boolean ? "true" : "false");
        } else {
            buf_append_cstr(&text, "none");
        }
        *out = fval_text(str_from_bytes(state->arena,
                                       text.data == NULL ? "" : text.data,
                                       text.len));
        buf_free(&text);
        return true;
    }
    if (str_eq_cstr(name, "length")) {
        if (!fvl_arity(state, "length", argc, 1, line)) return false;
        Str text;
        if (!fvl_text_arg(state, &args[0], "length text", line, &text)) {
            return false;
        }
        *out = fval_number((int64_t)utf8_count_str(text));
        return true;
    }
    return fvl_state_error(state, line, "unknown function '%.*s'",
                           (int)name.len, name.data);
}

static bool fvl_call(FvlState *state, Str name, FvlValue *args, size_t argc,
                     int line, FvlValue *out) {
    FvlFunction *function = fvl_find_function(state, name);
    if (function != NULL) {
        if (argc != function->param_count) {
            return fvl_state_error(
                state, line, "function '%.*s' expects %zu argument(s), got %zu",
                (int)name.len, name.data, function->param_count, argc);
        }
        if (state->depth >= 200) {
            return fvl_state_error(
                state, line,
                "call depth limit exceeded (possible infinite recursion)");
        }
        state->depth++;
        fvl_scope_push(&state->scopes);
        FvlScope *scope = &state->scopes.items[state->scopes.count - 1];
        for (size_t i = 0; i < argc; i++) {
            fvl_scope_insert(scope, function->params[i], args[i]);
        }
        FvlFlow flow = {0};
        bool ok = fvl_exec_stmts(state, function->body, &flow);
        fvl_scope_pop(&state->scopes);
        state->depth--;
        if (!ok) return false;
        *out = flow.is_return ? flow.value : fval_none();
        return true;
    }
    return fvl_populate_builtin(state, name, args, argc, line, out);
}

static bool fvl_finish(FvlState *state, FvlLayout *layout) {
    for (size_t i = 0; i < state->element_count; i++) {
        FvlElement *element = &state->elements[i];
        if (element->style.len > 0) {
            bool found = false;
            for (size_t j = 0; j < state->style_count; j++) {
                if (str_eq(state->styles[j].name, element->style)) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                return fvl_state_error(
                    state, element->line,
                    "unknown style '%.*s' on component '%.*s'",
                    (int)element->style.len, element->style.data,
                    (int)element->id.len, element->id.data);
            }
        }
        for (size_t j = 0; j < i; j++) {
            if (str_eq(state->elements[j].id, element->id)) {
                return fvl_state_error(
                    state, element->line,
                    "duplicate component id '%.*s' (first declared on line %d)",
                    (int)element->id.len, element->id.data,
                    state->elements[j].line);
            }
        }
    }
    for (size_t i = 0; i < state->style_count; i++) {
        FvlStyle *entry = &state->styles[i];
        if (entry->has_fg && fvl_find_tone(layout, entry->fg.data) == NULL) {
            return fvl_state_error(
                state, entry->line, "unknown tone '%.*s' in style '%.*s'",
                (int)entry->fg.len, entry->fg.data,
                (int)entry->name.len, entry->name.data);
        }
        if (entry->has_bg && fvl_find_tone(layout, entry->bg.data) == NULL) {
            return fvl_state_error(
                state, entry->line, "unknown tone '%.*s' in style '%.*s'",
                (int)entry->bg.len, entry->bg.data,
                (int)entry->name.len, entry->name.data);
        }
        if (entry->has_border &&
            fvl_find_tone(layout, entry->border.data) == NULL) {
            return fvl_state_error(
                state, entry->line, "unknown tone '%.*s' in style '%.*s'",
                (int)entry->border.len, entry->border.data,
                (int)entry->name.len, entry->name.data);
        }
    }
    return true;
}

bool fvl_run(const char *source, FvlLayout *layout, FvlError *error) {
    fvl_layout_init(layout);
    fvl_error_init(error);
    Arena arena;
    arena_init(&arena);
    FvlTokenVec tokens = {0};
    FvlProgram program = {0};
    if (!fvl_lex(&arena, source, strlen(source), &tokens, error)) {
        free(tokens.items);
        arena_free(&arena);
        return false;
    }
    FvlParser parser = {0};
    parser.items = tokens.items;
    parser.count = tokens.count;
    parser.arena = &arena;
    parser.error = error;
    bool ok = fvl_parse_program(&parser, &program);
    free(tokens.items);
    if (!ok) {
        arena_free(&arena);
        return false;
    }
    FvlState state = {0};
    state.arena = &arena;
    state.error = error;
    fvl_scope_push(&state.scopes);
    FvlFlow flow = {0};
    for (size_t i = 0; i < program.body.count; i++) {
        if (!fvl_exec_stmt(&state, &program.body.items[i], &flow)) {
            ok = false;
            break;
        }
        if (flow.is_return) {
            (void)fvl_state_error(&state, program.body.items[i].line,
                                  "'return' cannot be used outside a function");
            ok = false;
            break;
        }
    }
    if (ok) {
        fvl_scope_pop(&state.scopes);
        layout->title = program.title;
        layout->cols = program.cols;
        layout->rows = program.rows;
        layout->tones = state.tones;
        layout->tone_count = state.tone_count;
        layout->styles = state.styles;
        layout->style_count = state.style_count;
        layout->elements = state.elements;
        layout->element_count = state.element_count;
        layout->wires = state.wires;
        layout->wire_count = state.wire_count;
        layout->steps = (size_t)state.steps;
        ok = fvl_finish(&state, layout);
    }
    /* fvl_finish reads layout while all values are still owned by `arena`. */
    fvl_scopes_free(&state.scopes);
    free(state.functions);
    if (ok) {
        arena_free(&layout->arena);
        layout->arena = arena;
    } else {
        arena_free(&arena);
    }
    return ok;
}
