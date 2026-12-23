#ifndef FLUX_AST_H
#define FLUX_AST_H

#include "common.h"
#include "flux.h"

typedef enum {
    TOK_IDENT,
    TOK_NUM,
    TOK_STR,
    TOK_SOURCE,
    TOK_NODE,
    TOK_SINK,
    TOK_FN,
    TOK_VAR,
    TOK_IF,
    TOK_THEN,
    TOK_ELSE,
    TOK_WHILE,
    TOK_RETURN,
    TOK_TRUE,
    TOK_FALSE,
    TOK_NIL,
    TOK_AND,
    TOK_OR,
    TOK_NOT,
    TOK_PLUS,
    TOK_MINUS,
    TOK_STAR,
    TOK_SLASH,
    TOK_PERCENT,
    TOK_EQEQ,
    TOK_NOTEQ,
    TOK_LT,
    TOK_LE,
    TOK_GT,
    TOK_GE,
    TOK_ASSIGN,
    TOK_ARROW,
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_LBRACKET,
    TOK_RBRACKET,
    TOK_LBRACE,
    TOK_RBRACE,
    TOK_COMMA,
    TOK_COLON,
    TOK_DOT,
    TOK_SEMI,
    TOK_NEWLINE,
    TOK_EOF
} TokenKind;

typedef struct {
    TokenKind kind;
    int line;
    Str text;
    double number;
} Token;

typedef struct {
    Token *items;
    size_t count;
    size_t cap;
} TokenVec;

bool flux_lex(Arena *arena, const char *source, size_t length, TokenVec *out,
              FluxError *error);
void flux_tokens_free(TokenVec *tokens);

typedef enum { UNARY_NEG, UNARY_NOT } UnOp;
typedef enum {
    BIN_ADD,
    BIN_SUB,
    BIN_MUL,
    BIN_DIV,
    BIN_MOD,
    BIN_EQ,
    BIN_NE,
    BIN_LT,
    BIN_LE,
    BIN_GT,
    BIN_GE,
    BIN_AND,
    BIN_OR
} BinOp;

typedef enum {
    EXPR_NUM,
    EXPR_STR,
    EXPR_BOOL,
    EXPR_NIL,
    EXPR_LIST,
    EXPR_RECORD,
    EXPR_IDENT,
    EXPR_FUNC,
    EXPR_CALL,
    EXPR_INDEX,
    EXPR_FIELD,
    EXPR_UNARY,
    EXPR_BINARY,
    EXPR_IF
} ExprKind;

typedef struct Expr Expr;

typedef struct {
    Str key;
    Expr *value;
} RecordField;

struct Expr {
    ExprKind kind;
    int line;
    double number;
    bool boolean;
    Str text;
    Expr **items;
    size_t count;
    RecordField *fields;
    size_t field_count;
    Str *params;
    size_t param_count;
    UnOp unary_op;
    BinOp binary_op;
    Expr *a;
    Expr *b;
    Expr *c;
    Expr *d;
};

typedef enum { DECL_SOURCE, DECL_NODE, DECL_SINK } DeclKind;

typedef enum {
    STMT_DECL,
    STMT_PRINT,
    STMT_VAR,
    STMT_ASSIGN,
    STMT_FUNC,
    STMT_IF,
    STMT_WHILE,
    STMT_RETURN,
    STMT_EXPR
} StmtKind;

typedef struct Stmt Stmt;

typedef struct {
    Stmt *items;
    size_t count;
} StmtList;

struct Stmt {
    StmtKind kind;
    int line;
    DeclKind decl_kind;
    Str name;
    Expr *expr;
    Str *params;
    size_t param_count;
    StmtList body;
    StmtList then_branch;
    StmtList else_branch;
    bool has_else;
    bool has_value;
};

typedef struct {
    Stmt *items;
    size_t count;
} Program;

bool flux_parse(Arena *arena, TokenVec tokens, Program *out, FluxError *error);

typedef struct {
    Str name;
    DeclKind kind;
    int line;
    Str *deps;
    size_t dep_count;
    Expr *expr;
} DeclInfo;

typedef struct {
    DeclInfo *decls;
    size_t count;
} Analysis;

bool flux_analyze(Arena *arena, const Program *program, Analysis *out,
                  FluxError *error);
bool flux_run_program(Arena *arena, const Program *program, Buf *output,
                      FluxError *error);

bool flux_is_builtin(Str name);
const char *decl_kind_name(DeclKind kind);

#endif
