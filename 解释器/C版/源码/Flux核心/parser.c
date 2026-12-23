#include "flux_ast.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned char *items;
    size_t count;
    size_t cap;
    size_t item_size;
} Vec;

static Vec vec_new(size_t item_size) {
    Vec vec = {0};
    vec.item_size = item_size;
    return vec;
}

static void *vec_push(Vec *vec) {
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

static void *vec_finish(Arena *arena, Vec *vec) {
    void *result = NULL;
    if (vec->count > 0) {
        result = arena_memdup(arena, vec->items, vec->count * vec->item_size);
    }
    free(vec->items);
    memset(vec, 0, sizeof(*vec));
    return result;
}

static Expr *make_expr(Arena *arena, ExprKind kind, int line) {
    Expr *expr = arena_alloc(arena, sizeof(*expr));
    expr->kind = kind;
    expr->line = line;
    return expr;
}

static Stmt *make_stmt(Arena *arena, StmtKind kind, int line) {
    Stmt *stmt = arena_alloc(arena, sizeof(*stmt));
    stmt->kind = kind;
    stmt->line = line;
    return stmt;
}

typedef struct {
    Token *items;
    size_t count;
    size_t pos;
    Arena *arena;
    FluxError *error;
} Parser;

static Token *peek(Parser *parser) {
    if (parser->pos < parser->count) {
        return &parser->items[parser->pos];
    }
    return &parser->items[parser->count - 1];
}

static Token *peek_at(Parser *parser, size_t offset) {
    size_t index = parser->pos + offset;
    if (index < parser->count) {
        return &parser->items[index];
    }
    return &parser->items[parser->count - 1];
}

static Token bump(Parser *parser) {
    Token tok = *peek(parser);
    if (parser->pos + 1 < parser->count) {
        parser->pos++;
    }
    return tok;
}

static bool at(Parser *parser, TokenKind kind) {
    return peek(parser)->kind == kind;
}

static bool at_ident(Parser *parser, size_t offset) {
    return peek_at(parser, offset)->kind == TOK_IDENT;
}

static bool parser_error(Parser *parser, int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) {
        formatted = strdup("okänt tolkningsfel");
    }
    clear_error_msg(&parser->error->message);
    parser->error->line = line;
    parser->error->message = formatted;
    return false;
}

static void describe_token(Buf *out, Token *tok) {
    switch (tok->kind) {
        case TOK_IDENT:
            buf_append_cstr(out, "identifierare '");
            buf_append_bytes(out, tok->text.data, tok->text.len);
            buf_append_char(out, '\'');
            break;
        case TOK_NUM:
            buf_append_cstr(out, "tal ");
            format_number(out, tok->number);
            break;
        case TOK_STR:
            buf_append_cstr(out, "sträng \"");
            buf_append_bytes(out, tok->text.data, tok->text.len);
            buf_append_char(out, '"');
            break;
        case TOK_SOURCE: buf_append_cstr(out, "'källa'"); break;
        case TOK_NODE: buf_append_cstr(out, "'nod'"); break;
        case TOK_SINK: buf_append_cstr(out, "'sänka'"); break;
        case TOK_FN: buf_append_cstr(out, "'funktion'"); break;
        case TOK_VAR: buf_append_cstr(out, "'variabel'"); break;
        case TOK_IF: buf_append_cstr(out, "'om'"); break;
        case TOK_THEN: buf_append_cstr(out, "'då'"); break;
        case TOK_ELSE: buf_append_cstr(out, "'annars'"); break;
        case TOK_WHILE: buf_append_cstr(out, "'medan'"); break;
        case TOK_RETURN: buf_append_cstr(out, "'retur'"); break;
        case TOK_TRUE: buf_append_cstr(out, "'sant'"); break;
        case TOK_FALSE: buf_append_cstr(out, "'falskt'"); break;
        case TOK_NIL: buf_append_cstr(out, "'inget'"); break;
        case TOK_AND: buf_append_cstr(out, "'och'"); break;
        case TOK_OR: buf_append_cstr(out, "'eller'"); break;
        case TOK_NOT: buf_append_cstr(out, "'inte'"); break;
        case TOK_PLUS: buf_append_cstr(out, "'+'"); break;
        case TOK_MINUS: buf_append_cstr(out, "'-'"); break;
        case TOK_STAR: buf_append_cstr(out, "'*'"); break;
        case TOK_SLASH: buf_append_cstr(out, "'/'"); break;
        case TOK_PERCENT: buf_append_cstr(out, "'%'"); break;
        case TOK_EQEQ: buf_append_cstr(out, "'=='"); break;
        case TOK_NOTEQ: buf_append_cstr(out, "'!='"); break;
        case TOK_LT: buf_append_cstr(out, "'<'"); break;
        case TOK_LE: buf_append_cstr(out, "'<='"); break;
        case TOK_GT: buf_append_cstr(out, "'>'"); break;
        case TOK_GE: buf_append_cstr(out, "'>='"); break;
        case TOK_ASSIGN: buf_append_cstr(out, "'='"); break;
        case TOK_ARROW: buf_append_cstr(out, "'=>'"); break;
        case TOK_LPAREN: buf_append_cstr(out, "'('"); break;
        case TOK_RPAREN: buf_append_cstr(out, "')'"); break;
        case TOK_LBRACKET: buf_append_cstr(out, "'['"); break;
        case TOK_RBRACKET: buf_append_cstr(out, "']'"); break;
        case TOK_LBRACE: buf_append_cstr(out, "'{'"); break;
        case TOK_RBRACE: buf_append_cstr(out, "'}'"); break;
        case TOK_COMMA: buf_append_cstr(out, "','"); break;
        case TOK_COLON: buf_append_cstr(out, "':'"); break;
        case TOK_DOT: buf_append_cstr(out, "'.'"); break;
        case TOK_SEMI: buf_append_cstr(out, "';'"); break;
        case TOK_NEWLINE: buf_append_cstr(out, "radslut"); break;
        case TOK_EOF: buf_append_cstr(out, "slut på indata"); break;
    }
}

static bool expect_failure(Parser *parser, const char *what) {
    Token *tok = peek(parser);
    Buf described;
    buf_init(&described);
    describe_token(&described, tok);
    bool result = parser_error(parser, tok->line, "%s, hittade %s", what,
                               described.data == NULL ? "" : described.data);
    buf_free(&described);
    return result;
}

static bool expect(Parser *parser, TokenKind kind, const char *what,
                   Token *out) {
    if (at(parser, kind)) {
        Token tok = bump(parser);
        if (out != NULL) {
            *out = tok;
        }
        return true;
    }
    return expect_failure(parser, what);
}

static bool expect_ident(Parser *parser, const char *what, Str *out) {
    if (at(parser, TOK_IDENT)) {
        *out = bump(parser).text;
        return true;
    }
    return expect_failure(parser, what);
}

static void skip_separators(Parser *parser) {
    while (at(parser, TOK_NEWLINE) || at(parser, TOK_SEMI)) {
        bump(parser);
    }
}

static void skip_newlines(Parser *parser) {
    while (at(parser, TOK_NEWLINE)) {
        bump(parser);
    }
}

static bool parse_expr(Parser *parser, Expr **out);
static bool parse_stmt(Parser *parser, Stmt **out);
static bool parse_if_stmt(Parser *parser, Stmt **out);
static bool parse_and(Parser *parser, Expr **out);
static bool parse_equality(Parser *parser, Expr **out);
static bool parse_comparison(Parser *parser, Expr **out);
static bool parse_additive(Parser *parser, Expr **out);
static bool parse_multiplicative(Parser *parser, Expr **out);
static bool parse_unary(Parser *parser, Expr **out);
static bool parse_postfix(Parser *parser, Expr **out);
static bool parse_primary(Parser *parser, Expr **out);

static bool parse_block(Parser *parser, StmtList *out) {
    if (!expect(parser, TOK_LBRACE,
                "förväntade '{' som börjar blocket", NULL)) {
        return false;
    }
    skip_separators(parser);
    Vec statements = vec_new(sizeof(Stmt));
    while (!at(parser, TOK_RBRACE)) {
        if (at(parser, TOK_EOF)) {
            free(statements.items);
            return parser_error(parser, peek(parser)->line,
                                "blocket saknar avslutande '}'");
        }
        Stmt *stmt = NULL;
        if (!parse_stmt(parser, &stmt)) {
            free(statements.items);
            return false;
        }
        *(Stmt *)vec_push(&statements) = *stmt;
        if (at(parser, TOK_NEWLINE) || at(parser, TOK_SEMI)) {
            skip_separators(parser);
        } else if (!at(parser, TOK_RBRACE)) {
            Token *tok = peek(parser);
            Buf described;
            buf_init(&described);
            describe_token(&described, tok);
            bool result = parser_error(
                parser, tok->line,
                "oväntat %s efter ett påstående i blocket; använd radbrytning, ';' eller '}'",
                described.data == NULL ? "" : described.data);
            buf_free(&described);
            free(statements.items);
            return result;
        }
    }
    out->count = statements.count;
    out->items = vec_finish(parser->arena, &statements);
    return expect(parser, TOK_RBRACE,
                  "förväntade '}' som avslutar blocket", NULL);
}

static bool parse_var_decl(Parser *parser, Stmt **out) {
    int line = peek(parser)->line;
    if (!expect(parser, TOK_VAR, "förväntade 'variabel'", NULL)) {
        return false;
    }
    Str name = {0};
    if (!expect_ident(
            parser,
            "förväntade ett variabelnamn efter 'variabel'", &name)) {
        return false;
    }
    if (!expect(parser, TOK_ASSIGN, "förväntade '=' efter variabelnamnet",
                NULL)) {
        return false;
    }
    skip_newlines(parser);
    Expr *value = NULL;
    if (!parse_expr(parser, &value)) {
        return false;
    }
    Stmt *stmt = make_stmt(parser->arena, STMT_VAR, line);
    stmt->name = name;
    stmt->expr = value;
    *out = stmt;
    return true;
}

static bool parse_return(Parser *parser, Stmt **out) {
    int line = peek(parser)->line;
    if (!expect(parser, TOK_RETURN, "förväntade 'retur'", NULL)) {
        return false;
    }
    Stmt *stmt = make_stmt(parser->arena, STMT_RETURN, line);
    TokenKind kind = peek(parser)->kind;
    if (kind == TOK_NEWLINE || kind == TOK_SEMI || kind == TOK_RBRACE ||
        kind == TOK_EOF) {
        stmt->has_value = false;
    } else {
        stmt->has_value = true;
        if (!parse_expr(parser, &stmt->expr)) {
            return false;
        }
    }
    *out = stmt;
    return true;
}

static bool parse_params(Parser *parser, int line, Str **out,
                         size_t *out_count) {
    if (!expect(parser, TOK_LPAREN,
                "förväntade '(' efter funktionsnamnet", NULL)) {
        return false;
    }
    skip_newlines(parser);
    Vec params = vec_new(sizeof(Str));
    if (!at(parser, TOK_RPAREN)) {
        for (;;) {
            Str param = {0};
            if (!expect_ident(parser, "förväntade ett parameternamn", &param)) {
                free(params.items);
                return false;
            }
            for (size_t i = 0; i < params.count; i++) {
                Str *previous = (Str *)params.items + i;
                if (str_eq(*previous, param)) {
                    free(params.items);
                    return parser_error(
                        parser, line, "dubblettparameter '%.*s' i funktionen",
                        (int)param.len, param.data);
                }
            }
            *(Str *)vec_push(&params) = param;
            skip_newlines(parser);
            if (at(parser, TOK_COMMA)) {
                bump(parser);
                skip_newlines(parser);
            } else {
                break;
            }
        }
    }
    if (!expect(parser, TOK_RPAREN,
                "förväntade ')' efter funktionens parametrar", NULL)) {
        free(params.items);
        return false;
    }
    *out_count = params.count;
    *out = vec_finish(parser->arena, &params);
    return true;
}

static bool parse_func_decl(Parser *parser, Stmt **out) {
    int line = peek(parser)->line;
    if (!expect(parser, TOK_FN, "förväntade 'funktion'", NULL)) {
        return false;
    }
    Str name = {0};
    if (!expect_ident(parser, "förväntade ett funktionsnamn efter 'funktion'",
                      &name)) {
        return false;
    }
    Str *params = NULL;
    size_t param_count = 0;
    if (!parse_params(parser, line, &params, &param_count)) {
        return false;
    }
    Stmt *stmt = make_stmt(parser->arena, STMT_FUNC, line);
    stmt->name = name;
    stmt->params = params;
    stmt->param_count = param_count;
    if (at(parser, TOK_ARROW)) {
        bump(parser);
        skip_newlines(parser);
        Expr *value = NULL;
        if (!parse_expr(parser, &value)) {
            return false;
        }
        StmtList body = {0};
        Stmt *ret = make_stmt(parser->arena, STMT_RETURN, line);
        ret->has_value = true;
        ret->expr = value;
        Stmt *items = arena_alloc(parser->arena, sizeof(*items));
        *items = *ret;
        body.items = items;
        body.count = 1;
        stmt->body = body;
    } else {
        if (!parse_block(parser, &stmt->body)) {
            return false;
        }
    }
    *out = stmt;
    return true;
}

static bool maybe_else(Parser *parser, StmtList *else_body, bool *has_else) {
    size_t offset = 0;
    while (peek_at(parser, offset)->kind == TOK_NEWLINE) {
        offset++;
    }
    if (peek_at(parser, offset)->kind != TOK_ELSE) {
        *has_else = false;
        return true;
    }
    for (size_t i = 0; i < offset; i++) {
        bump(parser);
    }
    if (!expect(parser, TOK_ELSE, "förväntade 'annars'", NULL)) {
        return false;
    }
    skip_newlines(parser);
    *has_else = true;
    if (at(parser, TOK_IF)) {
        Stmt *nested = NULL;
        if (!parse_if_stmt(parser, &nested)) {
            return false;
        }
        Stmt *items = arena_alloc(parser->arena, sizeof(*items));
        *items = *nested;
        else_body->items = items;
        else_body->count = 1;
        return true;
    }
    return parse_block(parser, else_body);
}

static bool parse_if_stmt(Parser *parser, Stmt **out) {
    int line = peek(parser)->line;
    if (!expect(parser, TOK_IF, "förväntade 'om'", NULL)) {
        return false;
    }
    skip_newlines(parser);
    Expr *cond = NULL;
    if (!parse_expr(parser, &cond)) {
        return false;
    }
    skip_newlines(parser);
    StmtList then_branch = {0};
    if (!parse_block(parser, &then_branch)) {
        return false;
    }
    StmtList else_branch = {0};
    bool has_else = false;
    if (!maybe_else(parser, &else_branch, &has_else)) {
        return false;
    }
    Stmt *stmt = make_stmt(parser->arena, STMT_IF, line);
    stmt->expr = cond;
    stmt->then_branch = then_branch;
    stmt->else_branch = else_branch;
    stmt->has_else = has_else;
    *out = stmt;
    return true;
}

static bool parse_while(Parser *parser, Stmt **out) {
    int line = peek(parser)->line;
    if (!expect(parser, TOK_WHILE, "förväntade 'medan'", NULL)) {
        return false;
    }
    skip_newlines(parser);
    Expr *cond = NULL;
    if (!parse_expr(parser, &cond)) {
        return false;
    }
    skip_newlines(parser);
    StmtList body = {0};
    if (!parse_block(parser, &body)) {
        return false;
    }
    Stmt *stmt = make_stmt(parser->arena, STMT_WHILE, line);
    stmt->expr = cond;
    stmt->body = body;
    *out = stmt;
    return true;
}

static bool parse_decl(Parser *parser, Stmt **out) {
    int line = peek(parser)->line;
    DeclKind kind;
    switch (peek(parser)->kind) {
        case TOK_SOURCE: kind = DECL_SOURCE; break;
        case TOK_NODE: kind = DECL_NODE; break;
        case TOK_SINK: kind = DECL_SINK; break;
        default: return false;
    }
    bump(parser);
    Str name = {0};
    if (!expect_ident(parser,
                      "förväntade ett namn efter deklarationsnyckelordet",
                      &name)) {
        return false;
    }
    if (!expect(parser, TOK_ASSIGN,
                "förväntade '=' efter deklarationsnamnet", NULL)) {
        return false;
    }
    skip_newlines(parser);
    Expr *value = NULL;
    if (!parse_expr(parser, &value)) {
        return false;
    }
    Stmt *stmt = make_stmt(parser->arena, STMT_DECL, line);
    stmt->decl_kind = kind;
    stmt->name = name;
    stmt->expr = value;
    *out = stmt;
    return true;
}

static int english_keyword_hint(Str word, const char **hint) {
    if (str_eq_cstr(word, "source") || str_eq_cstr(word, "node") ||
        str_eq_cstr(word, "sink")) {
        *hint = "deklarationer skrivs 'källa', 'nod' eller 'sänka'";
        return 1;
    }
    if (str_eq_cstr(word, "print")) {
        *hint = "utskrift skrivs 'skriv(...)'";
        return 1;
    }
    if (str_eq_cstr(word, "if") || str_eq_cstr(word, "else")) {
        *hint = "villkor skrivs 'om' / 'annars'";
        return 1;
    }
    if (str_eq_cstr(word, "while")) {
        *hint = "loopar skrivs 'medan'";
        return 1;
    }
    if (str_eq_cstr(word, "function") || str_eq_cstr(word, "fn")) {
        *hint = "funktioner skrivs 'funktion'";
        return 1;
    }
    if (str_eq_cstr(word, "return")) {
        *hint = "retur skrivs 'retur'";
        return 1;
    }
    if (str_eq_cstr(word, "var") || str_eq_cstr(word, "let")) {
        *hint = "variabler skrivs 'variabel'";
        return 1;
    }
    return 0;
}

static bool parse_stmt(Parser *parser, Stmt **out) {
    int line = peek(parser)->line;
    TokenKind kind = peek(parser)->kind;
    if (kind == TOK_SOURCE || kind == TOK_NODE || kind == TOK_SINK) {
        return parse_decl(parser, out);
    }
    if (kind == TOK_VAR) return parse_var_decl(parser, out);
    if (kind == TOK_WHILE) return parse_while(parser, out);
    if (kind == TOK_IF) return parse_if_stmt(parser, out);
    if (kind == TOK_RETURN) return parse_return(parser, out);
    if (kind == TOK_FN && at_ident(parser, 1)) {
        return parse_func_decl(parser, out);
    }
    if (kind == TOK_IDENT) {
        Str name = peek(parser)->text;
        const char *hint = NULL;
        if (english_keyword_hint(name, &hint)) {
            return parser_error(parser, line,
                                "'%.*s' är inte ett Flux-nyckelord; %s",
                                (int)name.len, name.data, hint);
        }
        if (str_eq_cstr(name, "skriv") &&
            peek_at(parser, 1)->kind == TOK_LPAREN) {
            bump(parser);
            if (!expect(parser, TOK_LPAREN, "förväntade '(' efter skriv", NULL)) {
                return false;
            }
            skip_newlines(parser);
            Expr *value = NULL;
            if (!parse_expr(parser, &value)) return false;
            skip_newlines(parser);
            if (!expect(parser, TOK_RPAREN,
                        "förväntade ')' efter det utskrivna uttrycket", NULL)) {
                return false;
            }
            Stmt *stmt = make_stmt(parser->arena, STMT_PRINT, line);
            stmt->expr = value;
            *out = stmt;
            return true;
        }
        if (peek_at(parser, 1)->kind == TOK_ASSIGN) {
            bump(parser);
            if (!expect(parser, TOK_ASSIGN,
                        "förväntade '=' i tilldelningen", NULL)) {
                return false;
            }
            skip_newlines(parser);
            Expr *value = NULL;
            if (!parse_expr(parser, &value)) return false;
            Stmt *stmt = make_stmt(parser->arena, STMT_ASSIGN, line);
            stmt->name = name;
            stmt->expr = value;
            *out = stmt;
            return true;
        }
    }
    Expr *value = NULL;
    if (!parse_expr(parser, &value)) return false;
    Stmt *stmt = make_stmt(parser->arena, STMT_EXPR, line);
    stmt->expr = value;
    *out = stmt;
    return true;
}

static Expr *binary_expr(Arena *arena, BinOp op, Expr *left, Expr *right,
                         int line) {
    Expr *expr = make_expr(arena, EXPR_BINARY, line);
    expr->binary_op = op;
    expr->a = left;
    expr->b = right;
    return expr;
}

static bool parse_or(Parser *parser, Expr **out);

static bool parse_expr(Parser *parser, Expr **out) {
    return parse_or(parser, out);
}

static bool parse_or(Parser *parser, Expr **out) {
    Expr *left = NULL;
    if (!parse_and(parser, &left)) return false;
    while (at(parser, TOK_OR)) {
        int line = peek(parser)->line;
        bump(parser);
        skip_newlines(parser);
        Expr *right = NULL;
        if (!parse_and(parser, &right)) return false;
        left = binary_expr(parser->arena, BIN_OR, left, right, line);
    }
    *out = left;
    return true;
}

static bool parse_and(Parser *parser, Expr **out) {
    Expr *left = NULL;
    if (!parse_equality(parser, &left)) return false;
    while (at(parser, TOK_AND)) {
        int line = peek(parser)->line;
        bump(parser);
        skip_newlines(parser);
        Expr *right = NULL;
        if (!parse_equality(parser, &right)) return false;
        left = binary_expr(parser->arena, BIN_AND, left, right, line);
    }
    *out = left;
    return true;
}

static bool parse_equality(Parser *parser, Expr **out) {
    Expr *left = NULL;
    if (!parse_comparison(parser, &left)) return false;
    while (at(parser, TOK_EQEQ) || at(parser, TOK_NOTEQ)) {
        BinOp op = at(parser, TOK_EQEQ) ? BIN_EQ : BIN_NE;
        int line = peek(parser)->line;
        bump(parser);
        skip_newlines(parser);
        Expr *right = NULL;
        if (!parse_comparison(parser, &right)) return false;
        left = binary_expr(parser->arena, op, left, right, line);
    }
    *out = left;
    return true;
}

static bool comparison_op(TokenKind kind, BinOp *op) {
    switch (kind) {
        case TOK_LT: *op = BIN_LT; return true;
        case TOK_LE: *op = BIN_LE; return true;
        case TOK_GT: *op = BIN_GT; return true;
        case TOK_GE: *op = BIN_GE; return true;
        default: return false;
    }
}

static bool parse_comparison(Parser *parser, Expr **out) {
    Expr *left = NULL;
    if (!parse_additive(parser, &left)) return false;
    BinOp op;
    while (comparison_op(peek(parser)->kind, &op)) {
        int line = peek(parser)->line;
        bump(parser);
        skip_newlines(parser);
        Expr *right = NULL;
        if (!parse_additive(parser, &right)) return false;
        left = binary_expr(parser->arena, op, left, right, line);
    }
    *out = left;
    return true;
}

static bool parse_additive(Parser *parser, Expr **out) {
    Expr *left = NULL;
    if (!parse_multiplicative(parser, &left)) return false;
    while (at(parser, TOK_PLUS) || at(parser, TOK_MINUS)) {
        BinOp op = at(parser, TOK_PLUS) ? BIN_ADD : BIN_SUB;
        int line = peek(parser)->line;
        bump(parser);
        skip_newlines(parser);
        Expr *right = NULL;
        if (!parse_multiplicative(parser, &right)) return false;
        left = binary_expr(parser->arena, op, left, right, line);
    }
    *out = left;
    return true;
}

static bool parse_multiplicative(Parser *parser, Expr **out) {
    Expr *left = NULL;
    if (!parse_unary(parser, &left)) return false;
    while (at(parser, TOK_STAR) || at(parser, TOK_SLASH) ||
           at(parser, TOK_PERCENT)) {
        BinOp op = at(parser, TOK_STAR) ? BIN_MUL
                    : at(parser, TOK_SLASH) ? BIN_DIV : BIN_MOD;
        int line = peek(parser)->line;
        bump(parser);
        skip_newlines(parser);
        Expr *right = NULL;
        if (!parse_unary(parser, &right)) return false;
        left = binary_expr(parser->arena, op, left, right, line);
    }
    *out = left;
    return true;
}

static bool parse_unary(Parser *parser, Expr **out) {
    if (at(parser, TOK_MINUS) || at(parser, TOK_NOT)) {
        int line = peek(parser)->line;
        UnOp op = at(parser, TOK_MINUS) ? UNARY_NEG : UNARY_NOT;
        bump(parser);
        skip_newlines(parser);
        Expr *inner = NULL;
        if (!parse_unary(parser, &inner)) return false;
        Expr *expr = make_expr(parser->arena, EXPR_UNARY, line);
        expr->unary_op = op;
        expr->a = inner;
        *out = expr;
        return true;
    }
    return parse_postfix(parser, out);
}

static bool parse_postfix(Parser *parser, Expr **out) {
    Expr *value = NULL;
    if (!parse_primary(parser, &value)) return false;
    for (;;) {
        if (at(parser, TOK_LPAREN)) {
            int line = peek(parser)->line;
            bump(parser);
            skip_newlines(parser);
            Vec args = vec_new(sizeof(Expr *));
            if (!at(parser, TOK_RPAREN)) {
                for (;;) {
                    Expr *arg = NULL;
                    if (!parse_expr(parser, &arg)) {
                        free(args.items);
                        return false;
                    }
                    *(Expr **)vec_push(&args) = arg;
                    skip_newlines(parser);
                    if (at(parser, TOK_COMMA)) {
                        bump(parser);
                        skip_newlines(parser);
                        if (at(parser, TOK_RPAREN)) {
                            break;
                        }
                    } else {
                        break;
                    }
                }
            }
            if (!expect(parser, TOK_RPAREN,
                        "förväntade ')' efter anropsargumenten", NULL)) {
                free(args.items);
                return false;
            }
            Expr *call = make_expr(parser->arena, EXPR_CALL, line);
            call->a = value;
            call->count = args.count;
            call->items = vec_finish(parser->arena, &args);
            value = call;
        } else if (at(parser, TOK_LBRACKET)) {
            int line = peek(parser)->line;
            bump(parser);
            skip_newlines(parser);
            Expr *index = NULL;
            if (!parse_expr(parser, &index)) return false;
            skip_newlines(parser);
            if (!expect(parser, TOK_RBRACKET,
                        "förväntade ']' efter indexuttrycket", NULL)) {
                return false;
            }
            Expr *indexed = make_expr(parser->arena, EXPR_INDEX, line);
            indexed->a = value;
            indexed->b = index;
            value = indexed;
        } else if (at(parser, TOK_DOT)) {
            int line = peek(parser)->line;
            bump(parser);
            Str field = {0};
            if (!expect_ident(parser, "förväntade ett fältnamn efter '.'",
                              &field)) {
                return false;
            }
            Expr *field_expr = make_expr(parser->arena, EXPR_FIELD, line);
            field_expr->a = value;
            field_expr->text = field;
            value = field_expr;
        } else {
            break;
        }
    }
    *out = value;
    return true;
}

static bool parse_list(Parser *parser, int line, Expr **out) {
    Token tok;
    if (!expect(parser, TOK_LBRACKET, "förväntade '['", &tok)) return false;
    (void)tok;
    skip_newlines(parser);
    Vec items = vec_new(sizeof(Expr *));
    if (!at(parser, TOK_RBRACKET)) {
        for (;;) {
            Expr *item = NULL;
            if (!parse_expr(parser, &item)) {
                free(items.items);
                return false;
            }
            *(Expr **)vec_push(&items) = item;
            skip_newlines(parser);
            if (at(parser, TOK_COMMA)) {
                bump(parser);
                skip_newlines(parser);
                if (at(parser, TOK_RBRACKET)) break;
            } else {
                break;
            }
        }
    }
    if (!expect(parser, TOK_RBRACKET,
                "förväntade ']' efter listelementen", NULL)) {
        free(items.items);
        return false;
    }
    Expr *expr = make_expr(parser->arena, EXPR_LIST, line);
    expr->count = items.count;
    expr->items = vec_finish(parser->arena, &items);
    *out = expr;
    return true;
}

static bool parse_record(Parser *parser, int line, Expr **out) {
    if (!expect(parser, TOK_LBRACE, "förväntade '{'", NULL)) return false;
    skip_newlines(parser);
    Vec fields = vec_new(sizeof(RecordField));
    if (!at(parser, TOK_RBRACE)) {
        for (;;) {
            Str key = {0};
            if (at(parser, TOK_IDENT) || at(parser, TOK_STR)) {
                key = bump(parser).text;
            } else {
                free(fields.items);
                return parser_error(
                    parser, peek(parser)->line,
                    "förväntade ett fältnamn (identifierare eller sträng) i posten");
            }
            if (!expect(parser, TOK_COLON,
                        "förväntade ':' efter postens fältnamn", NULL)) {
                free(fields.items);
                return false;
            }
            skip_newlines(parser);
            Expr *value = NULL;
            if (!parse_expr(parser, &value)) {
                free(fields.items);
                return false;
            }
            RecordField *field = vec_push(&fields);
            field->key = key;
            field->value = value;
            skip_newlines(parser);
            if (at(parser, TOK_COMMA)) {
                bump(parser);
                skip_newlines(parser);
                if (at(parser, TOK_RBRACE)) break;
            } else {
                break;
            }
        }
    }
    if (!expect(parser, TOK_RBRACE, "förväntade '}' efter postens fält",
                NULL)) {
        free(fields.items);
        return false;
    }
    Expr *expr = make_expr(parser->arena, EXPR_RECORD, line);
    expr->field_count = fields.count;
    expr->fields = vec_finish(parser->arena, &fields);
    *out = expr;
    return true;
}

static bool parse_if_expr(Parser *parser, int line, Expr **out) {
    if (!expect(parser, TOK_IF, "förväntade 'om'", NULL)) return false;
    skip_newlines(parser);
    Expr *cond = NULL;
    if (!parse_expr(parser, &cond)) return false;
    skip_newlines(parser);
    if (!expect(parser, TOK_THEN, "förväntade 'då' i om-uttrycket", NULL)) {
        return false;
    }
    skip_newlines(parser);
    Expr *then_branch = NULL;
    if (!parse_expr(parser, &then_branch)) return false;
    skip_newlines(parser);
    if (!expect(parser, TOK_ELSE, "förväntade 'annars' i om-uttrycket", NULL)) {
        return false;
    }
    skip_newlines(parser);
    Expr *else_branch = NULL;
    if (!parse_expr(parser, &else_branch)) return false;
    Expr *expr = make_expr(parser->arena, EXPR_IF, line);
    expr->a = cond;
    expr->b = then_branch;
    expr->c = else_branch;
    *out = expr;
    return true;
}

static bool parse_fn_expr(Parser *parser, int line, Expr **out) {
    if (!expect(parser, TOK_FN, "förväntade 'funktion'", NULL)) return false;
    if (!expect(parser, TOK_LPAREN, "förväntade '(' efter 'funktion'", NULL)) {
        return false;
    }
    skip_newlines(parser);
    Vec params = vec_new(sizeof(Str));
    if (!at(parser, TOK_RPAREN)) {
        for (;;) {
            Str param = {0};
            if (!expect_ident(parser, "förväntade ett parameternamn i funktion(...)",
                              &param)) {
                free(params.items);
                return false;
            }
            for (size_t i = 0; i < params.count; i++) {
                Str *previous = (Str *)params.items + i;
                if (str_eq(*previous, param)) {
                    free(params.items);
                    return parser_error(
                        parser, line, "dubblettparameter '%.*s' i funktionen",
                        (int)param.len, param.data);
                }
            }
            *(Str *)vec_push(&params) = param;
            skip_newlines(parser);
            if (at(parser, TOK_COMMA)) {
                bump(parser);
                skip_newlines(parser);
            } else {
                break;
            }
        }
    }
    if (!expect(parser, TOK_RPAREN,
                "förväntade ')' efter funktionens parametrar", NULL)) {
        free(params.items);
        return false;
    }
    if (!expect(parser, TOK_ARROW,
                "förväntade '=>' före funktionskroppen", NULL)) {
        free(params.items);
        return false;
    }
    skip_newlines(parser);
    Expr *body = NULL;
    if (!parse_expr(parser, &body)) {
        free(params.items);
        return false;
    }
    Expr *expr = make_expr(parser->arena, EXPR_FUNC, line);
    expr->param_count = params.count;
    expr->params = vec_finish(parser->arena, &params);
    expr->a = body;
    *out = expr;
    return true;
}

static bool parse_primary(Parser *parser, Expr **out) {
    Token tok = *peek(parser);
    switch (tok.kind) {
        case TOK_NUM:
            bump(parser);
            {
                Expr *expr = make_expr(parser->arena, EXPR_NUM, tok.line);
                expr->number = tok.number;
                *out = expr;
            }
            return true;
        case TOK_STR:
            bump(parser);
            {
                Expr *expr = make_expr(parser->arena, EXPR_STR, tok.line);
                expr->text = tok.text;
                *out = expr;
            }
            return true;
        case TOK_TRUE:
        case TOK_FALSE:
        case TOK_NIL: {
            bump(parser);
            ExprKind kind = tok.kind == TOK_TRUE ? EXPR_BOOL
                            : tok.kind == TOK_FALSE ? EXPR_BOOL : EXPR_NIL;
            Expr *expr = make_expr(parser->arena, kind, tok.line);
            expr->boolean = tok.kind == TOK_TRUE;
            *out = expr;
            return true;
        }
        case TOK_IDENT:
            bump(parser);
            {
                Expr *expr = make_expr(parser->arena, EXPR_IDENT, tok.line);
                expr->text = tok.text;
                *out = expr;
            }
            return true;
        case TOK_LPAREN: {
            bump(parser);
            skip_newlines(parser);
            Expr *inner = NULL;
            if (!parse_expr(parser, &inner)) return false;
            skip_newlines(parser);
            if (!expect(parser, TOK_RPAREN,
                        "förväntade ')' efter parentesuttrycket", NULL)) {
                return false;
            }
            *out = inner;
            return true;
        }
        case TOK_LBRACKET: return parse_list(parser, tok.line, out);
        case TOK_LBRACE: return parse_record(parser, tok.line, out);
        case TOK_IF: return parse_if_expr(parser, tok.line, out);
        case TOK_FN: return parse_fn_expr(parser, tok.line, out);
        default: {
            Buf described;
            buf_init(&described);
            describe_token(&described, &tok);
            bool result = parser_error(
                parser, tok.line, "förväntade ett uttryck, hittade %s",
                described.data == NULL ? "" : described.data);
            buf_free(&described);
            return result;
        }
    }
}

bool flux_parse(Arena *arena, TokenVec tokens, Program *out, FluxError *error) {
    Parser parser = {0};
    parser.items = tokens.items;
    parser.count = tokens.count;
    parser.pos = 0;
    parser.arena = arena;
    parser.error = error;
    Vec statements = vec_new(sizeof(Stmt));
    skip_separators(&parser);
    while (!at(&parser, TOK_EOF)) {
        Stmt *stmt = NULL;
        if (!parse_stmt(&parser, &stmt)) {
            free(statements.items);
            return false;
        }
        *(Stmt *)vec_push(&statements) = *stmt;
        if (at(&parser, TOK_NEWLINE) || at(&parser, TOK_SEMI)) {
            skip_separators(&parser);
        } else if (!at(&parser, TOK_EOF)) {
            Token *tok = peek(&parser);
            Buf described;
            buf_init(&described);
            describe_token(&described, tok);
            bool result = parser_error(
                &parser, tok->line,
                "oväntat %s efter ett påstående; använd radbrytning eller ';' som avgränsare",
                described.data == NULL ? "" : described.data);
            buf_free(&described);
            free(statements.items);
            return result;
        }
    }
    out->count = statements.count;
    out->items = vec_finish(arena, &statements);
    return true;
}
