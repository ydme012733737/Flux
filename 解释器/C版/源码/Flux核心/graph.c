#include "flux_ast.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void json_escape(Buf *out, const char *text, size_t len) {
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)text[i];
        switch (c) {
            case '"': buf_append_cstr(out, "\\\""); break;
            case '\\': buf_append_cstr(out, "\\\\"); break;
            case '\n': buf_append_cstr(out, "\\n"); break;
            case '\r': buf_append_cstr(out, "\\r"); break;
            case '\t': buf_append_cstr(out, "\\t"); break;
            default:
                if (c < 0x20) {
                    buf_printf(out, "\\u%04x", c);
                } else {
                    buf_append_char(out, (char)c);
                }
                break;
        }
    }
}

static void json_string(Buf *out, Str text) {
    buf_append_char(out, '"');
    json_escape(out, text.data, text.len);
    buf_append_char(out, '"');
}

static char *graph_error(const FluxError *error) {
    Buf out;
    buf_init(&out);
    buf_append_cstr(&out, "{\"ok\":false,\"error\":");
    json_string(&out, (Str){error->message == NULL ? "" : error->message,
                            error->message == NULL ? 0 : strlen(error->message)});
    buf_printf(&out, ",\"line\":%d,\"nodes\":[]}", error->line);
    return buf_take(&out);
}

char *flux_graph_json_n(const char *source, size_t length) {
    Arena arena;
    arena_init(&arena);
    FluxError error;
    flux_error_init(&error);
    TokenVec tokens = {0};
    Program program = {0};
    Analysis analysis = {0};
    char *answer = NULL;
    if (!flux_lex(&arena, source, length, &tokens, &error) ||
        !flux_parse(&arena, tokens, &program, &error) ||
        !flux_analyze(&arena, &program, &analysis, &error)) {
        answer = graph_error(&error);
        flux_tokens_free(&tokens);
        flux_error_free(&error);
        arena_free(&arena);
        return answer;
    }
    flux_tokens_free(&tokens);
    Buf out;
    buf_init(&out);
    buf_append_cstr(&out, "{\"ok\":true,\"error\":null,\"line\":0,\"nodes\":[");
    for (size_t i = 0; i < analysis.count; i++) {
        DeclInfo *decl = &analysis.decls[i];
        if (i > 0) buf_append_char(&out, ',');
        buf_append_cstr(&out, "{\"name\":");
        json_string(&out, decl->name);
        buf_append_cstr(&out, ",\"kind\":\"");
        buf_append_cstr(&out, decl_kind_name(decl->kind));
        buf_append_cstr(&out, "\",\"line\":");
        buf_printf(&out, "%d", decl->line);
        buf_append_cstr(&out, ",\"deps\":[");
        for (size_t j = 0; j < decl->dep_count; j++) {
            if (j > 0) buf_append_char(&out, ',');
            json_string(&out, decl->deps[j]);
        }
        buf_append_cstr(&out, "]}");
    }
    buf_append_cstr(&out, "]}");
    answer = buf_take(&out);
    flux_error_free(&error);
    arena_free(&arena);
    return answer;
}

char *flux_graph_json(const char *source) {
    return flux_graph_json_n(source, strlen(source));
}
