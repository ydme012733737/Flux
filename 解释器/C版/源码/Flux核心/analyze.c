#include "flux_ast.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const BUILTINS[] = {
    "transformera", "filtrera", "reducera", "summa", "längd", "område",
    "text", "skriv", "förena", "nycklar", "värden", "versal", "gemen",
    "absolut", "rot", "läsfil", "skrivfil"
};

size_t flux_builtin_count(void) {
    return sizeof(BUILTINS) / sizeof(BUILTINS[0]);
}

const char *flux_builtin_name(size_t index) {
    if (index >= flux_builtin_count()) return NULL;
    return BUILTINS[index];
}

bool flux_is_builtin(Str name) {
    for (size_t i = 0; i < flux_builtin_count(); i++) {
        if (str_eq_cstr(name, BUILTINS[i])) return true;
    }
    return false;
}

typedef struct {
    Str *items;
    size_t count;
    size_t cap;
} StrVec;

static void strvec_push(StrVec *vec, Str value) {
    if (vec->count == vec->cap) {
        size_t cap = vec->cap == 0 ? 16 : vec->cap * 2;
        Str *next = realloc(vec->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        vec->items = next;
        vec->cap = cap;
    }
    vec->items[vec->count++] = value;
}

static bool strvec_contains(const StrVec *vec, Str value) {
    for (size_t i = 0; i < vec->count; i++) {
        if (str_eq(vec->items[i], value)) return true;
    }
    return false;
}

static bool analysis_error(FluxError *error, int line, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) formatted = strdup("okänt analysfel");
    clear_error_msg(&error->message);
    error->line = line;
    error->message = formatted;
    return false;
}

static bool collect_deps(Expr *expr, StrVec *bound, const StrVec *names,
                         StrVec *deps, FluxError *error) {
    switch (expr->kind) {
        case EXPR_NUM:
        case EXPR_STR:
        case EXPR_BOOL:
        case EXPR_NIL:
            return true;
        case EXPR_LIST:
            for (size_t i = 0; i < expr->count; i++) {
                if (!collect_deps(expr->items[i], bound, names, deps, error)) {
                    return false;
                }
            }
            return true;
        case EXPR_RECORD:
            for (size_t i = 0; i < expr->field_count; i++) {
                if (!collect_deps(expr->fields[i].value, bound, names, deps,
                                  error)) {
                    return false;
                }
            }
            return true;
        case EXPR_IDENT:
            if (strvec_contains(bound, expr->text)) return true;
            if (strvec_contains(names, expr->text)) {
                if (!strvec_contains(deps, expr->text)) {
                    strvec_push(deps, expr->text);
                }
                return true;
            }
            if (flux_is_builtin(expr->text)) return true;
            return analysis_error(error, expr->line,
                                  "saknat beroende: okänt namn '%.*s'",
                                  (int)expr->text.len, expr->text.data);
        case EXPR_FUNC: {
            size_t mark = bound->count;
            for (size_t i = 0; i < expr->param_count; i++) {
                strvec_push(bound, expr->params[i]);
            }
            bool result = collect_deps(expr->a, bound, names, deps, error);
            bound->count = mark;
            return result;
        }
        case EXPR_CALL:
            if (!collect_deps(expr->a, bound, names, deps, error)) return false;
            for (size_t i = 0; i < expr->count; i++) {
                if (!collect_deps(expr->items[i], bound, names, deps, error)) {
                    return false;
                }
            }
            return true;
        case EXPR_INDEX:
            return collect_deps(expr->a, bound, names, deps, error) &&
                   collect_deps(expr->b, bound, names, deps, error);
        case EXPR_FIELD:
            return collect_deps(expr->a, bound, names, deps, error);
        case EXPR_UNARY:
            return collect_deps(expr->a, bound, names, deps, error);
        case EXPR_BINARY:
            return collect_deps(expr->a, bound, names, deps, error) &&
                   collect_deps(expr->b, bound, names, deps, error);
        case EXPR_IF:
            return collect_deps(expr->a, bound, names, deps, error) &&
                   collect_deps(expr->b, bound, names, deps, error) &&
                   collect_deps(expr->c, bound, names, deps, error);
    }
    return true;
}

static bool cycle_dfs(size_t u, const bool *adj, size_t n, unsigned char *color,
                      size_t *stack, size_t *stack_count, size_t *positions,
                      size_t *cycle, size_t *cycle_count) {
    color[u] = 1;
    positions[u] = *stack_count;
    stack[(*stack_count)++] = u;
    for (size_t v = 0; v < n; v++) {
        if (!adj[u * n + v]) continue;
        if (color[v] == 0) {
            if (cycle_dfs(v, adj, n, color, stack, stack_count, positions,
                          cycle, cycle_count)) {
                return true;
            }
        } else if (color[v] == 1) {
            size_t start = positions[v];
            *cycle_count = 0;
            for (size_t i = start; i < *stack_count; i++) {
                cycle[(*cycle_count)++] = stack[i];
            }
            cycle[(*cycle_count)++] = v;
            return true;
        }
    }
    (*stack_count)--;
    color[u] = 2;
    return false;
}

typedef struct {
    Str name;
    DeclKind kind;
    int line;
    Expr *expr;
    StrVec deps;
} TempDecl;

typedef struct {
    TempDecl *items;
    size_t count;
    size_t cap;
} TempDeclVec;

static void declvec_push(TempDeclVec *vec, TempDecl decl) {
    if (vec->count == vec->cap) {
        size_t cap = vec->cap == 0 ? 16 : vec->cap * 2;
        TempDecl *next = realloc(vec->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        vec->items = next;
        vec->cap = cap;
    }
    vec->items[vec->count++] = decl;
}

static long find_decl(const TempDeclVec *decls, Str name) {
    for (size_t i = 0; i < decls->count; i++) {
        if (str_eq(decls->items[i].name, name)) return (long)i;
    }
    return -1;
}

bool flux_analyze(Arena *arena, const Program *program, Analysis *out,
                  FluxError *error) {
    memset(out, 0, sizeof(*out));
    StrVec names = {0};
    TempDeclVec temp = {0};

    for (size_t i = 0; i < program->count; i++) {
        Stmt *stmt = &program->items[i];
        if (stmt->kind != STMT_DECL && stmt->kind != STMT_VAR &&
            stmt->kind != STMT_FUNC) {
            continue;
        }
        if (flux_is_builtin(stmt->name)) {
            if (stmt->kind == STMT_DECL) {
                (void)analysis_error(
                    error, stmt->line,
                    "deklarationsnamnet '%.*s' är reserverat för en inbyggd funktion",
                    (int)stmt->name.len, stmt->name.data);
            } else {
                (void)analysis_error(
                    error, stmt->line,
                    "namnet '%.*s' är reserverat för en inbyggd funktion",
                    (int)stmt->name.len, stmt->name.data);
            }
            goto fail;
        }
        if (strvec_contains(&names, stmt->name)) {
            (void)analysis_error(error, stmt->line, "dubblettdeklaration '%.*s'",
                                 (int)stmt->name.len, stmt->name.data);
            goto fail;
        }
        strvec_push(&names, stmt->name);
        if (stmt->kind == STMT_DECL) {
            TempDecl decl = {0};
            decl.name = stmt->name;
            decl.kind = stmt->decl_kind;
            decl.line = stmt->line;
            decl.expr = stmt->expr;
            declvec_push(&temp, decl);
        }
    }

    for (size_t i = 0; i < program->count; i++) {
        Stmt *stmt = &program->items[i];
        if (stmt->kind != STMT_PRINT) continue;
        StrVec scratch = {0};
        StrVec bound = {0};
        bool ok = collect_deps(stmt->expr, &bound, &names, &scratch, error);
        free(scratch.items);
        free(bound.items);
        if (!ok) goto fail;
    }

    for (size_t i = 0; i < temp.count; i++) {
        StrVec raw = {0};
        StrVec bound = {0};
        bool ok = collect_deps(temp.items[i].expr, &bound, &names, &raw, error);
        free(bound.items);
        if (!ok) {
            free(raw.items);
            goto fail;
        }
        for (size_t j = 0; j < raw.count; j++) {
            if (find_decl(&temp, raw.items[j]) >= 0) {
                strvec_push(&temp.items[i].deps, raw.items[j]);
            }
        }
        free(raw.items);
    }

    size_t n = temp.count;
    bool *adj = calloc(n == 0 ? 1 : n * n, sizeof(bool));
    size_t *indegree = calloc(n == 0 ? 1 : n, sizeof(size_t));
    if (adj == NULL || indegree == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    for (size_t i = 0; i < n; i++) {
        for (size_t j = 0; j < temp.items[i].deps.count; j++) {
            long dep = find_decl(&temp, temp.items[i].deps.items[j]);
            if (dep < 0) continue;
            size_t d = (size_t)dep;
            if (!adj[d * n + i]) {
                adj[d * n + i] = true;
                indegree[i]++;
            }
        }
    }
    size_t *stack = malloc((n == 0 ? 1 : n) * sizeof(*stack));
    if (stack == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    size_t stack_count = 0;
    for (size_t i = 0; i < n; i++) {
        if (indegree[i] == 0) stack[stack_count++] = i;
    }
    size_t visited = 0;
    while (stack_count > 0) {
        size_t i = stack[--stack_count];
        visited++;
        for (size_t next = 0; next < n; next++) {
            if (!adj[i * n + next]) continue;
            if (--indegree[next] == 0) stack[stack_count++] = next;
        }
    }

    if (visited != n) {
        unsigned char *color = calloc(n == 0 ? 1 : n, sizeof(unsigned char));
        size_t *dfs_stack = malloc((n == 0 ? 1 : n) * sizeof(*dfs_stack));
        size_t *positions = calloc(n == 0 ? 1 : n, sizeof(*positions));
        size_t *cycle = malloc((n + 1) * sizeof(*cycle));
        if (color == NULL || dfs_stack == NULL || positions == NULL ||
            cycle == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        size_t cycle_count = 0;
        bool found = false;
        size_t dfs_count = 0;
        for (size_t start = 0; start < n && !found; start++) {
            if (color[start] == 0) {
                found = cycle_dfs(start, adj, n, color, dfs_stack, &dfs_count,
                                  positions, cycle, &cycle_count);
            }
        }
        if (found && cycle_count > 0) {
            Buf text;
            buf_init(&text);
            buf_append_cstr(&text, "cirkulärt beroende: ");
            for (size_t i = 0; i < cycle_count; i++) {
                if (i > 0) buf_append_cstr(&text, " -> ");
                Str name = temp.items[cycle[i]].name;
                buf_append_bytes(&text, name.data, name.len);
            }
            (void)analysis_error(error, temp.items[cycle[0]].line, "%s",
                                 text.data);
            buf_free(&text);
        } else {
            (void)analysis_error(error, 0, "cirkulärt beroende upptäckt");
        }
        free(color);
        free(dfs_stack);
        free(positions);
        free(cycle);
        free(adj);
        free(indegree);
        free(stack);
        goto fail;
    }
    free(adj);
    free(indegree);
    free(stack);

    out->count = n;
    if (n > 0) {
        out->decls = arena_alloc(arena, n * sizeof(DeclInfo));
        for (size_t i = 0; i < n; i++) {
            out->decls[i].name = temp.items[i].name;
            out->decls[i].kind = temp.items[i].kind;
            out->decls[i].line = temp.items[i].line;
            out->decls[i].expr = temp.items[i].expr;
            out->decls[i].dep_count = temp.items[i].deps.count;
            if (temp.items[i].deps.count > 0) {
                out->decls[i].deps = arena_memdup(
                    arena, temp.items[i].deps.items,
                    temp.items[i].deps.count * sizeof(Str));
            }
        }
    }
    for (size_t i = 0; i < temp.count; i++) free(temp.items[i].deps.items);
    free(temp.items);
    free(names.items);
    return true;

fail:
    for (size_t i = 0; i < temp.count; i++) free(temp.items[i].deps.items);
    free(temp.items);
    free(names.items);
    out->decls = NULL;
    out->count = 0;
    return false;
}
