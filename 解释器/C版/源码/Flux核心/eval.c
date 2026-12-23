#include "flux_ast.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    VAL_NIL,
    VAL_BOOL,
    VAL_NUM,
    VAL_STR,
    VAL_LIST,
    VAL_RECORD,
    VAL_FUNC,
    VAL_USERFUNC,
    VAL_BUILTIN
} ValueKind;

typedef struct Value Value;
typedef struct Binding Binding;

typedef struct {
    Value *items;
    size_t count;
} ValueList;

typedef struct RecordItem RecordItem;

typedef struct {
    RecordItem *items;
    size_t count;
} ValueRecord;

typedef struct {
    Str *params;
    size_t param_count;
    Expr *body;
    Binding *captured;
    size_t capture_count;
} FuncValue;

typedef struct {
    Str name;
    Str *params;
    size_t param_count;
    StmtList body;
    Binding *captured;
    size_t capture_count;
} UserFunc;

struct Value {
    ValueKind kind;
    union {
        bool boolean;
        double number;
        Str string;
        ValueList list;
        ValueRecord record;
        FuncValue *func;
        UserFunc *userfunc;
        const char *builtin;
    } as;
};

struct RecordItem {
    Value value;
    Str key;
};

struct Binding {
    Str name;
    Value value;
};

typedef struct {
    Binding *items;
    size_t count;
    size_t cap;
} Scope;

typedef struct {
    Scope *items;
    size_t count;
    size_t cap;
} Scopes;

typedef struct {
    Str name;
    UserFunc *value;
} FuncEntry;

typedef struct {
    Arena *arena;
    const Analysis *analysis;
    Binding *globals;
    size_t global_count;
    size_t global_cap;
    FuncEntry *funcs;
    size_t func_count;
    size_t func_cap;
    unsigned char *decl_state;
    Buf *out;
    FluxError *error;
} Evaluator;

typedef struct {
    bool is_return;
    Value value;
} Flow;

static Value value_nil(void) {
    Value value = {0};
    value.kind = VAL_NIL;
    return value;
}

static Value value_bool(bool boolean) {
    Value value = {0};
    value.kind = VAL_BOOL;
    value.as.boolean = boolean;
    return value;
}

static Value value_num(double number) {
    Value value = {0};
    value.kind = VAL_NUM;
    value.as.number = number;
    return value;
}

static Value value_str(Str string) {
    Value value = {0};
    value.kind = VAL_STR;
    value.as.string = string;
    return value;
}

static const char *type_name(const Value *value) {
    switch (value->kind) {
        case VAL_NIL: return "inget";
        case VAL_BOOL: return "boolesk";
        case VAL_NUM: return "tal";
        case VAL_STR: return "sträng";
        case VAL_LIST: return "lista";
        case VAL_RECORD: return "post";
        case VAL_FUNC:
        case VAL_USERFUNC: return "funktion";
        case VAL_BUILTIN: return "inbyggd funktion";
    }
    return "okänd";
}

static bool eval_error(Evaluator *ev, int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) formatted = strdup("okänt utvärderingsfel");
    clear_error_msg(&ev->error->message);
    ev->error->line = line;
    ev->error->message = formatted;
    return false;
}

/* ------------------------------------------------------------------ repr */

static void format_key(Buf *out, Str key) {
    size_t pos = 0;
    uint32_t first = 0;
    int n = key.len == 0 ? 0 : utf8_next(key.data, key.len, &pos, &first);
    bool valid = n > 0 && (cp_is_alpha(first) || first == '_');
    while (valid && pos < key.len) {
        size_t before = pos;
        uint32_t cp = 0;
        if (utf8_next(key.data, key.len, &pos, &cp) == 0) {
            pos = before + 1;
            valid = false;
            break;
        }
        if (!(cp_is_alnum(cp) || cp == '_' ||
              (cp >= 0x0300 && cp <= 0x036F))) {
            valid = false;
        }
    }
    if (valid) {
        buf_append_bytes(out, key.data, key.len);
        return;
    }
    buf_append_char(out, '"');
    for (size_t i = 0; i < key.len; i++) {
        char c = key.data[i];
        switch (c) {
            case '"': buf_append_cstr(out, "\\\""); break;
            case '\\': buf_append_cstr(out, "\\\\"); break;
            case '\n': buf_append_cstr(out, "\\n"); break;
            case '\r': buf_append_cstr(out, "\\r"); break;
            case '\t': buf_append_cstr(out, "\\t"); break;
            default: buf_append_char(out, c); break;
        }
    }
    buf_append_char(out, '"');
}

static void format_repr(Buf *out, const Value *value) {
    switch (value->kind) {
        case VAL_NIL: buf_append_cstr(out, "inget"); break;
        case VAL_BOOL: buf_append_cstr(out, value->as.boolean ? "sant" : "falskt"); break;
        case VAL_NUM: format_number(out, value->as.number); break;
        case VAL_STR:
            buf_append_char(out, '"');
            for (size_t i = 0; i < value->as.string.len; i++) {
                char c = value->as.string.data[i];
                switch (c) {
                    case '"': buf_append_cstr(out, "\\\""); break;
                    case '\\': buf_append_cstr(out, "\\\\"); break;
                    case '\n': buf_append_cstr(out, "\\n"); break;
                    case '\r': buf_append_cstr(out, "\\r"); break;
                    case '\t': buf_append_cstr(out, "\\t"); break;
                    default: buf_append_char(out, c); break;
                }
            }
            buf_append_char(out, '"');
            break;
        case VAL_LIST:
            buf_append_char(out, '[');
            for (size_t i = 0; i < value->as.list.count; i++) {
                if (i > 0) buf_append_cstr(out, ", ");
                format_repr(out, &value->as.list.items[i]);
            }
            buf_append_char(out, ']');
            break;
        case VAL_RECORD:
            buf_append_char(out, '{');
            for (size_t i = 0; i < value->as.record.count; i++) {
                if (i > 0) buf_append_cstr(out, ", ");
                format_key(out, value->as.record.items[i].key);
                buf_append_cstr(out, ": ");
                format_repr(out, &value->as.record.items[i].value);
            }
            buf_append_char(out, '}');
            break;
        case VAL_FUNC:
        case VAL_USERFUNC:
            buf_append_cstr(out, "<funktion>");
            break;
        case VAL_BUILTIN:
            buf_printf(out, "<inbyggd %s>", value->as.builtin);
            break;
    }
}

static void format_display(Buf *out, const Value *value) {
    if (value->kind == VAL_STR) {
        buf_append_bytes(out, value->as.string.data, value->as.string.len);
    } else {
        format_repr(out, value);
    }
}

static bool truthy(const Value *value) {
    switch (value->kind) {
        case VAL_NIL: return false;
        case VAL_BOOL: return value->as.boolean;
        case VAL_NUM: return value->as.number != 0.0;
        case VAL_STR: return value->as.string.len != 0;
        case VAL_LIST: return value->as.list.count != 0;
        case VAL_RECORD: return value->as.record.count != 0;
        case VAL_FUNC:
        case VAL_USERFUNC:
        case VAL_BUILTIN: return true;
    }
    return false;
}

static bool equal_values(const Value *left, const Value *right) {
    if (left->kind != right->kind) return false;
    switch (left->kind) {
        case VAL_NIL: return true;
        case VAL_BOOL: return left->as.boolean == right->as.boolean;
        case VAL_NUM: return left->as.number == right->as.number;
        case VAL_STR: return str_eq(left->as.string, right->as.string);
        case VAL_LIST:
            if (left->as.list.count != right->as.list.count) return false;
            for (size_t i = 0; i < left->as.list.count; i++) {
                if (!equal_values(&left->as.list.items[i],
                                  &right->as.list.items[i])) return false;
            }
            return true;
        case VAL_RECORD:
            if (left->as.record.count != right->as.record.count) return false;
            for (size_t i = 0; i < left->as.record.count; i++) {
                RecordItem *item = &left->as.record.items[i];
                bool found = false;
                for (size_t j = 0; j < right->as.record.count; j++) {
                    if (str_eq(item->key, right->as.record.items[j].key)) {
                        found = equal_values(&item->value,
                                             &right->as.record.items[j].value);
                        break;
                    }
                }
                if (!found) return false;
            }
            return true;
        case VAL_FUNC: return left->as.func == right->as.func;
        case VAL_USERFUNC: return left->as.userfunc == right->as.userfunc;
        case VAL_BUILTIN: return left->as.builtin == right->as.builtin;
    }
    return false;
}

static Value *record_get(ValueRecord *record, Str key) {
    for (size_t i = 0; i < record->count; i++) {
        if (str_eq(record->items[i].key, key)) return &record->items[i].value;
    }
    return NULL;
}

/* ---------------------------------------------------------- scope helpers */

static void scope_push(Scopes *scopes) {
    if (scopes->count == scopes->cap) {
        size_t cap = scopes->cap == 0 ? 8 : scopes->cap * 2;
        Scope *next = realloc(scopes->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        scopes->items = next;
        scopes->cap = cap;
    }
    memset(&scopes->items[scopes->count], 0, sizeof(Scope));
    scopes->count++;
}

static void scope_pop(Scopes *scopes) {
    Scope *scope = &scopes->items[--scopes->count];
    free(scope->items);
    memset(scope, 0, sizeof(*scope));
}

static void scopes_free(Scopes *scopes) {
    while (scopes->count > 0) scope_pop(scopes);
    free(scopes->items);
    scopes->items = NULL;
    scopes->cap = 0;
}

static void scope_push_binding(Scope *scope, Str name, Value value) {
    if (scope->count == scope->cap) {
        size_t cap = scope->cap == 0 ? 8 : scope->cap * 2;
        Binding *next = realloc(scope->items, cap * sizeof(*next));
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

static void scopes_push(Scopes *scopes, Str name, Value value) {
    scope_push_binding(&scopes->items[scopes->count - 1], name, value);
}

static void scopes_push_copied(Scopes *scopes, Binding *captured,
                               size_t capture_count) {
    scope_push(scopes);
    Scope *target = &scopes->items[scopes->count - 1];
    if (capture_count == 0) return;
    target->items = malloc(capture_count * sizeof(*target->items));
    if (target->items == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    memcpy(target->items, captured, capture_count * sizeof(*target->items));
    target->count = capture_count;
    target->cap = capture_count;
}

static Binding *flatten_scopes(Evaluator *ev, Scopes *scopes, size_t *out_count) {
    size_t total = 0;
    for (size_t i = 0; i < scopes->count; i++) total += scopes->items[i].count;
    Binding *flat = NULL;
    if (total > 0) {
        flat = arena_alloc(ev->arena, total * sizeof(*flat));
        size_t at = 0;
        for (size_t i = 0; i < scopes->count; i++) {
            for (size_t j = 0; j < scopes->items[i].count; j++) {
                flat[at++] = scopes->items[i].items[j];
            }
        }
    }
    *out_count = total;
    return flat;
}

static Binding *scope_lookup(Binding *scope, size_t scope_count, Str name) {
    for (size_t i = scope_count; i > 0; i--) {
        if (str_eq(scope[i - 1].name, name)) return &scope[i - 1];
    }
    return NULL;
}

static Binding *globals_find(Evaluator *ev, Str name) {
    for (size_t i = 0; i < ev->global_count; i++) {
        if (str_eq(ev->globals[i].name, name)) return &ev->globals[i];
    }
    return NULL;
}

static void globals_set(Evaluator *ev, Str name, Value value) {
    Binding *found = globals_find(ev, name);
    if (found != NULL) {
        found->value = value;
        return;
    }
    if (ev->global_count == ev->global_cap) {
        size_t cap = ev->global_cap == 0 ? 16 : ev->global_cap * 2;
        Binding *next = realloc(ev->globals, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        ev->globals = next;
        ev->global_cap = cap;
    }
    ev->globals[ev->global_count].name = name;
    ev->globals[ev->global_count].value = value;
    ev->global_count++;
}

static UserFunc *funcs_find(Evaluator *ev, Str name) {
    for (size_t i = 0; i < ev->func_count; i++) {
        if (str_eq(ev->funcs[i].name, name)) return ev->funcs[i].value;
    }
    return NULL;
}

static void funcs_add(Evaluator *ev, Str name, UserFunc *value) {
    if (ev->func_count == ev->func_cap) {
        size_t cap = ev->func_cap == 0 ? 16 : ev->func_cap * 2;
        FuncEntry *next = realloc(ev->funcs, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        ev->funcs = next;
        ev->func_cap = cap;
    }
    ev->funcs[ev->func_count].name = name;
    ev->funcs[ev->func_count].value = value;
    ev->func_count++;
}

static long decl_find(Evaluator *ev, Str name) {
    for (size_t i = 0; i < ev->analysis->count; i++) {
        if (str_eq(ev->analysis->decls[i].name, name)) return (long)i;
    }
    return -1;
}

/* -------------------------------------------------------------- evaluator */

static bool eval(Evaluator *ev, Expr *expr, Binding *scope, size_t scope_count,
                 Value *out);
static bool demand_decl(Evaluator *ev, Str name, int line, Value *out);
static bool apply(Evaluator *ev, Value function, Value *args, size_t argc,
                  int line, Value *out);
static bool exec_stmts(Evaluator *ev, StmtList list, Scopes *scopes,
                       bool top_level, bool allow_return, Flow *flow);
static bool exec_block(Evaluator *ev, StmtList body, Scopes *scopes,
                       bool allow_return, Flow *flow);

static bool eval_in_scopes(Evaluator *ev, Expr *expr, Scopes *scopes,
                           Value *out) {
    size_t count = 0;
    Binding *flat = flatten_scopes(ev, scopes, &count);
    return eval(ev, expr, flat, count, out);
}

static bool number_arg(Evaluator *ev, const Value *value, const char *what,
                       int line, double *out) {
    if (value->kind == VAL_NUM) {
        *out = value->as.number;
        return true;
    }
    return eval_error(ev, line, "%s förväntar ett tal, fick %s", what,
                      type_name(value));
}

static bool integer_arg(Evaluator *ev, const Value *value, const char *what,
                        int line, long long *out) {
    double number = 0;
    if (!number_arg(ev, value, what, line, &number)) return false;
    if (!isfinite(number) || trunc(number) != number) {
        Buf shown;
        buf_init(&shown);
        format_number(&shown, number);
        bool result = eval_error(ev, line, "%s förväntar ett heltal, fick %s",
                                 what, shown.data == NULL ? "" : shown.data);
        buf_free(&shown);
        return result;
    }
    if (number > (double)LLONG_MAX) {
        *out = LLONG_MAX;
    } else if (number < (double)LLONG_MIN) {
        *out = LLONG_MIN;
    } else {
        *out = (long long)number;
    }
    return true;
}

static bool string_arg(Evaluator *ev, const Value *value, const char *what,
                       int line, Str *out) {
    if (value->kind == VAL_STR) {
        *out = value->as.string;
        return true;
    }
    return eval_error(ev, line, "%s förväntar en sträng, fick %s", what,
                      type_name(value));
}

static bool list_arg(Evaluator *ev, const Value *value, const char *what,
                     int line, ValueList *out) {
    if (value->kind == VAL_LIST) {
        *out = value->as.list;
        return true;
    }
    return eval_error(ev, line, "%s förväntar en lista, fick %s", what,
                      type_name(value));
}

static bool builtin_lookup(Str name, const char **out) {
    for (size_t i = 0; i < flux_builtin_count(); i++) {
        const char *builtin = flux_builtin_name(i);
        if (str_eq_cstr(name, builtin)) {
            *out = builtin;
            return true;
        }
    }
    return false;
}

static bool eval_ident(Evaluator *ev, Expr *expr, Binding *scope,
                       size_t scope_count, Value *out) {
    Binding *local = scope_lookup(scope, scope_count, expr->text);
    if (local != NULL) {
        *out = local->value;
        return true;
    }
    Binding *global = globals_find(ev, expr->text);
    if (global != NULL) {
        *out = global->value;
        return true;
    }
    if (decl_find(ev, expr->text) >= 0) {
        return demand_decl(ev, expr->text, expr->line, out);
    }
    UserFunc *func = funcs_find(ev, expr->text);
    if (func != NULL) {
        Value value = {0};
        value.kind = VAL_USERFUNC;
        value.as.userfunc = func;
        *out = value;
        return true;
    }
    const char *builtin = NULL;
    if (builtin_lookup(expr->text, &builtin)) {
        Value value = {0};
        value.kind = VAL_BUILTIN;
        value.as.builtin = builtin;
        *out = value;
        return true;
    }
    return eval_error(ev, expr->line, "okänt namn '%.*s' vid utvärderingen",
                      (int)expr->text.len, expr->text.data);
}

static bool binary(Evaluator *ev, BinOp op, const Value *left,
                   const Value *right, int line, Value *out) {
    if (op == BIN_ADD) {
        if (left->kind == VAL_NUM && right->kind == VAL_NUM) {
            *out = value_num(left->as.number + right->as.number);
            return true;
        }
        if (left->kind == VAL_STR && right->kind == VAL_STR) {
            *out = value_str(str_concat(ev->arena, left->as.string,
                                        right->as.string));
            return true;
        }
        if (left->kind == VAL_LIST && right->kind == VAL_LIST) {
            size_t count = left->as.list.count + right->as.list.count;
            ValueList list = {0};
            list.count = count;
            if (count > 0) {
                list.items = arena_alloc(ev->arena, count * sizeof(Value));
                if (left->as.list.count > 0) {
                    memcpy(list.items, left->as.list.items,
                           left->as.list.count * sizeof(Value));
                }
                if (right->as.list.count > 0) {
                    memcpy(list.items + left->as.list.count,
                           right->as.list.items,
                           right->as.list.count * sizeof(Value));
                }
            }
            *out = value_nil();
            out->kind = VAL_LIST;
            out->as.list = list;
            return true;
        }
        return eval_error(
            ev, line,
            "'+' förväntar två tal, två strängar eller två listor, fick %s och %s",
            type_name(left), type_name(right));
    }
    if (op == BIN_SUB || op == BIN_MUL || op == BIN_DIV || op == BIN_MOD) {
        double a = 0, b = 0;
        if (!number_arg(ev, left, "aritmetik", line, &a) ||
            !number_arg(ev, right, "aritmetik", line, &b)) return false;
        if ((op == BIN_DIV || op == BIN_MOD) && b == 0.0) {
            return eval_error(ev, line, "delning med noll");
        }
        double result = 0;
        switch (op) {
            case BIN_SUB: result = a - b; break;
            case BIN_MUL: result = a * b; break;
            case BIN_DIV: result = a / b; break;
            case BIN_MOD: result = fmod(a, b); break;
            default: break;
        }
        *out = value_num(result);
        return true;
    }
    if (op == BIN_EQ || op == BIN_NE) {
        bool equal = equal_values(left, right);
        *out = value_bool(op == BIN_EQ ? equal : !equal);
        return true;
    }
    if (op == BIN_LT || op == BIN_LE || op == BIN_GT || op == BIN_GE) {
        bool result = false;
        if (left->kind == VAL_NUM && right->kind == VAL_NUM) {
            double a = left->as.number, b = right->as.number;
            result = op == BIN_LT ? a < b : op == BIN_LE ? a <= b
                     : op == BIN_GT ? a > b : a >= b;
        } else if (left->kind == VAL_STR && right->kind == VAL_STR) {
            size_t min_len = left->as.string.len < right->as.string.len
                           ? left->as.string.len : right->as.string.len;
            int cmp = memcmp(left->as.string.data, right->as.string.data, min_len);
            if (cmp == 0) {
                cmp = (left->as.string.len > right->as.string.len) -
                      (left->as.string.len < right->as.string.len);
            }
            result = op == BIN_LT ? cmp < 0 : op == BIN_LE ? cmp <= 0
                     : op == BIN_GT ? cmp > 0 : cmp >= 0;
        } else {
            return eval_error(
                ev, line,
                "jämförelse förväntar två tal eller två strängar, fick %s och %s",
                type_name(left), type_name(right));
        }
        *out = value_bool(result);
        return true;
    }
    return eval_error(ev, line, "okänd operator");
}

static bool index_value(Evaluator *ev, Value *container, Value *subscript,
                        int line, Value *out) {
    if (container->kind == VAL_LIST) {
        long long raw = 0;
        if (!integer_arg(ev, subscript, "listindex", line, &raw)) return false;
        long long len = (long long)container->as.list.count;
        long long index = raw < 0 ? len + raw : raw;
        if (index < 0 || index >= len) {
            return eval_error(ev, line,
                              "listindex %lld ligger utanför längden %lld",
                              raw, len);
        }
        *out = container->as.list.items[index];
        return true;
    }
    if (container->kind == VAL_STR) {
        long long raw = 0;
        if (!integer_arg(ev, subscript, "strängindex", line, &raw)) return false;
        size_t count = utf8_count_str(container->as.string);
        long long len = (long long)count;
        long long index = raw < 0 ? len + raw : raw;
        if (index < 0 || index >= len) {
            return eval_error(ev, line,
                              "strängindex %lld ligger utanför längden %lld",
                              raw, len);
        }
        size_t pos = 0;
        for (long long i = 0; i < index; i++) {
            uint32_t cp = 0;
            if (utf8_next(container->as.string.data, container->as.string.len,
                          &pos, &cp) == 0) break;
        }
        size_t start = pos;
        uint32_t cp = 0;
        int n = utf8_next(container->as.string.data, container->as.string.len,
                          &pos, &cp);
        if (n == 0) return eval_error(ev, line, "ogiltig sträng");
        *out = value_str(str_from_bytes(ev->arena,
                                       container->as.string.data + start,
                                       (size_t)n));
        return true;
    }
    if (container->kind == VAL_RECORD) {
        Str key = {0};
        if (!string_arg(ev, subscript, "postindex", line, &key)) return false;
        Value *found = record_get(&container->as.record, key);
        if (found != NULL) {
            *out = *found;
            return true;
        }
        return eval_error(ev, line, "posten har inget fält '%.*s'",
                          (int)key.len, key.data);
    }
    return eval_error(
        ev, line,
        "indexering förväntar en lista, sträng eller post, fick %s",
        type_name(container));
}

static bool eval(Evaluator *ev, Expr *expr, Binding *scope, size_t scope_count,
                 Value *out) {
    switch (expr->kind) {
        case EXPR_NUM: *out = value_num(expr->number); return true;
        case EXPR_STR: *out = value_str(expr->text); return true;
        case EXPR_BOOL: *out = value_bool(expr->boolean); return true;
        case EXPR_NIL: *out = value_nil(); return true;
        case EXPR_LIST: {
            ValueList list = {0};
            list.count = expr->count;
            if (expr->count > 0) {
                list.items = arena_alloc(ev->arena, expr->count * sizeof(Value));
                for (size_t i = 0; i < expr->count; i++) {
                    if (!eval(ev, expr->items[i], scope, scope_count,
                              &list.items[i])) return false;
                }
            }
            *out = value_nil();
            out->kind = VAL_LIST;
            out->as.list = list;
            return true;
        }
        case EXPR_RECORD: {
            ValueRecord record = {0};
            record.count = expr->field_count;
            if (expr->field_count > 0) {
                record.items = arena_alloc(ev->arena,
                                          expr->field_count * sizeof(RecordItem));
                for (size_t i = 0; i < expr->field_count; i++) {
                    record.items[i].key = expr->fields[i].key;
                    if (!eval(ev, expr->fields[i].value, scope, scope_count,
                              &record.items[i].value)) return false;
                }
            }
            *out = value_nil();
            out->kind = VAL_RECORD;
            out->as.record = record;
            return true;
        }
        case EXPR_IDENT:
            return eval_ident(ev, expr, scope, scope_count, out);
        case EXPR_FUNC: {
            FuncValue *func = arena_alloc(ev->arena, sizeof(*func));
            func->params = expr->params;
            func->param_count = expr->param_count;
            func->body = expr->a;
            func->capture_count = scope_count;
            if (scope_count > 0) {
                func->captured = arena_alloc(ev->arena,
                                            scope_count * sizeof(Binding));
                memcpy(func->captured, scope, scope_count * sizeof(Binding));
            }
            *out = value_nil();
            out->kind = VAL_FUNC;
            out->as.func = func;
            return true;
        }
        case EXPR_CALL: {
            Value function;
            if (!eval(ev, expr->a, scope, scope_count, &function)) return false;
            Value *args = NULL;
            if (expr->count > 0) {
                args = arena_alloc(ev->arena, expr->count * sizeof(Value));
                for (size_t i = 0; i < expr->count; i++) {
                    if (!eval(ev, expr->items[i], scope, scope_count,
                              &args[i])) return false;
                }
            }
            return apply(ev, function, args, expr->count, expr->line, out);
        }
        case EXPR_INDEX: {
            Value container, subscript;
            if (!eval(ev, expr->a, scope, scope_count, &container)) return false;
            if (!eval(ev, expr->b, scope, scope_count, &subscript)) return false;
            return index_value(ev, &container, &subscript, expr->line, out);
        }
        case EXPR_FIELD: {
            Value container;
            if (!eval(ev, expr->a, scope, scope_count, &container)) return false;
            if (container.kind == VAL_RECORD) {
                Value *found = record_get(&container.as.record, expr->text);
                if (found != NULL) {
                    *out = *found;
                    return true;
                }
                return eval_error(ev, expr->line, "posten har inget fält '%.*s'",
                                  (int)expr->text.len, expr->text.data);
            }
            return eval_error(
                ev, expr->line, "fältåtkomst '.%.*s' förväntar en post, fick %s",
                (int)expr->text.len, expr->text.data, type_name(&container));
        }
        case EXPR_UNARY: {
            Value operand;
            if (!eval(ev, expr->a, scope, scope_count, &operand)) return false;
            if (expr->unary_op == UNARY_NEG) {
                if (operand.kind != VAL_NUM) {
                    return eval_error(ev, expr->line,
                                      "unärt '-' förväntar ett tal, fick %s",
                                      type_name(&operand));
                }
                *out = value_num(-operand.as.number);
                return true;
            }
            *out = value_bool(!truthy(&operand));
            return true;
        }
        case EXPR_BINARY: {
            Value left;
            if (!eval(ev, expr->a, scope, scope_count, &left)) return false;
            if (expr->binary_op == BIN_AND) {
                if (!truthy(&left)) {
                    *out = value_bool(false);
                    return true;
                }
                Value right;
                if (!eval(ev, expr->b, scope, scope_count, &right)) return false;
                *out = value_bool(truthy(&right));
                return true;
            }
            if (expr->binary_op == BIN_OR) {
                if (truthy(&left)) {
                    *out = value_bool(true);
                    return true;
                }
                Value right;
                if (!eval(ev, expr->b, scope, scope_count, &right)) return false;
                *out = value_bool(truthy(&right));
                return true;
            }
            Value right;
            if (!eval(ev, expr->b, scope, scope_count, &right)) return false;
            return binary(ev, expr->binary_op, &left, &right, expr->line, out);
        }
        case EXPR_IF: {
            Value condition;
            if (!eval(ev, expr->a, scope, scope_count, &condition)) return false;
            return eval(ev, truthy(&condition) ? expr->b : expr->c, scope,
                        scope_count, out);
        }
    }
    return eval_error(ev, expr->line, "okänt uttryck");
}

static bool need_arity(Evaluator *ev, const char *name, size_t argc,
                       size_t expected, int line) {
    if (argc == expected) return true;
    return eval_error(ev, line, "%s förväntar %zu argument, fick %zu", name,
                      expected, argc);
}

static bool read_text_file(Evaluator *ev, const char *path, Str *out, int line) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return eval_error(ev, line, "kunde inte läsa filen '%s': %s (os error %d)",
                          path, strerror(errno), errno);
    }
    Buf content;
    buf_init(&content);
    char chunk[4096];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), file);
        if (n > 0) buf_append_bytes(&content, chunk, n);
        if (n < sizeof(chunk)) {
            if (ferror(file)) {
                int saved = errno;
                buf_free(&content);
                fclose(file);
                return eval_error(ev, line,
                                  "kunde inte läsa filen '%s': %s (os error %d)",
                                  path, strerror(saved), saved);
            }
            break;
        }
    }
    fclose(file);
    if (!utf8_valid(content.data == NULL ? "" : content.data, content.len)) {
        buf_free(&content);
        return eval_error(ev, line,
                          "kunde inte läsa filen '%s': stream did not contain valid UTF-8",
                          path);
    }
    *out = str_from_bytes(ev->arena, content.data == NULL ? "" : content.data,
                          content.len);
    buf_free(&content);
    return true;
}

typedef struct {
    Value *items;
    size_t count;
    size_t cap;
} ValueVec;

static void valuevec_push(ValueVec *vec, Value value) {
    if (vec->count == vec->cap) {
        size_t cap = vec->cap == 0 ? 16 : vec->cap * 2;
        Value *next = realloc(vec->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        vec->items = next;
        vec->cap = cap;
    }
    vec->items[vec->count++] = value;
}

static Value value_list(ValueVec *vec, Arena *arena) {
    ValueList list = {0};
    list.count = vec->count;
    if (vec->count > 0) {
        list.items = arena_alloc(arena, vec->count * sizeof(Value));
        memcpy(list.items, vec->items, vec->count * sizeof(Value));
    }
    Value value = {0};
    value.kind = VAL_LIST;
    value.as.list = list;
    return value;
}

static bool call_builtin(Evaluator *ev, const char *name, Value *args,
                         size_t argc, int line, Value *out) {
    ValueVec vec = {0};
    bool ok = false;
    Value result = value_nil();

    if (strcmp(name, "transformera") == 0) {
        if (!need_arity(ev, name, argc, 2, line)) return false;
        ValueList items;
        if (!list_arg(ev, &args[0], name, line, &items)) return false;
        for (size_t i = 0; i < items.count; i++) {
            Value mapped;
            if (!apply(ev, args[1], &items.items[i], 1, line, &mapped)) goto done;
            valuevec_push(&vec, mapped);
        }
        result = value_list(&vec, ev->arena);
        ok = true;
    } else if (strcmp(name, "filtrera") == 0) {
        if (!need_arity(ev, name, argc, 2, line)) return false;
        ValueList items;
        if (!list_arg(ev, &args[0], name, line, &items)) return false;
        for (size_t i = 0; i < items.count; i++) {
            Value keep;
            if (!apply(ev, args[1], &items.items[i], 1, line, &keep)) goto done;
            if (truthy(&keep)) valuevec_push(&vec, items.items[i]);
        }
        result = value_list(&vec, ev->arena);
        ok = true;
    } else if (strcmp(name, "reducera") == 0) {
        if (!need_arity(ev, name, argc, 3, line)) return false;
        ValueList items;
        if (!list_arg(ev, &args[0], name, line, &items)) return false;
        result = args[1];
        for (size_t i = 0; i < items.count; i++) {
            Value pair[2] = {result, items.items[i]};
            Value next;
            if (!apply(ev, args[2], pair, 2, line, &next)) goto done;
            result = next;
        }
        ok = true;
    } else if (strcmp(name, "summa") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        ValueList items;
        if (!list_arg(ev, &args[0], name, line, &items)) return false;
        double total = 0;
        for (size_t i = 0; i < items.count; i++) {
            double number = 0;
            if (!number_arg(ev, &items.items[i], name, line, &number)) goto done;
            total += number;
        }
        result = value_num(total);
        ok = true;
    } else if (strcmp(name, "längd") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        size_t length = 0;
        if (args[0].kind == VAL_LIST) length = args[0].as.list.count;
        else if (args[0].kind == VAL_STR) length = utf8_count_str(args[0].as.string);
        else if (args[0].kind == VAL_RECORD) length = args[0].as.record.count;
        else {
            (void)eval_error(
                ev, line,
                "längd förväntar en lista, sträng eller post, fick %s",
                type_name(&args[0]));
            goto done;
        }
        result = value_num((double)length);
        ok = true;
    } else if (strcmp(name, "område") == 0) {
        if (argc == 0 || argc > 3) {
            (void)eval_error(ev, line,
                             "område förväntar 1 till 3 argument, fick %zu",
                             argc);
            goto done;
        }
        double numbers[3] = {0, 0, 0};
        for (size_t i = 0; i < argc; i++) {
            if (!number_arg(ev, &args[i], name, line, &numbers[i])) goto done;
        }
        double start = 0, end = 0, step = 1;
        if (argc == 1) {
            end = numbers[0];
        } else {
            start = numbers[0];
            end = numbers[1];
            if (argc == 3) step = numbers[2];
        }
        if (step == 0) {
            (void)eval_error(ev, line,
                             "steglängden i område får inte vara noll");
            goto done;
        }
        double current = start;
        size_t guard = 0;
        while ((step > 0 && current < end) || (step < 0 && current > end)) {
            valuevec_push(&vec, value_num(current));
            current += step;
            guard++;
            if (guard >= 1000000) {
                (void)eval_error(ev, line,
                                 "område gav för många värden (gräns 1000000)");
                goto done;
            }
        }
        result = value_list(&vec, ev->arena);
        ok = true;
    } else if (strcmp(name, "text") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        Buf shown;
        buf_init(&shown);
        format_display(&shown, &args[0]);
        result = value_str(str_from_bytes(ev->arena,
                                         shown.data == NULL ? "" : shown.data,
                                         shown.len));
        buf_free(&shown);
        ok = true;
    } else if (strcmp(name, "skriv") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        format_display(ev->out, &args[0]);
        buf_append_char(ev->out, '\n');
        result = value_nil();
        ok = true;
    } else if (strcmp(name, "förena") == 0) {
        if (!need_arity(ev, name, argc, 2, line)) return false;
        ValueList items;
        if (!list_arg(ev, &args[0], name, line, &items)) return false;
        Str separator;
        if (!string_arg(ev, &args[1], name, line, &separator)) return false;
        Buf joined;
        buf_init(&joined);
        for (size_t i = 0; i < items.count; i++) {
            if (i > 0) buf_append_bytes(&joined, separator.data, separator.len);
            format_display(&joined, &items.items[i]);
        }
        result = value_str(str_from_bytes(ev->arena,
                                         joined.data == NULL ? "" : joined.data,
                                         joined.len));
        buf_free(&joined);
        ok = true;
    } else if (strcmp(name, "nycklar") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        if (args[0].kind != VAL_RECORD) {
            (void)eval_error(ev, line, "nycklar förväntar en post, fick %s",
                             type_name(&args[0]));
            goto done;
        }
        for (size_t i = 0; i < args[0].as.record.count; i++) {
            valuevec_push(&vec, value_str(args[0].as.record.items[i].key));
        }
        result = value_list(&vec, ev->arena);
        ok = true;
    } else if (strcmp(name, "värden") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        if (args[0].kind != VAL_RECORD) {
            (void)eval_error(ev, line, "värden förväntar en post, fick %s",
                             type_name(&args[0]));
            goto done;
        }
        for (size_t i = 0; i < args[0].as.record.count; i++) {
            valuevec_push(&vec, args[0].as.record.items[i].value);
        }
        result = value_list(&vec, ev->arena);
        ok = true;
    } else if (strcmp(name, "versal") == 0 || strcmp(name, "gemen") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        Str text;
        if (!string_arg(ev, &args[0], name, line, &text)) return false;
        Str mapped;
        if (strcmp(name, "versal") == 0) utf8_upper(ev->arena, text, &mapped);
        else utf8_lower(ev->arena, text, &mapped);
        result = value_str(mapped);
        ok = true;
    } else if (strcmp(name, "absolut") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        double number = 0;
        if (!number_arg(ev, &args[0], name, line, &number)) return false;
        result = value_num(fabs(number));
        ok = true;
    } else if (strcmp(name, "rot") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        double number = 0;
        if (!number_arg(ev, &args[0], name, line, &number)) return false;
        if (number < 0) {
            (void)eval_error(ev, line, "rot förväntar ett icke-negativt tal");
            goto done;
        }
        result = value_num(sqrt(number));
        ok = true;
    } else if (strcmp(name, "läsfil") == 0) {
        if (!need_arity(ev, name, argc, 1, line)) return false;
        Str path;
        if (!string_arg(ev, &args[0], name, line, &path)) return false;
        Str text;
        if (!read_text_file(ev, path.data, &text, line)) goto done;
        result = value_str(text);
        ok = true;
    } else if (strcmp(name, "skrivfil") == 0) {
        if (!need_arity(ev, name, argc, 2, line)) return false;
        Str path, text;
        if (!string_arg(ev, &args[0], name, line, &path)) return false;
        if (!string_arg(ev, &args[1], name, line, &text)) return false;
        FILE *file = fopen(path.data, "wb");
        if (file == NULL) {
            (void)eval_error(ev, line,
                             "kunde inte skriva filen '%s': %s (os error %d)",
                             path.data, strerror(errno), errno);
            goto done;
        }
        bool wrote = true;
        if (text.len > 0 && fwrite(text.data, 1, text.len, file) != text.len) {
            wrote = false;
        }
        if (fclose(file) != 0) wrote = false;
        if (!wrote) {
            (void)eval_error(ev, line,
                             "kunde inte skriva filen '%s': %s (os error %d)",
                             path.data, strerror(errno), errno);
            goto done;
        }
        result = value_nil();
        ok = true;
    } else {
        (void)eval_error(ev, line, "okänd inbyggd funktion '%s'", name);
        goto done;
    }

done:
    free(vec.items);
    if (ok) *out = result;
    return ok;
}

static bool apply(Evaluator *ev, Value function, Value *args, size_t argc,
                  int line, Value *out) {
    if (function.kind == VAL_FUNC) {
        FuncValue *func = function.as.func;
        if (argc != func->param_count) {
            return eval_error(ev, line,
                              "funktionen förväntar %zu argument, fick %zu",
                              func->param_count, argc);
        }
        size_t total = func->capture_count + argc;
        Binding *scope = NULL;
        if (total > 0) scope = arena_alloc(ev->arena, total * sizeof(Binding));
        if (func->capture_count > 0) {
            memcpy(scope, func->captured,
                   func->capture_count * sizeof(Binding));
        }
        for (size_t i = 0; i < argc; i++) {
            scope[func->capture_count + i].name = func->params[i];
            scope[func->capture_count + i].value = args[i];
        }
        return eval(ev, func->body, scope, total, out);
    }
    if (function.kind == VAL_USERFUNC) {
        UserFunc *func = function.as.userfunc;
        if (argc != func->param_count) {
            return eval_error(ev, line,
                              "funktionen '%.*s' förväntar %zu argument, fick %zu",
                              (int)func->name.len, func->name.data,
                              func->param_count, argc);
        }
        Scopes scopes = {0};
        scopes_push_copied(&scopes, func->captured, func->capture_count);
        scope_push(&scopes);
        for (size_t i = 0; i < argc; i++) {
            scopes_push(&scopes, func->params[i], args[i]);
        }
        Flow flow = {0};
        bool ok = exec_stmts(ev, func->body, &scopes, false, true, &flow);
        scopes_free(&scopes);
        if (!ok) return false;
        *out = flow.is_return ? flow.value : value_nil();
        return true;
    }
    if (function.kind == VAL_BUILTIN) {
        return call_builtin(ev, function.as.builtin, args, argc, line, out);
    }
    return eval_error(ev, line, "%s är inte anropbar", type_name(&function));
}

static bool demand_decl(Evaluator *ev, Str name, int line, Value *out) {
    Binding *found = globals_find(ev, name);
    if (found != NULL) {
        *out = found->value;
        return true;
    }
    long index = decl_find(ev, name);
    if (index < 0) {
        return eval_error(ev, line, "okänt namn '%.*s' vid utvärderingen",
                          (int)name.len, name.data);
    }
    if (ev->decl_state[index] == 1) {
        return eval_error(ev, line,
                          "cirkulärt beroende vid utvärderingen av '%.*s'",
                          (int)name.len, name.data);
    }
    if (ev->decl_state[index] == 2) {
        found = globals_find(ev, name);
        if (found != NULL) {
            *out = found->value;
            return true;
        }
        return eval_error(ev, line, "okänt namn '%.*s' vid utvärderingen",
                          (int)name.len, name.data);
    }
    ev->decl_state[index] = 1;
    Value value;
    int decl_line = ev->analysis->decls[index].line;
    if (!eval(ev, ev->analysis->decls[index].expr, NULL, 0, &value)) {
        if (ev->error->line == 0) ev->error->line = decl_line;
        return false;
    }
    ev->decl_state[index] = 2;
    globals_set(ev, name, value);
    *out = value;
    return true;
}

static bool exec_block(Evaluator *ev, StmtList body, Scopes *scopes,
                       bool allow_return, Flow *flow) {
    scope_push(scopes);
    bool ok = exec_stmts(ev, body, scopes, false, allow_return, flow);
    scope_pop(scopes);
    return ok;
}

static bool exec_stmt(Evaluator *ev, Stmt *stmt, Scopes *scopes,
                      bool top_level, bool allow_return, Flow *flow) {
    *flow = (Flow){0};
    switch (stmt->kind) {
        case STMT_DECL: {
            if (!top_level) {
                return eval_error(
                    ev, stmt->line,
                    "DAG-deklarationer (källa/nod/sänka) måste stå på toppnivå");
            }
            if (stmt->decl_kind == DECL_SINK) {
                Value ignored;
                if (!demand_decl(ev, stmt->name, stmt->line, &ignored)) {
                    return false;
                }
            }
            return true;
        }
        case STMT_VAR: {
            Value value;
            if (!eval_in_scopes(ev, stmt->expr, scopes, &value)) return false;
            if (scopes->count == 0) {
                globals_set(ev, stmt->name, value);
            } else {
                scopes_push(scopes, stmt->name, value);
            }
            return true;
        }
        case STMT_ASSIGN: {
            Value value;
            if (!eval_in_scopes(ev, stmt->expr, scopes, &value)) return false;
            for (size_t i = scopes->count; i > 0; i--) {
                Scope *scope = &scopes->items[i - 1];
                for (size_t j = scope->count; j > 0; j--) {
                    if (str_eq(scope->items[j - 1].name, stmt->name)) {
                        scope->items[j - 1].value = value;
                        return true;
                    }
                }
            }
            Binding *global = globals_find(ev, stmt->name);
            if (global != NULL) {
                global->value = value;
                return true;
            }
            return eval_error(
                ev, stmt->line,
                "okänd variabel '%.*s'; deklarera den med 'variabel %.*s = ...'",
                (int)stmt->name.len, stmt->name.data,
                (int)stmt->name.len, stmt->name.data);
        }
        case STMT_FUNC: {
            if (funcs_find(ev, stmt->name) != NULL) {
                return eval_error(ev, stmt->line, "dubblettdeklaration '%.*s'",
                                  (int)stmt->name.len, stmt->name.data);
            }
            UserFunc *func = arena_alloc(ev->arena, sizeof(*func));
            func->name = stmt->name;
            func->params = stmt->params;
            func->param_count = stmt->param_count;
            func->body = stmt->body;
            func->captured = flatten_scopes(ev, scopes, &func->capture_count);
            funcs_add(ev, stmt->name, func);
            return true;
        }
        case STMT_IF: {
            Value condition;
            if (!eval_in_scopes(ev, stmt->expr, scopes, &condition)) return false;
            if (truthy(&condition)) {
                return exec_block(ev, stmt->then_branch, scopes, allow_return,
                                  flow);
            }
            if (stmt->has_else) {
                return exec_block(ev, stmt->else_branch, scopes, allow_return,
                                  flow);
            }
            return true;
        }
        case STMT_WHILE: {
            for (;;) {
                Value condition;
                if (!eval_in_scopes(ev, stmt->expr, scopes, &condition)) {
                    return false;
                }
                if (!truthy(&condition)) break;
                Flow body_flow = {0};
                if (!exec_block(ev, stmt->body, scopes, allow_return,
                                &body_flow)) return false;
                if (body_flow.is_return) {
                    *flow = body_flow;
                    return true;
                }
            }
            return true;
        }
        case STMT_RETURN: {
            if (!allow_return) {
                return eval_error(
                    ev, stmt->line,
                    "'retur' kan bara användas inuti en funktion");
            }
            Value value = value_nil();
            if (stmt->has_value) {
                if (!eval_in_scopes(ev, stmt->expr, scopes, &value)) return false;
            }
            flow->is_return = true;
            flow->value = value;
            return true;
        }
        case STMT_PRINT: {
            Value value;
            if (!eval_in_scopes(ev, stmt->expr, scopes, &value)) return false;
            format_display(ev->out, &value);
            buf_append_char(ev->out, '\n');
            return true;
        }
        case STMT_EXPR: {
            Value ignored;
            return eval_in_scopes(ev, stmt->expr, scopes, &ignored);
        }
    }
    return eval_error(ev, stmt->line, "okänt påstående");
}

static bool exec_stmts(Evaluator *ev, StmtList list, Scopes *scopes,
                       bool top_level, bool allow_return, Flow *flow) {
    *flow = (Flow){0};
    for (size_t i = 0; i < list.count; i++) {
        Flow current = {0};
        if (!exec_stmt(ev, &list.items[i], scopes, top_level, allow_return,
                       &current)) return false;
        if (current.is_return) {
            *flow = current;
            return true;
        }
    }
    return true;
}

bool flux_run_program(Arena *arena, const Program *program, Buf *output,
                      FluxError *error) {
    Analysis analysis = {0};
    if (!flux_analyze(arena, program, &analysis, error)) return false;
    Evaluator ev = {0};
    ev.arena = arena;
    ev.analysis = &analysis;
    ev.out = output;
    ev.error = error;
    if (analysis.count > 0) {
        ev.decl_state = arena_alloc(arena, analysis.count);
    }
    Scopes scopes = {0};
    Flow flow = {0};
    bool ok = exec_stmts(&ev, (StmtList){program->items, program->count},
                         &scopes, true, false, &flow);
    free(ev.globals);
    free(ev.funcs);
    scopes_free(&scopes);
    return ok;
}

bool flux_execute(const char *source, char **output, FluxError *error) {
    return flux_execute_n(source, strlen(source), output, error);
}

bool flux_execute_n(const char *source, size_t length, char **output,
                    FluxError *error) {
    return flux_execute_full(source, length, output, NULL, error);
}

bool flux_execute_full(const char *source, size_t length, char **output,
                       size_t *output_length, FluxError *error) {
    flux_error_init(error);
    Arena arena;
    arena_init(&arena);
    TokenVec tokens = {0};
    Buf out;
    buf_init(&out);
    Program program = {0};
    bool ok = flux_lex(&arena, source, length, &tokens, error) &&
              flux_parse(&arena, tokens, &program, error) &&
              flux_run_program(&arena, &program, &out, error);
    flux_tokens_free(&tokens);
    if (ok) {
        size_t produced = out.len;
        *output = buf_take(&out);
        if (output_length != NULL) *output_length = produced;
    } else {
        buf_free(&out);
        *output = NULL;
        if (output_length != NULL) *output_length = 0;
    }
    arena_free(&arena);
    return ok;
}
