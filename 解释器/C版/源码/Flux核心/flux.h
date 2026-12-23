#ifndef FLUX_H
#define FLUX_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    int line;
    char *message;
} FluxError;

void flux_error_init(FluxError *error);
void flux_error_free(FluxError *error);

/* Execute Flux source. `output` is set to a newly allocated UTF-8 string even
 * on success (possibly empty). The caller owns it. */
bool flux_execute(const char *source, char **output, FluxError *error);
bool flux_execute_n(const char *source, size_t length, char **output,
                    FluxError *error);
/* As flux_execute_n, but also reports the exact output byte length so NUL
 * bytes inside string values survive printing through APIs and the TUI. */
bool flux_execute_full(const char *source, size_t length, char **output,
                       size_t *output_length, FluxError *error);

/* Dependency graph as compact JSON, using the same shape as POST /api/graph.
 * The returned string is heap allocated and must be freed by the caller. */
char *flux_graph_json(const char *source);
char *flux_graph_json_n(const char *source, size_t length);

/* The complete list of built-in Flux names, in documentation order. */
size_t flux_builtin_count(void);
const char *flux_builtin_name(size_t index);

#endif
