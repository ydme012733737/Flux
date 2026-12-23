#ifndef FLUX_GRAPHJSON_H
#define FLUX_GRAPHJSON_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *name;
    char *kind;
    size_t line;
    char **deps;
    size_t dep_count;
} FluxGraphNode;

typedef struct {
    bool ok;
    char *error;
    FluxGraphNode *nodes;
    size_t node_count;
} FluxGraph;

FluxGraph *flux_graph_parse_json(const char *json);
void flux_graph_free(FluxGraph *graph);

#endif
