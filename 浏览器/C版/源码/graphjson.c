#include "graphjson.h"
#include "common.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *heap_strndup(const char *text, size_t len) {
    char *copy = malloc(len + 1);
    if (copy == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    memcpy(copy, text, len);
    copy[len] = '\0';
    return copy;
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool read_json_string(const char *json, size_t start, char **out,
                             size_t *after) {
    Buf decoded;
    buf_init(&decoded);
    size_t i = start;
    while (json[i] != '\0') {
        unsigned char c = (unsigned char)json[i++];
        if (c == '"') {
            *out = buf_take(&decoded);
            *after = i;
            return true;
        }
        if (c != '\\') {
            buf_append_char(&decoded, (char)c);
            continue;
        }
        char esc = json[i++];
        switch (esc) {
            case '"': buf_append_char(&decoded, '"'); break;
            case '\\': buf_append_char(&decoded, '\\'); break;
            case '/': buf_append_char(&decoded, '/'); break;
            case 'b': buf_append_char(&decoded, '\b'); break;
            case 'f': buf_append_char(&decoded, '\f'); break;
            case 'n': buf_append_char(&decoded, '\n'); break;
            case 'r': buf_append_char(&decoded, '\r'); break;
            case 't': buf_append_char(&decoded, '\t'); break;
            case 'u': {
                unsigned value = 0;
                for (int n = 0; n < 4; n++) {
                    int digit = hex_value(json[i++]);
                    if (digit < 0) {
                        buf_free(&decoded);
                        return false;
                    }
                    value = value * 16 + (unsigned)digit;
                }
                if (value >= 0xD800 && value <= 0xDBFF && json[i] == '\\' &&
                    json[i + 1] == 'u') {
                    unsigned low = 0;
                    size_t j = i + 2;
                    for (int n = 0; n < 4; n++) {
                        int digit = hex_value(json[j++]);
                        if (digit < 0) {
                            buf_free(&decoded);
                            return false;
                        }
                        low = low * 16 + (unsigned)digit;
                    }
                    if (low >= 0xDC00 && low <= 0xDFFF) {
                        value = 0x10000 + ((value - 0xD800) << 10) +
                                (low - 0xDC00);
                        i = j;
                    }
                }
                buf_append_cp(&decoded, value);
                break;
            }
            default:
                buf_free(&decoded);
                return false;
        }
    }
    buf_free(&decoded);
    return false;
}

static char *extract_string(const char *json, const char *key) {
    Buf needle;
    buf_init(&needle);
    buf_printf(&needle, "\"%s\":\"", key);
    const char *found = strstr(json, needle.data);
    buf_free(&needle);
    if (found == NULL) return NULL;
    size_t start = (size_t)(found - json) + strlen(key) + 4;
    char *value = NULL;
    size_t after = 0;
    if (!read_json_string(json, start, &value, &after)) return NULL;
    return value;
}

static size_t extract_number(const char *json, const char *key, bool *found) {
    Buf needle;
    buf_init(&needle);
    buf_printf(&needle, "\"%s\":", key);
    const char *match = strstr(json, needle.data);
    buf_free(&needle);
    *found = false;
    if (match == NULL) return 0;
    const char *p = match + strlen(key) + 3;
    while (*p == ' ') p++;
    if (!isdigit((unsigned char)*p)) return 0;
    size_t value = 0;
    while (isdigit((unsigned char)*p)) {
        value = value * 10 + (size_t)(*p - '0');
        p++;
    }
    *found = true;
    return value;
}

static bool extract_deps(const char *json, char ***out, size_t *out_count) {
    const char *found = strstr(json, "\"deps\":[");
    if (found == NULL) return false;
    const char *p = found + 8;
    char **deps = NULL;
    size_t count = 0;
    size_t cap = 0;
    while (*p != '\0') {
        while (*p == ' ' || *p == ',') p++;
        if (*p == ']') break;
        if (*p != '"') break;
        char *value = NULL;
        size_t after = 0;
        size_t start = (size_t)(p - json) + 1;
        if (!read_json_string(json, start, &value, &after)) {
            for (size_t i = 0; i < count; i++) free(deps[i]);
            free(deps);
            return false;
        }
        if (count == cap) {
            cap = cap == 0 ? 4 : cap * 2;
            char **next = realloc(deps, cap * sizeof(*next));
            if (next == NULL) {
                fprintf(stderr, "Flux: slut på minne\n");
                exit(1);
            }
            deps = next;
        }
        deps[count++] = value;
        p = json + after;
    }
    *out = deps;
    *out_count = count;
    return true;
}

FluxGraph *flux_graph_parse_json(const char *json) {
    FluxGraph *graph = calloc(1, sizeof(*graph));
    if (graph == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    if (strstr(json, "\"ok\":true") == NULL) {
        graph->ok = false;
        char *message = extract_string(json, "error");
        Buf error;
        buf_init(&error);
        buf_append_cstr(&error, "Flux: ");
        buf_append_cstr(&error, message == NULL ? "okänt graffel" : message);
        graph->error = buf_take(&error);
        free(message);
        return graph;
    }
    graph->ok = true;
    graph->error = heap_strndup("", 0);
    const char *cursor = json;
    while (cursor != NULL) {
        const char *found = strstr(cursor, "\"name\":\"");
        if (found == NULL) break;
        size_t name_start = (size_t)(found - json) + 8;
        char *name = NULL;
        size_t after_name = 0;
        if (!read_json_string(json, name_start, &name, &after_name)) break;
        const char *tail = json + after_name;
        char *kind = extract_string(tail, "kind");
        bool found_line = false;
        size_t line = extract_number(tail, "line", &found_line);
        char **deps = NULL;
        size_t dep_count = 0;
        (void)extract_deps(tail, &deps, &dep_count);
        FluxGraphNode *next = realloc(graph->nodes,
                                       (graph->node_count + 1) * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        graph->nodes = next;
        FluxGraphNode *node = &graph->nodes[graph->node_count++];
        node->name = name;
        node->kind = kind == NULL ? heap_strndup("nod", 3) : kind;
        node->line = line;
        node->deps = deps;
        node->dep_count = dep_count;
        cursor = json + after_name;
    }
    return graph;
}

void flux_graph_free(FluxGraph *graph) {
    if (graph == NULL) return;
    for (size_t i = 0; i < graph->node_count; i++) {
        free(graph->nodes[i].name);
        free(graph->nodes[i].kind);
        for (size_t j = 0; j < graph->nodes[i].dep_count; j++) {
            free(graph->nodes[i].deps[j]);
        }
        free(graph->nodes[i].deps);
    }
    free(graph->nodes);
    free(graph->error);
    free(graph);
}
