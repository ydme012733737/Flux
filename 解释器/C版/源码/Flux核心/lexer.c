#include "flux_ast.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void flux_error_init(FluxError *error) {
    error->line = 0;
    error->message = NULL;
}

void flux_error_free(FluxError *error) {
    clear_error_msg(&error->message);
    error->line = 0;
}

static bool lex_error(FluxError *error, int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) {
        formatted = strdup("okänt lexikalt fel");
    }
    clear_error_msg(&error->message);
    error->line = line;
    error->message = formatted;
    return false;
}

static bool token_push(TokenVec *tokens, Token tok) {
    if (tokens->count == tokens->cap) {
        size_t cap = tokens->cap == 0 ? 128 : tokens->cap * 2;
        Token *next = realloc(tokens->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        tokens->items = next;
        tokens->cap = cap;
    }
    tokens->items[tokens->count++] = tok;
    return true;
}

static bool token_simple(TokenVec *tokens, TokenKind kind, int line) {
    Token tok = {0};
    tok.kind = kind;
    tok.line = line;
    return token_push(tokens, tok);
}

static TokenKind keyword_for(Str word) {
    if (str_eq_cstr(word, "källa")) return TOK_SOURCE;
    if (str_eq_cstr(word, "nod")) return TOK_NODE;
    if (str_eq_cstr(word, "sänka")) return TOK_SINK;
    if (str_eq_cstr(word, "funktion")) return TOK_FN;
    if (str_eq_cstr(word, "variabel")) return TOK_VAR;
    if (str_eq_cstr(word, "om")) return TOK_IF;
    if (str_eq_cstr(word, "då")) return TOK_THEN;
    if (str_eq_cstr(word, "annars")) return TOK_ELSE;
    if (str_eq_cstr(word, "medan")) return TOK_WHILE;
    if (str_eq_cstr(word, "retur")) return TOK_RETURN;
    if (str_eq_cstr(word, "sant")) return TOK_TRUE;
    if (str_eq_cstr(word, "falskt")) return TOK_FALSE;
    if (str_eq_cstr(word, "inget")) return TOK_NIL;
    if (str_eq_cstr(word, "och")) return TOK_AND;
    if (str_eq_cstr(word, "eller")) return TOK_OR;
    if (str_eq_cstr(word, "inte")) return TOK_NOT;
    return TOK_IDENT;
}

static bool ident_continue(uint32_t cp) {
    return cp_is_alnum(cp) || cp == '_' || (cp >= 0x0300 && cp <= 0x036F);
}

bool flux_lex(Arena *arena, const char *source, size_t length, TokenVec *out,
              FluxError *error) {
    memset(out, 0, sizeof(*out));
    if (!utf8_valid(source, length)) {
        return lex_error(error, 1, "ogiltig UTF-8 i källkoden");
    }
    size_t pos = 0;
    int line = 1;
    while (pos < length) {
        size_t before = pos;
        uint32_t cp = 0;
        if (utf8_next(source, length, &pos, &cp) == 0) {
            return lex_error(error, line, "ogiltig UTF-8 i källkoden");
        }
        if (cp == '\n') {
            token_simple(out, TOK_NEWLINE, line);
            line++;
            continue;
        }
        if (cp == '\r' || cp == ' ' || cp == '\t') {
            continue;
        }
        if (cp == '#') {
            while (pos < length && source[pos] != '\n') {
                pos++;
            }
            continue;
        }
        if (cp == '"') {
            int start_line = line;
            Buf text;
            buf_init(&text);
            bool closed = false;
            while (pos < length) {
                size_t cp_before = pos;
                uint32_t ch = 0;
                int n = utf8_next(source, length, &pos, &ch);
                if (n == 0) {
                    buf_free(&text);
                    return lex_error(error, line, "ogiltig UTF-8 i källkoden");
                }
                if (ch == '"') {
                    closed = true;
                    break;
                }
                if (ch == '\n') {
                    buf_free(&text);
                    return lex_error(
                        error, start_line,
                        "osträngad strängliteral (radbrytning inuti strängen)");
                }
                if (ch == '\\') {
                    if (pos >= length) {
                        break;
                    }
                    size_t esc_before = pos;
                    uint32_t esc = 0;
                    if (utf8_next(source, length, &pos, &esc) == 0) {
                        (void)esc_before;
                        buf_free(&text);
                        return lex_error(error, line, "ogiltig UTF-8 i källkoden");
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
                            bool ok = lex_error(error, line,
                                                "okänd escape-sekvens '\\%s'",
                                                shown.data == NULL ? "" : shown.data);
                            buf_free(&shown);
                            buf_free(&text);
                            return ok;
                        }
                    }
                    continue;
                }
                buf_append_cp(&text, ch);
                (void)cp_before;
            }
            if (!closed) {
                buf_free(&text);
                return lex_error(error, start_line, "osträngad strängliteral");
            }
            Token tok = {0};
            tok.kind = TOK_STR;
            tok.line = start_line;
            tok.text = str_from_bytes(arena, text.data == NULL ? "" : text.data,
                                      text.len);
            buf_free(&text);
            token_push(out, tok);
            continue;
        }
        if (cp >= '0' && cp <= '9') {
            size_t start = before;
            while (pos < length && source[pos] >= '0' && source[pos] <= '9') {
                pos++;
            }
            if (pos + 1 < length && source[pos] == '.' &&
                source[pos + 1] >= '0' && source[pos + 1] <= '9') {
                pos++;
                while (pos < length && source[pos] >= '0' && source[pos] <= '9') {
                    pos++;
                }
            }
            char *number_text = arena_strndup(arena, source + start, pos - start);
            char *end = NULL;
            double value = strtod(number_text, &end);
            if (end == number_text || *end != '\0') {
                return lex_error(error, line, "ogiltig taliteral '%s'", number_text);
            }
            Token tok = {0};
            tok.kind = TOK_NUM;
            tok.line = line;
            tok.number = value;
            token_push(out, tok);
            continue;
        }
        if (cp_is_alpha(cp) || cp == '_') {
            size_t start = before;
            while (pos < length) {
                size_t p = pos;
                uint32_t next = 0;
                int n = utf8_next(source, length, &p, &next);
                if (n == 0 || !ident_continue(next)) {
                    break;
                }
                pos = p;
            }
            Str word = str_from_bytes(arena, source + start, pos - start);
            Token tok = {0};
            tok.kind = keyword_for(word);
            tok.line = line;
            tok.text = word;
            token_push(out, tok);
            continue;
        }

        bool two = pos < length;
        unsigned char next = two ? (unsigned char)source[pos] : 0;
        switch (cp) {
            case '=':
                if (next == '=') {
                    token_simple(out, TOK_EQEQ, line);
                    pos++;
                } else if (next == '>') {
                    token_simple(out, TOK_ARROW, line);
                    pos++;
                } else {
                    token_simple(out, TOK_ASSIGN, line);
                }
                break;
            case '!':
                if (next == '=') {
                    token_simple(out, TOK_NOTEQ, line);
                    pos++;
                } else {
                    return lex_error(error, line,
                                     "oväntat tecken '!' (använd 'inte' för negation)");
                }
                break;
            case '<':
                if (next == '=') {
                    token_simple(out, TOK_LE, line);
                    pos++;
                } else {
                    token_simple(out, TOK_LT, line);
                }
                break;
            case '>':
                if (next == '=') {
                    token_simple(out, TOK_GE, line);
                    pos++;
                } else {
                    token_simple(out, TOK_GT, line);
                }
                break;
            case '+': token_simple(out, TOK_PLUS, line); break;
            case '-': token_simple(out, TOK_MINUS, line); break;
            case '*': token_simple(out, TOK_STAR, line); break;
            case '/': token_simple(out, TOK_SLASH, line); break;
            case '%': token_simple(out, TOK_PERCENT, line); break;
            case '(': token_simple(out, TOK_LPAREN, line); break;
            case ')': token_simple(out, TOK_RPAREN, line); break;
            case '[': token_simple(out, TOK_LBRACKET, line); break;
            case ']': token_simple(out, TOK_RBRACKET, line); break;
            case '{': token_simple(out, TOK_LBRACE, line); break;
            case '}': token_simple(out, TOK_RBRACE, line); break;
            case ',': token_simple(out, TOK_COMMA, line); break;
            case ':': token_simple(out, TOK_COLON, line); break;
            case '.': token_simple(out, TOK_DOT, line); break;
            case ';': token_simple(out, TOK_SEMI, line); break;
            default: {
                Buf shown;
                buf_init(&shown);
                buf_append_cp(&shown, cp);
                bool ok = lex_error(error, line, "oväntat tecken '%s'",
                                    shown.data == NULL ? "" : shown.data);
                buf_free(&shown);
                return ok;
            }
        }
        (void)cp;
    }
    token_simple(out, TOK_EOF, line);
    return true;
}

void flux_tokens_free(TokenVec *tokens) {
    free(tokens->items);
    tokens->items = NULL;
    tokens->count = 0;
    tokens->cap = 0;
}

const char *decl_kind_name(DeclKind kind) {
    switch (kind) {
        case DECL_SOURCE: return "source";
        case DECL_NODE: return "node";
        default: return "sink";
    }
}
