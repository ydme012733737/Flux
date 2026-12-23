#include "tui.h"

#include "embedded.h"
#include "flux.h"
#include "graphjson.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define TUI_HELP \
    "KOMMANDON · kör · exempel N · rensa · hjälp · redigera · avsluta\n" \
    "redigera: en rad i taget, avsluta med :slut · Ctrl-C lämnar terminalen"

static bool tui_line_at(const char *text, size_t length, size_t index,
                        size_t *start_out, size_t *length_out) {
    size_t pos = 0;
    size_t current = 0;
    while (pos < length) {
        size_t start = pos;
        while (pos < length && text[pos] != '\n') pos++;
        size_t end = pos;
        if (end > start && text[end - 1] == '\r') end--;
        if (current == index) {
            *start_out = start;
            *length_out = end - start;
            return true;
        }
        current++;
        if (pos < length) pos++;
    }
    return false;
}

static size_t tui_line_count(const char *text, size_t length) {
    size_t count = 0;
    size_t start = 0, line_len = 0;
    while (tui_line_at(text, length, count, &start, &line_len)) count++;
    return count;
}

const char *flux_example_name(int number) {
    if (number < 1 || number > 4) return NULL;
    return FLUX_EXAMPLE_NAMES[number - 1];
}

const char *flux_example_source(int number) {
    if (number < 1 || number > 4) return NULL;
    return FLUX_EXAMPLE_SOURCES[number - 1];
}

void flux_app_init(FluxApp *app) {
    memset(app, 0, sizeof(*app));
    buf_init(&app->source);
    buf_init(&app->output);
    buf_init(&app->status);
    buf_append_cstr(&app->source, FLUX_EXAMPLE_SOURCES[0]);
    buf_append_cstr(&app->status, "redo");
    app->help = false;
    app->last_ok = true;
    app->example = 1;
    flux_app_run(app);
    buf_clear(&app->status);
    buf_append_cstr(&app->status, "redo · exempel 1 etl.flx · skriv hjälp");
}

void flux_app_free(FluxApp *app) {
    buf_free(&app->source);
    buf_free(&app->output);
    buf_free(&app->status);
    memset(app, 0, sizeof(*app));
}

void flux_app_run(FluxApp *app) {
    FluxError error;
    flux_error_init(&error);
    char *output = NULL;
    size_t output_length = 0;
    bool ok = flux_execute_full(app->source.data, app->source.len, &output,
                                &output_length, &error);
    buf_clear(&app->output);
    if (ok) {
        app->output.len = output_length;
        free(app->output.data);
        app->output.data = output;
        app->output.cap = app->output.len + 1;
        size_t rows = tui_line_count(app->output.data, app->output.len);
        size_t characters = utf8_count(app->source.data, app->source.len);
        buf_clear(&app->status);
        buf_printf(&app->status, "körde %zu rad%s · %zu tecken", rows,
                   rows == 1 ? "" : "er", characters);
        app->last_ok = true;
    } else {
        Buf message;
        buf_init(&message);
        buf_printf(&message, "Flux error [line %d]: %s\n", error.line,
                   error.message == NULL ? "okänt fel" : error.message);
        buf_clear(&app->output);
        buf_append_bytes(&app->output, message.data, message.len);
        buf_free(&message);
        buf_clear(&app->status);
        buf_append_cstr(&app->status, "körfel — se utdata");
        app->last_ok = false;
    }
    flux_error_free(&error);
    if (!ok) free(output);
    app->help = false;
}

void flux_app_load_example(FluxApp *app, int number) {
    if (number < 1 || number > 4) {
        buf_clear(&app->status);
        buf_append_cstr(&app->status, "exempel: ange 1, 2, 3 eller 4");
        app->last_ok = false;
        return;
    }
    app->example = number;
    buf_clear(&app->source);
    buf_append_cstr(&app->source, FLUX_EXAMPLE_SOURCES[number - 1]);
    buf_clear(&app->output);
    app->help = false;
    flux_app_run(app);
    Buf status;
    buf_init(&status);
    buf_printf(&status, "exempel %d %s · ", number,
               FLUX_EXAMPLE_NAMES[number - 1]);
    buf_append_bytes(&status, app->status.data, app->status.len);
    buf_free(&app->status);
    app->status = status;
}

/* ------------------------------------------------------------ grid model */

typedef struct {
    bool rgb;
    unsigned char r;
    unsigned char g;
    unsigned char b;
} TuiColor;

static TuiColor tui_default_color(void) {
    return (TuiColor){false, 0, 0, 0};
}

static TuiColor tui_rgb(unsigned char r, unsigned char g, unsigned char b) {
    return (TuiColor){true, r, g, b};
}

static bool tui_color_eq(TuiColor a, TuiColor b) {
    if (a.rgb != b.rgb) return false;
    return !a.rgb || (a.r == b.r && a.g == b.g && a.b == b.b);
}

typedef struct {
    int x;
    int y;
    int w;
    int h;
} TuiRect;

typedef struct {
    uint32_t cp;
    TuiColor fg;
    TuiColor bg;
    bool bold;
} TuiCell;

typedef struct {
    int width;
    int height;
    TuiCell *cells;
} TuiGrid;

static TuiRect tui_rect(int x, int y, int w, int h) {
    return (TuiRect){x, y, w, h};
}

static TuiRect tui_rect_inner(TuiRect rect) {
    if (rect.w > 2 && rect.h > 2) {
        return tui_rect(rect.x + 1, rect.y + 1, rect.w - 2, rect.h - 2);
    }
    return rect;
}

static int tui_clamp(int value, int low, int high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static TuiGrid tui_grid_new(int width, int height, TuiColor background) {
    TuiGrid grid = {0};
    grid.width = width < 1 ? 1 : width;
    grid.height = height < 1 ? 1 : height;
    grid.cells = calloc((size_t)grid.width * (size_t)grid.height,
                        sizeof(*grid.cells));
    if (grid.cells == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    for (int i = 0; i < grid.width * grid.height; i++) {
        grid.cells[i].cp = ' ';
        grid.cells[i].fg = tui_default_color();
        grid.cells[i].bg = background;
    }
    return grid;
}

static void tui_grid_free(TuiGrid *grid) {
    free(grid->cells);
    grid->cells = NULL;
}

static void tui_grid_put(TuiGrid *grid, int x, int y, uint32_t cp,
                         TuiColor fg, bool has_bg, TuiColor bg, bool bold) {
    if (x < 0 || y < 0 || x >= grid->width || y >= grid->height) return;
    TuiCell *cell = &grid->cells[y * grid->width + x];
    cell->cp = cp;
    cell->fg = fg;
    cell->bold = bold;
    if (has_bg) cell->bg = bg;
}

static void tui_grid_fill(TuiGrid *grid, TuiRect rect, TuiColor bg) {
    for (int y = rect.y; y < rect.y + rect.h; y++) {
        for (int x = rect.x; x < rect.x + rect.w; x++) {
            tui_grid_put(grid, x, y, ' ', tui_default_color(), true, bg,
                         false);
        }
    }
}

static void tui_grid_text(TuiGrid *grid, TuiRect rect, const char *text,
                          size_t text_len, TuiColor fg, bool has_bg, TuiColor bg,
                          bool bold, const char *align) {
    size_t pos = 0;
    int row = 0;
    while (pos < text_len && row < rect.h) {
        size_t start = pos;
        while (pos < text_len && text[pos] != '\n') pos++;
        size_t end = pos;
        if (end > start && text[end - 1] == '\r') end--;
        size_t count = utf8_count(text + start, end - start);
        int visible = (int)count;
        int offset = 0;
        if (strcmp(align, "höger") == 0) offset = rect.w - visible;
        else if (strcmp(align, "mitten") == 0) offset = (rect.w - visible) / 2;
        if (offset < 0) offset = 0;
        size_t p = start;
        int column = 0;
        while (p < end && column < rect.w) {
            uint32_t cp = 0;
            size_t before = p;
            if (utf8_next(text, end, &p, &cp) == 0) {
                p = before + 1;
                cp = (unsigned char)text[before];
            }
            tui_grid_put(grid, rect.x + offset + column, rect.y + row, cp, fg,
                         has_bg, bg, bold);
            column++;
        }
        row++;
        if (pos < text_len && text[pos] == '\n') pos++;
    }
}

static char *tui_grid_plain(const TuiGrid *grid) {
    Buf out;
    buf_init(&out);
    for (int y = 0; y < grid->height; y++) {
        for (int x = 0; x < grid->width; x++) {
            buf_append_cp(&out, grid->cells[y * grid->width + x].cp);
        }
        buf_append_char(&out, '\n');
    }
    return buf_take(&out);
}

static void tui_push_color(Buf *out, TuiColor color, bool foreground) {
    if (!color.rgb) {
        buf_append_cstr(out, foreground ? "\x1b[39m" : "\x1b[49m");
    } else {
        buf_printf(out, "\x1b[%d;2;%u;%u;%um", foreground ? 38 : 48,
                   (unsigned)color.r, (unsigned)color.g, (unsigned)color.b);
    }
}

static char *tui_grid_ansi(const TuiGrid *grid) {
    Buf out;
    buf_init(&out);
    for (int y = 0; y < grid->height; y++) {
        bool has_current = false;
        TuiColor cur_fg = tui_default_color();
        TuiColor cur_bg = tui_default_color();
        bool cur_bold = false;
        for (int x = 0; x < grid->width; x++) {
            TuiCell *cell = &grid->cells[y * grid->width + x];
            if (!has_current || !tui_color_eq(cell->fg, cur_fg) ||
                !tui_color_eq(cell->bg, cur_bg) || cell->bold != cur_bold) {
                buf_append_cstr(&out, "\x1b[0m");
                if (cell->bold) buf_append_cstr(&out, "\x1b[1m");
                tui_push_color(&out, cell->fg, true);
                tui_push_color(&out, cell->bg, false);
                has_current = true;
                cur_fg = cell->fg;
                cur_bg = cell->bg;
                cur_bold = cell->bold;
            }
            buf_append_cp(&out, cell->cp);
        }
        buf_append_cstr(&out, "\x1b[0m\n");
    }
    return buf_take(&out);
}

static int tui_resolve_start(FvlLength length, int base, int target) {
    if (length.kind == FVL_CELLS) {
        if (base <= 0) return (int)length.value;
        return (int)llround((double)length.value * (double)target / (double)base);
    }
    return (int)llround((double)target * (double)length.value / 100.0);
}

static int tui_resolve_end(FvlLength start, FvlLength length, int base,
                           int target) {
    if (start.kind == FVL_CELLS && length.kind == FVL_CELLS) {
        FvlLength from = {FVL_CELLS, start.value + length.value};
        return tui_resolve_start(from, base, target);
    }
    if (start.kind == FVL_PERCENT && length.kind == FVL_PERCENT) {
        return (int)llround((double)(start.value + length.value) *
                            (double)target / 100.0);
    }
    if (start.kind == FVL_CELLS && length.kind == FVL_PERCENT) {
        return tui_resolve_start(start, base, target) +
               (int)llround((double)target * (double)length.value / 100.0);
    }
    return tui_resolve_start(start, base, target) +
           tui_resolve_start(length, base, target);
}

static TuiRect tui_rect_of(const FvlElement *element, const FvlLayout *layout,
                           int width, int height) {
    int x = tui_resolve_start(element->x, (int)layout->cols, width);
    int y = tui_resolve_start(element->y, (int)layout->rows, height);
    int right = tui_resolve_end(element->x, element->w, (int)layout->cols, width);
    int bottom = tui_resolve_end(element->y, element->h, (int)layout->rows,
                                 height);
    int w = right - x > 0 ? right - x : 0;
    int h = bottom - y > 0 ? bottom - y : 0;
    x = tui_clamp(x, 0, width);
    y = tui_clamp(y, 0, height);
    if (x + w > width) w = width - x;
    if (y + h > height) h = height - y;
    return tui_rect(x, y, w, h);
}

static TuiColor tui_tone(const FvlLayout *layout, const char *name,
                         TuiColor fallback) {
    const FvlTone *tone = fvl_find_tone(layout, name);
    if (tone == NULL) return fallback;
    return tui_rgb(tone->r, tone->g, tone->b);
}

typedef struct {
    TuiColor fg;
    bool has_bg;
    TuiColor bg;
    TuiColor border;
    bool bold;
} TuiStyleResult;

static TuiStyleResult tui_style_of(const FvlLayout *layout,
                                   const FvlElement *element) {
    TuiColor ink = tui_tone(layout, "ink", tui_rgb(233, 243, 243));
    TuiColor bg = tui_tone(layout, "bg", tui_rgb(7, 16, 24));
    TuiColor panel = tui_tone(layout, "panel", tui_rgb(10, 26, 36));
    TuiColor line = tui_tone(layout, "line", tui_rgb(22, 48, 61));
    bool default_bg = false;
    const char *kind = element->kind.data;
    if (strcmp(kind, "ruta") == 0 || strcmp(kind, "fält") == 0 ||
        strcmp(kind, "redigerare") == 0 || strcmp(kind, "flik") == 0 ||
        strcmp(kind, "knapp") == 0 || strcmp(kind, "lampa") == 0 ||
        strcmp(kind, "adress") == 0 || strcmp(kind, "status") == 0) {
        default_bg = true;
    }
    const FvlStyle *definition = fvl_find_style(layout, element->style.data);
    if (definition != NULL) {
        return (TuiStyleResult){
            .fg = definition->has_fg
                      ? tui_tone(layout, definition->fg.data, ink)
                      : ink,
            .has_bg = definition->has_bg,
            .bg = definition->has_bg
                      ? tui_tone(layout, definition->bg.data, bg)
                      : (default_bg ? panel : bg),
            .border = definition->has_border
                          ? tui_tone(layout, definition->border.data, line)
                          : line,
            .bold = definition->bold,
        };
    }
    return (TuiStyleResult){ink, default_bg, panel, line, false};
}

/* ------------------------------------------------------------- drawing */

static char *tui_dynamic_label(const FvlElement *element, const FluxApp *app,
                               const FluxGraph *graph,
                               const FvlLayout *layout) {
    Buf out;
    buf_init(&out);
    const char *id = element->id.data;
    if (strcmp(id, "graf-meta") == 0) {
        size_t edges = 0;
        for (size_t i = 0; i < graph->node_count; i++) {
            edges += graph->nodes[i].dep_count;
        }
        buf_printf(&out, "%zu noder · %zu kanter", graph->node_count, edges);
    } else if (strcmp(id, "index-count") == 0) {
        buf_printf(&out, "%zu", graph->node_count);
    } else if (strcmp(id, "trådrad") == 0) {
        if (layout->wire_count > 0) {
            const FvlWire *wire = &layout->wires[0];
            buf_printf(&out, "%zu trådar · ", layout->wire_count);
            buf_append_bytes(&out, wire->name.data, wire->name.len);
            buf_append_char(&out, ' ');
            buf_append_bytes(&out, wire->target.data, wire->target.len);
        } else {
            buf_append_cstr(&out, "0 trådar");
        }
    } else if (strcmp(id, "körstatus") == 0) {
        buf_append_cstr(&out, !app->last_ok ? "FEL" : app->help ? "HJÄLP" : "REDO");
    } else if (strcmp(id, "statustext") == 0 || strcmp(id, "status") == 0) {
        buf_append_bytes(&out, app->status.data, app->status.len);
    } else if (strcmp(id, "syntaxstatus") == 0) {
        buf_append_cstr(&out, app->last_ok ? "redo" : "fel");
    } else if (element->label.len == 0) {
        buf_append_bytes(&out, element->note.data, element->note.len);
    } else if (element->note.len == 0) {
        buf_append_bytes(&out, element->label.data, element->label.len);
    } else {
        buf_append_bytes(&out, element->label.data, element->label.len);
        buf_append_cstr(&out, " · ");
        buf_append_bytes(&out, element->note.data, element->note.len);
    }
    return buf_take(&out);
}

static void tui_draw_frame(TuiGrid *grid, TuiRect rect, TuiColor border,
                           bool has_bg, TuiColor bg, TuiColor fallback) {
    if (rect.w < 2 || rect.h < 2) return;
    if (!has_bg) {
        bg = fallback;
        has_bg = true;
    }
    int left = rect.x;
    int right = rect.x + rect.w - 1;
    int top = rect.y;
    int bottom = rect.y + rect.h - 1;
    for (int x = left + 1; x < right; x++) {
        tui_grid_put(grid, x, top, 0x2500, border, has_bg, bg, false);
        tui_grid_put(grid, x, bottom, 0x2500, border, has_bg, bg, false);
    }
    for (int y = top + 1; y < bottom; y++) {
        tui_grid_put(grid, left, y, 0x2502, border, has_bg, bg, false);
        tui_grid_put(grid, right, y, 0x2502, border, has_bg, bg, false);
    }
    tui_grid_put(grid, left, top, 0x250C, border, has_bg, bg, false);
    tui_grid_put(grid, right, top, 0x2510, border, has_bg, bg, false);
    tui_grid_put(grid, left, bottom, 0x2514, border, has_bg, bg, false);
    tui_grid_put(grid, right, bottom, 0x2518, border, has_bg, bg, false);
}

static void tui_draw_code(TuiGrid *grid, TuiRect rect, const FluxApp *app,
                          const FvlLayout *layout) {
    if (rect.w <= 0 || rect.h <= 0) return;
    TuiColor ink = tui_tone(layout, "ink", tui_rgb(233, 243, 243));
    TuiColor dim = tui_tone(layout, "dim", tui_rgb(77, 104, 116));
    TuiColor lime = tui_tone(layout, "lime", tui_rgb(201, 255, 87));
    size_t total = tui_line_count(app->source.data, app->source.len);
    if (total == 0) total = 1;
    for (int row = 0; row < rect.h && (size_t)row < total; row++) {
        size_t start = 0, line_len = 0;
        if (!tui_line_at(app->source.data, app->source.len, (size_t)row, &start,
                         &line_len)) {
            line_len = 0;
        }
        Buf number;
        buf_init(&number);
        buf_append_cp(&number, row == 0 ? 0x203A : ' ');
        buf_printf(&number, "%3d │ ", row + 1);
        int gutter = (int)utf8_count(number.data, number.len);
        int gutter_w = rect.w < gutter ? rect.w : gutter;
        tui_grid_text(grid, tui_rect(rect.x, rect.y + row, gutter_w, 1),
                      number.data, number.len, dim, false, tui_default_color(),
                      false, "vänster");
        buf_free(&number);
        int text_x = rect.x + gutter;
        int text_w = rect.w - gutter;
        if (text_w > 0) {
            Buf expanded;
            buf_init(&expanded);
            size_t p = start;
            size_t end = start + line_len;
            while (p < end) {
                uint32_t cp = 0;
                size_t before = p;
                if (utf8_next(app->source.data, end, &p, &cp) == 0) {
                    p = before + 1;
                    cp = (unsigned char)app->source.data[before];
                }
                if (cp == '\t') buf_append_cstr(&expanded, "  ");
                else buf_append_cp(&expanded, cp);
            }
            tui_grid_text(grid, tui_rect(text_x, rect.y + row, text_w, 1),
                          expanded.data == NULL ? "" : expanded.data,
                          expanded.len, row == 0 ? lime : ink, false,
                          tui_default_color(), false, "vänster");
            buf_free(&expanded);
        }
    }
    if (total > (size_t)rect.h) {
        Buf label;
        buf_init(&label);
        buf_printf(&label, "… %zu rader", total);
        tui_grid_text(grid,
                      tui_rect(rect.x, rect.y + rect.h - 1, rect.w, 1),
                      label.data, label.len, dim, false, tui_default_color(),
                      false, "höger");
        buf_free(&label);
    }
}

static void tui_draw_output(TuiGrid *grid, TuiRect rect, const FluxApp *app,
                            const FvlLayout *layout) {
    if (rect.w <= 0 || rect.h <= 0) return;
    TuiColor ink = tui_tone(layout, "ink", tui_rgb(233, 243, 243));
    TuiColor red = tui_tone(layout, "red", tui_rgb(255, 107, 122));
    TuiColor lime = tui_tone(layout, "lime", tui_rgb(201, 255, 87));
    const char *text = app->output.data;
    size_t length = app->output.len;
    const char *placeholder = "(ingen utdata — skriv kör eller exempel N)";
    TuiColor color = app->last_ok ? ink : red;
    if (app->help) {
        text = TUI_HELP;
        length = strlen(TUI_HELP);
        color = lime;
    } else {
        size_t trim_start = 0, trim_end = 0;
        utf8_trim(app->output.data == NULL ? "" : app->output.data,
                  app->output.len, &trim_start, &trim_end);
        if (trim_start == trim_end) {
            text = placeholder;
            length = strlen(placeholder);
        }
    }
    for (int row = 0; row < rect.h; row++) {
        size_t start = 0, line_len = 0;
        if (!tui_line_at(text, length, (size_t)row, &start, &line_len)) break;
        tui_grid_text(grid, tui_rect(rect.x, rect.y + row, rect.w, 1),
                      text + start, line_len, color, false, tui_default_color(),
                      false, "vänster");
    }
}

static const char *tui_swedish_kind(const char *kind) {
    if (strcmp(kind, "source") == 0) return "källa";
    if (strcmp(kind, "sink") == 0) return "sänka";
    return "nod";
}

static void tui_draw_graph(TuiGrid *grid, TuiRect rect, const FluxGraph *graph,
                           const FvlLayout *layout) {
    if (rect.w <= 0 || rect.h <= 0) return;
    TuiColor dim = tui_tone(layout, "dim", tui_rgb(77, 104, 116));
    TuiColor lime = tui_tone(layout, "lime", tui_rgb(201, 255, 87));
    TuiColor cyan = tui_tone(layout, "cyan", tui_rgb(90, 215, 255));
    TuiColor amber = tui_tone(layout, "amber", tui_rgb(255, 180, 92));
    TuiColor red = tui_tone(layout, "red", tui_rgb(255, 107, 122));
    if (!graph->ok) {
        for (int row = 0; row < rect.h; row++) {
            size_t start = 0, line_len = 0;
            if (!tui_line_at(graph->error, strlen(graph->error), (size_t)row,
                             &start, &line_len)) break;
            tui_grid_text(grid, tui_rect(rect.x, rect.y + row, rect.w, 1),
                          graph->error + start, line_len, red, false,
                          tui_default_color(), false, "vänster");
        }
        return;
    }
    if (graph->node_count == 0) {
        const char *text = "(inga noder — redigera källkoden)";
        tui_grid_text(grid, rect, text, strlen(text), dim, false,
                      tui_default_color(), false, "vänster");
        return;
    }
    int row = 0;
    for (size_t i = 0; i < graph->node_count && row < rect.h; i++) {
        FluxGraphNode *node = &graph->nodes[i];
        const char *kind = tui_swedish_kind(node->kind);
        uint32_t marker = strcmp(kind, "källa") == 0 ? 0x25C6
                       : strcmp(kind, "sänka") == 0 ? 0x25A0 : 0x25CF;
        TuiColor color = strcmp(kind, "källa") == 0 ? cyan
                       : strcmp(kind, "sänka") == 0 ? amber : lime;
        Buf title;
        buf_init(&title);
        buf_append_cp(&title, marker);
        buf_append_char(&title, ' ');
        buf_append_cstr(&title, kind);
        buf_append_char(&title, ' ');
        buf_append_cstr(&title, node->name);
        tui_grid_text(grid, tui_rect(rect.x, rect.y + row, rect.w, 1),
                      title.data, title.len, color, false, tui_default_color(),
                      true, "vänster");
        buf_free(&title);
        row++;
        if (row >= rect.h) break;
        if (node->dep_count > 0) {
            Buf deps;
            buf_init(&deps);
            buf_append_cstr(&deps, "   ← ");
            for (size_t j = 0; j < node->dep_count; j++) {
                if (j > 0) buf_append_cstr(&deps, ", ");
                buf_append_cstr(&deps, node->deps[j]);
            }
            tui_grid_text(grid, tui_rect(rect.x, rect.y + row, rect.w, 1),
                          deps.data, deps.len, dim, false, tui_default_color(),
                          false, "vänster");
            buf_free(&deps);
            row++;
        }
    }
    if (graph->node_count > (size_t)row && row < rect.h) {
        Buf label;
        buf_init(&label);
        buf_printf(&label, "… %zu noder", graph->node_count);
        tui_grid_text(grid, tui_rect(rect.x, rect.y + row, rect.w, 1),
                      label.data, label.len, dim, false, tui_default_color(),
                      false, "höger");
        buf_free(&label);
    }
}

static void tui_clip_chars(const char *text, size_t len, size_t limit,
                           Buf *out) {
    size_t count = utf8_count(text, len);
    if (count <= limit) {
        buf_append_bytes(out, text, len);
        return;
    }
    size_t bytes = 0;
    utf8_take(text, len, limit == 0 ? 0 : limit - 1, &bytes);
    buf_append_bytes(out, text, bytes);
    buf_append_cp(out, 0x2026);
}

static void tui_draw_index(TuiGrid *grid, TuiRect rect, const FluxGraph *graph,
                           const FvlLayout *layout) {
    if (rect.w <= 0 || rect.h <= 0) return;
    TuiColor ink = tui_tone(layout, "ink", tui_rgb(233, 243, 243));
    TuiColor dim = tui_tone(layout, "dim", tui_rgb(77, 104, 116));
    TuiColor red = tui_tone(layout, "red", tui_rgb(255, 107, 122));
    if (!graph->ok) {
        const char *text = "graffel";
        tui_grid_text(grid, rect, text, strlen(text), red, false,
                      tui_default_color(), false, "vänster");
        return;
    }
    if (graph->node_count == 0) {
        const char *text = "(tom graf)";
        tui_grid_text(grid, rect, text, strlen(text), dim, false,
                      tui_default_color(), false, "vänster");
        return;
    }
    for (int row = 0; row < rect.h && (size_t)row < graph->node_count; row++) {
        FluxGraphNode *node = &graph->nodes[row];
        Buf line;
        buf_init(&line);
        char number[32];
        (void)snprintf(number, sizeof(number), "%d", row + 1);
        for (size_t pad = strlen(number); pad < 2; pad++) {
            buf_append_char(&line, ' ');
        }
        buf_append_cstr(&line, number);
        buf_append_char(&line, ' ');
        Buf name;
        buf_init(&name);
        tui_clip_chars(node->name, strlen(node->name), 10, &name);
        buf_append_bytes(&line, name.data, name.len);
        size_t name_count = utf8_count(name.data, name.len);
        for (size_t pad = name_count; pad < 10; pad++) {
            buf_append_char(&line, ' ');
        }
        buf_free(&name);
        buf_printf(&line, " %zu", node->line);
        tui_grid_text(grid, tui_rect(rect.x, rect.y + row, rect.w, 1),
                      line.data, line.len, row == 0 ? ink : dim, false,
                      tui_default_color(), false, "vänster");
        buf_free(&line);
    }
}

static void tui_draw_status(TuiGrid *grid, TuiRect rect, const FluxApp *app,
                            const FvlLayout *layout) {
    if (rect.w <= 0 || rect.h <= 0) return;
    TuiColor bg = tui_tone(layout, "status", tui_rgb(8, 20, 29));
    TuiColor lime = tui_tone(layout, "lime", tui_rgb(201, 255, 87));
    TuiColor red = tui_tone(layout, "red", tui_rgb(255, 107, 122));
    tui_grid_fill(grid, rect, bg);
    Buf text;
    buf_init(&text);
    buf_append_char(&text, ' ');
    buf_append_bytes(&text, app->status.data, app->status.len);
    tui_grid_text(grid, rect, text.data, text.len, app->last_ok ? lime : red,
                  true, bg, false, "vänster");
    buf_free(&text);
}

static TuiGrid tui_render_grid(const FvlLayout *layout, const FluxApp *app,
                               int width, int height) {
    TuiColor bg = tui_tone(layout, "bg", tui_rgb(7, 16, 24));
    TuiGrid grid = tui_grid_new(width, height, bg);
    char *json = flux_graph_json_n(app->source.data, app->source.len);
    FluxGraph *graph = flux_graph_parse_json(json);
    free(json);

    for (size_t i = 0; i < layout->element_count; i++) {
        const FvlElement *element = &layout->elements[i];
        TuiRect rect = tui_rect_of(element, layout, width, height);
        if (rect.w <= 0 || rect.h <= 0) continue;
        TuiStyleResult style = tui_style_of(layout, element);
        const char *kind = element->kind.data;
        if (strcmp(kind, "ruta") == 0 || strcmp(kind, "yta") == 0 ||
            strcmp(kind, "panel") == 0) {
            bool framed = element->has_border ? element->border : true;
            if (style.has_bg) tui_grid_fill(&grid, rect, style.bg);
            if (framed) {
                tui_draw_frame(&grid, rect, style.border, style.has_bg,
                               style.bg, bg);
            }
        } else if (strcmp(kind, "fält") == 0 ||
                   strcmp(kind, "redigerare") == 0) {
            if (style.has_bg) tui_grid_fill(&grid, rect, style.bg);
            tui_draw_frame(&grid, rect, style.border, style.has_bg, style.bg,
                           bg);
            tui_draw_code(&grid, tui_rect_inner(rect), app, layout);
        } else if (strcmp(kind, "utdata") == 0) {
            tui_draw_output(&grid, rect, app, layout);
        } else if (strcmp(kind, "graf") == 0) {
            tui_draw_graph(&grid, rect, graph, layout);
        } else if (strcmp(kind, "index") == 0) {
            tui_draw_index(&grid, rect, graph, layout);
        } else if (strcmp(kind, "status") == 0) {
            tui_draw_status(&grid, rect, app, layout);
        } else if (strcmp(kind, "knapp") == 0) {
            if (style.has_bg) tui_grid_fill(&grid, rect, style.bg);
            Buf label;
            buf_init(&label);
            buf_append_char(&label, ' ');
            if (element->glyph.len > 0) {
                buf_append_bytes(&label, element->glyph.data, element->glyph.len);
                buf_append_char(&label, ' ');
            }
            buf_append_bytes(&label, element->label.data, element->label.len);
            buf_append_char(&label, ' ');
            tui_grid_text(&grid, rect, label.data, label.len, style.fg,
                          style.has_bg, style.bg, style.bold, "mitten");
            buf_free(&label);
        } else if (strcmp(kind, "flik") == 0) {
            if (style.has_bg) tui_grid_fill(&grid, rect, style.bg);
            Buf label;
            buf_init(&label);
            buf_append_char(&label, ' ');
            buf_append_bytes(&label, element->label.data, element->label.len);
            buf_append_char(&label, ' ');
            tui_grid_text(&grid, rect, label.data, label.len, style.fg,
                          style.has_bg, style.bg, style.bold, "mitten");
            buf_free(&label);
        } else if (strcmp(kind, "adress") == 0) {
            if (style.has_bg) tui_grid_fill(&grid, rect, style.bg);
            Buf label;
            buf_init(&label);
            buf_append_char(&label, ' ');
            buf_append_bytes(&label, element->label.data, element->label.len);
            buf_append_char(&label, ' ');
            tui_grid_text(&grid, rect, label.data, label.len, style.fg,
                          style.has_bg, style.bg, false, "vänster");
            buf_free(&label);
        } else if (strcmp(kind, "lampa") == 0) {
            TuiColor color = (strcmp(element->id.data, "statuslampa") == 0 &&
                              !app->last_ok)
                           ? tui_tone(layout, "red", tui_rgb(255, 107, 122))
                           : tui_tone(layout, "lime", tui_rgb(201, 255, 87));
            Buf label;
            buf_init(&label);
            buf_append_cp(&label, 0x25CF);
            if (element->label.len > 0) {
                buf_append_char(&label, ' ');
                buf_append_bytes(&label, element->label.data,
                                 element->label.len);
            }
            tui_grid_text(&grid, rect, label.data, label.len, color,
                          style.has_bg, style.bg, true, "vänster");
            buf_free(&label);
        } else {
            char *text = tui_dynamic_label(element, app, graph, layout);
            if (style.has_bg) tui_grid_fill(&grid, rect, style.bg);
            TuiColor fg = style.fg;
            if (strcmp(element->id.data, "körstatus") == 0 ||
                strcmp(element->id.data, "syntaxstatus") == 0) {
                fg = app->last_ok
                         ? tui_tone(layout, "lime", tui_rgb(201, 255, 87))
                         : tui_tone(layout, "red", tui_rgb(255, 107, 122));
            }
            tui_grid_text(&grid, rect, text, strlen(text), fg, style.has_bg,
                          style.bg, style.bold, element->align.data);
            free(text);
        }
    }
    flux_graph_free(graph);
    return grid;
}

/* ------------------------------------------------------------- dump API */

bool tui_dump(const FvlLayout *layout, int width, int height, char **frame,
              char **error) {
    *frame = NULL;
    *error = NULL;
    FluxApp app;
    flux_app_init(&app);
    TuiGrid grid = tui_render_grid(layout, &app, width, height);
    *frame = tui_grid_plain(&grid);
    tui_grid_free(&grid);
    flux_app_free(&app);
    return true;
}

void tui_summary(const FvlLayout *layout, Buf *out) {
    Str kinds[16] = {0};
    size_t counts[16] = {0};
    size_t kind_count = 0;
    Str actions[64] = {0};
    size_t action_count = 0;
    size_t data_count = 0;
    for (size_t i = 0; i < layout->element_count; i++) {
        const FvlElement *element = &layout->elements[i];
        bool found = false;
        for (size_t j = 0; j < kind_count; j++) {
            if (str_eq(kinds[j], element->kind)) {
                counts[j]++;
                found = true;
                break;
            }
        }
        if (!found && kind_count < 16) {
            kinds[kind_count] = element->kind;
            counts[kind_count] = 1;
            kind_count++;
        }
        if (element->action.len > 0) {
            bool seen = false;
            for (size_t j = 0; j < action_count; j++) {
                if (str_eq(actions[j], element->action)) {
                    seen = true;
                    break;
                }
            }
            if (!seen && action_count < 64) {
                actions[action_count++] = element->action;
            }
        }
        if (element->data.len > 0) data_count++;
    }
    const FvlElement *address = fvl_find_element(layout, "adress");
    buf_printf(out, "%.*s — terminalgränssnitt byggt i Flux View Language (FVL)\n",
               (int)layout->title.len, layout->title.data);
    buf_printf(out, "språk: %s · .fvl · källa: FLUX_UI_FVL_SOURCE\n",
               FVL_LANGUAGE_NAME);
    buf_printf(out, "skärm: %lld × %lld celler\n", (long long)layout->cols,
               (long long)layout->rows);
    buf_printf(out, "komponenter: %zu (", layout->element_count);
    for (size_t i = 0; i < kind_count; i++) {
        if (i > 0) buf_append_cstr(out, " · ");
        buf_printf(out, "%.*s %zu", (int)kinds[i].len, kinds[i].data,
                   counts[i]);
    }
    buf_append_cstr(out, ")\n");
    buf_printf(out, "stilar: %zu · toner: %zu · trådar: %zu\n",
               layout->style_count, layout->tone_count, layout->wire_count);
    buf_append_cstr(out, "åtgärder: ");
    for (size_t i = 0; i < action_count; i++) {
        if (i > 0) buf_append_cstr(out, " · ");
        buf_append_bytes(out, actions[i].data, actions[i].len);
    }
    buf_append_char(out, '\n');
    buf_printf(out, "datafält: %zu\n", data_count);
    buf_append_cstr(out, "adress: ");
    if (address != NULL) {
        buf_append_bytes(out, address->label.data, address->label.len);
    }
    buf_append_char(out, '\n');
    buf_append_cstr(out, "trådar:\n");
    for (size_t i = 0; i < layout->wire_count; i++) {
        buf_append_cstr(out, "  ");
        buf_append_bytes(out, layout->wires[i].name.data,
                         layout->wires[i].name.len);
        buf_append_cstr(out, " <- ");
        buf_append_bytes(out, layout->wires[i].target.data,
                         layout->wires[i].target.len);
        buf_append_char(out, '\n');
    }
}

void tui_check_report(const FvlLayout *layout, Buf *out) {
    buf_printf(out,
               "FVL OK: FLUX_UI_FVL_SOURCE · %.*s · skärm %lld × %lld · %zu komponenter, %zu stilar, %zu toner, %zu trådar · %zu steg\n",
               (int)layout->title.len, layout->title.data,
               (long long)layout->cols, (long long)layout->rows,
               layout->element_count, layout->style_count, layout->tone_count,
               layout->wire_count, layout->steps);
}

/* ---------------------------------------------------- interactive terminal */

static bool tui_draw(const FvlLayout *layout, const FluxApp *app, int width,
                     int height, bool ansi, char **error) {
    *error = NULL;
    TuiGrid grid = tui_render_grid(layout, app, width, height);
    char *encoded = ansi ? tui_grid_ansi(&grid) : tui_grid_plain(&grid);
    tui_grid_free(&grid);
    if (ansi) fputs("\x1b[2J\x1b[H", stdout);
    if (fwrite(encoded, 1, strlen(encoded), stdout) != strlen(encoded) ||
        fflush(stdout) != 0) {
        *error = strdup(strerror(errno));
        free(encoded);
        return false;
    }
    free(encoded);
    return true;
}

static bool tui_read_line(char **line, size_t *cap) {
    ssize_t n = getline(line, cap, stdin);
    if (n < 0) return false;
    size_t len = (size_t)n;
    while (len > 0 && ((*line)[len - 1] == '\r' || (*line)[len - 1] == '\n')) {
        len--;
    }
    (*line)[len] = '\0';
    return true;
}

static bool tui_edit(FluxApp *app, bool ansi, char **error) {
    *error = NULL;
    if (ansi) {
        printf("\x1b[2J\x1b[H");
    }
    printf("REDIGERING — en källrad per inmatning. Avsluta med :slut.\n");
    printf("(Ctrl-C avbryter hela terminalwebbläsaren.)\n");
    app->help = false;
    buf_clear(&app->output);
    Buf joined;
    buf_init(&joined);
    size_t lines = 0;
    char *line = NULL;
    size_t cap = 0;
    for (;;) {
        printf("  > ");
        fflush(stdout);
        if (!tui_read_line(&line, &cap)) break;
        size_t start = 0, end = 0;
        utf8_trim(line, strlen(line), &start, &end);
        if ((end - start) == 5 && memcmp(line + start, ":slut", 5) == 0) break;
        if (lines > 0) buf_append_char(&joined, '\n');
        buf_append_bytes(&joined, line, strlen(line));
        lines++;
    }
    bool read_failed = ferror(stdin);
    int saved_errno = errno;
    free(line);
    buf_clear(&app->source);
    buf_append_bytes(&app->source, joined.data == NULL ? "" : joined.data,
                     joined.len);
    buf_free(&joined);
    if (read_failed) {
        *error = strdup(strerror(saved_errno));
        return false;
    }
    app->last_ok = true;
    buf_clear(&app->status);
    buf_printf(&app->status, "redigerade %zu rad%s — skriv kör för att utvärdera",
               lines, lines == 1 ? "" : "er");
    return true;
}

static bool tui_parse_example_number(const char *text, size_t len, int *out) {
    if (len == 0) return false;
    size_t i = 0;
    if (text[i] == '+') i++;
    if (i == len) return false;
    unsigned long value = 0;
    for (; i < len; i++) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10 + (unsigned long)(text[i] - '0');
        if (value > 1000) return false;
    }
    if (value < 1 || value > 4) return false;
    *out = (int)value;
    return true;
}

bool tui_interactive(const FvlLayout *layout, int width, int height,
                     char **error) {
    *error = NULL;
    FluxApp app;
    flux_app_init(&app);
    bool ansi = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    int frame_height = height - 1;
    if (frame_height < 12) frame_height = 12;
    bool ok = true;
    char *line = NULL;
    size_t cap = 0;
    while (true) {
        if (!tui_draw(layout, &app, width, frame_height, ansi, error)) {
            ok = false;
            break;
        }
        fputs(ansi ? "\x1b[1;38;5;191m» \x1b[0m" : "» ", stdout);
        fflush(stdout);
        if (!tui_read_line(&line, &cap)) break;
        size_t start = 0, end = 0;
        utf8_trim(line, strlen(line), &start, &end);
        size_t command_len = end - start;
        if (command_len == 0) continue;
        const char *command = line + start;
        /* split_whitespace into at most three pieces */
        size_t parts_start[3] = {0};
        size_t parts_len[3] = {0};
        size_t parts = 0;
        size_t pos = 0;
        while (pos < command_len && parts < 3) {
            while (pos < command_len && cp_is_space((unsigned char)command[pos])) {
                pos++;
            }
            if (pos >= command_len) break;
            size_t piece_start = pos;
            while (pos < command_len &&
                   !cp_is_space((unsigned char)command[pos])) pos++;
            parts_start[parts] = piece_start;
            parts_len[parts] = pos - piece_start;
            parts++;
        }
        if (parts > 2) {
            buf_clear(&app.status);
            buf_printf(&app.status, "okänt kommando: %.*s — skriv hjälp",
                       (int)command_len, command);
            app.last_ok = false;
            continue;
        }
        const char *head = parts > 0 ? command + parts_start[0] : "";
        size_t head_len = parts > 0 ? parts_len[0] : 0;
        const char *arg = parts > 1 ? command + parts_start[1] : NULL;
        size_t arg_len = parts > 1 ? parts_len[1] : 0;
#define HEAD_IS(literal) \
    (head_len == sizeof(literal) - 1 && memcmp(head, literal, head_len) == 0)
        if (HEAD_IS("kör") && arg == NULL) {
            flux_app_run(&app);
        } else if (HEAD_IS("exempel")) {
            if (arg == NULL) {
                buf_clear(&app.status);
                buf_append_cstr(&app.status,
                                "exempel: 1 etl.flx · 2 aggregate.flx · 3 weather.flx · 4 team.flx");
                app.last_ok = true;
            } else {
                int number = 0;
                if (tui_parse_example_number(arg, arg_len, &number)) {
                    flux_app_load_example(&app, number);
                } else {
                    buf_clear(&app.status);
                    buf_append_cstr(&app.status,
                                    "exempel: ange 1, 2, 3 eller 4");
                    app.last_ok = false;
                }
            }
        } else if (HEAD_IS("rensa") && arg == NULL) {
            buf_clear(&app.output);
            app.help = false;
            buf_clear(&app.status);
            buf_append_cstr(&app.status, "utdata rensad");
            app.last_ok = true;
        } else if (HEAD_IS("hjälp") && arg == NULL) {
            app.help = true;
            buf_clear(&app.status);
            buf_append_cstr(&app.status,
                            "hjälp visas — kör eller rensa för att lämna hjälpen");
            app.last_ok = true;
        } else if (HEAD_IS("redigera") && arg == NULL) {
            if (!tui_edit(&app, ansi, error)) {
                ok = false;
                break;
            }
        } else if (HEAD_IS("avsluta") && arg == NULL) {
            break;
        } else {
            buf_clear(&app.status);
            buf_printf(&app.status, "okänt kommando: %.*s — skriv hjälp",
                       (int)command_len, command);
            app.last_ok = false;
        }
#undef HEAD_IS
    }
    free(line);
    if (ansi) {
        fputs("\x1b[0m\x1b[2J\x1b[H", stdout);
        fflush(stdout);
    }
    fputc('\n', stdout);
    flux_app_free(&app);
    return ok;
}

void tui_terminal_size(int *width, int *height) {
    int detected_cols = 0, detected_rows = 0;
    struct winsize size = {0};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col > 0 &&
        size.ws_row > 0) {
        detected_cols = size.ws_col;
        detected_rows = size.ws_row;
    }
    int cols = detected_cols != 0 ? detected_cols : 0;
    int rows = detected_rows != 0 ? detected_rows : 0;
    if (cols == 0) {
        const char *env = getenv("COLUMNS");
        if (env != NULL) {
            char *end = NULL;
            long parsed = strtol(env, &end, 10);
            if (end != env && *end == '\0' && parsed > 0) cols = (int)parsed;
        }
    }
    if (rows == 0) {
        const char *env = getenv("LINES");
        if (env != NULL) {
            char *end = NULL;
            long parsed = strtol(env, &end, 10);
            if (end != env && *end == '\0' && parsed > 0) rows = (int)parsed;
        }
    }
    if (cols == 0) cols = 90;
    if (rows == 0) rows = 24;
    *width = tui_clamp(cols, 80, 160);
    *height = tui_clamp(rows, 24, 50);
}
