#include "browser.h"

#include "common.h"
#include "embedded.h"
#include "flux.h"
#include "gfx.h"
#include "graphjson.h"
#include "tui.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BROWSER_W 1020
#define BROWSER_H 700

typedef enum { MODE_NORMAL, MODE_EDIT, MODE_HELP } BrowserMode;

typedef struct {
    Buf input;
    Buf edit;
    Buf msg;
    BrowserMode mode;
    bool quit;
} BrowserScreen;

typedef struct {
    double x;
    double y;
    double w;
    double h;
} BRect;

typedef struct {
    const FvlLayout *layout;
    FluxApp *app;
    BrowserScreen *screen;
} BrowserContext;

static const char *const COMMAND_LABELS[] = {
    "kör", "exempel", "rensa", "hjälp", "redigera", "avsluta"
};
static const char *const COMMAND_KEYS[] = {
    "Enter", "N", "C", "?", "E", "Q"
};
static const char *const HELP_LABELS[] = {
    "kör", "exempel N", "rensa", "hjälp", "redigera", "avsluta", "Tab", "Cmd-Q"
};
static const char *const HELP_TEXTS[] = {
    "kör källkoden i KÄLLKOD och fyller UTDATA",
    "laddar och kör exempel 1–4 (etl, aggregate, weather, team)",
    "tömmer UTDATA-panelen",
    "visar den här översikten; Esc stänger",
    "redigerar källkoden i ett lager; Esc sparar",
    "stänger webbläsaren med kod 0",
    "skriver två mellanslag i inmatningsraden",
    "stänger fönstret, samma som avsluta"
};

static GfxColor brgb(unsigned r, unsigned g, unsigned b) {
    return (GfxColor){(double)r / 255.0, (double)g / 255.0, (double)b / 255.0};
}

static GfxColor browser_tone(const FvlLayout *layout, const char *name,
                             GfxColor fallback) {
    const FvlTone *tone = fvl_find_tone(layout, name);
    if (tone == NULL) return fallback;
    return brgb(tone->r, tone->g, tone->b);
}

static const char *browser_label(const FvlLayout *layout, const char *id) {
    const FvlElement *element = fvl_find_element(layout, id);
    return element == NULL ? NULL : element->label.data;
}

static void browser_screen_init(BrowserScreen *screen) {
    memset(screen, 0, sizeof(*screen));
    buf_init(&screen->input);
    buf_init(&screen->edit);
    buf_init(&screen->msg);
    screen->mode = MODE_NORMAL;
    screen->quit = false;
}

static void browser_screen_free(BrowserScreen *screen) {
    buf_free(&screen->input);
    buf_free(&screen->edit);
    buf_free(&screen->msg);
    memset(screen, 0, sizeof(*screen));
}

static void browser_set_buf(Buf *target, const char *text) {
    buf_clear(target);
    buf_append_cstr(target, text);
}

static void browser_set_status(FluxApp *app, const char *text) {
    browser_set_buf(&app->status, text);
}

static void browser_set_msg(BrowserScreen *screen, const char *text) {
    browser_set_buf(&screen->msg, text);
}

static bool parse_usize(const char *text, size_t len, size_t *out) {
    if (len == 0) return false;
    size_t i = 0;
    if (text[i] == '+') i++;
    if (i == len) return false;
    size_t value = 0;
    for (; i < len; i++) {
        if (text[i] < '0' || text[i] > '9') return false;
        if (value > (SIZE_MAX - (size_t)(text[i] - '0')) / 10) return false;
        value = value * 10 + (size_t)(text[i] - '0');
    }
    *out = value;
    return true;
}

static bool parse_c_size(const char *text, size_t *out) {
    return parse_usize(text, strlen(text), out);
}

static void browser_code_color(const FvlLayout *layout, const char *line,
                               size_t line_len, GfxColor ink, GfxColor cyan,
                               GfxColor lime2, GfxColor amber, GfxColor dim,
                               GfxColor *out) {
    size_t start = 0, end = 0;
    (void)line_len;
    utf8_trim(line, strlen(line), &start, &end);
    const char *text = line + start;
    size_t len = end - start;
    if (len == 0) {
        *out = dim;
        return;
    }
    if (text[0] == '#') {
        *out = browser_tone(layout, "dim", dim);
        return;
    }
    if ((len >= 6 && memcmp(text, "källa ", 6) == 0) ||
        (len >= 6 && memcmp(text, "källa\t", 6) == 0)) {
        *out = browser_tone(layout, "cyan", cyan);
        return;
    }
    if ((len >= 4 && memcmp(text, "nod ", 4) == 0) ||
        (len >= 4 && memcmp(text, "nod\t", 4) == 0)) {
        *out = browser_tone(layout, "lime", lime2);
        return;
    }
    if ((len >= 6 && memcmp(text, "sänka ", 6) == 0) ||
        (len >= 6 && memcmp(text, "sänka\t", 6) == 0)) {
        *out = browser_tone(layout, "amber", amber);
        return;
    }
    if ((len >= 9 && memcmp(text, "funktion ", 9) == 0) ||
        (len >= 9 && memcmp(text, "variabel ", 9) == 0)) {
        *out = browser_tone(layout, "lime2", lime2);
        return;
    }
    *out = browser_tone(layout, "ink", ink);
}

static void browser_first_hint(const char *source, Buf *out) {
    size_t length = strlen(source);
    size_t line_count = count_lines(source, length);
    for (size_t i = 0; i < line_count; i++) {
        size_t pos = 0;
        for (size_t skipped = 0; skipped < i + 1; skipped++) {
            while (pos < length && source[pos] != '\n') pos++;
            if (pos < length) pos++;
        }
        /* Locate the start of this line separately for robust handling. */
        pos = 0;
        for (size_t row = 0; row < i; row++) {
            while (pos < length && source[pos] != '\n') pos++;
            if (pos < length) pos++;
        }
        size_t end = pos;
        while (end < length && source[end] != '\n') end++;
        size_t raw_len = end - pos;
        if (raw_len > 0 && source[pos + raw_len - 1] == '\r') raw_len--;
        size_t trim_start = 0, trim_end = 0;
        utf8_trim(source + pos, raw_len, &trim_start, &trim_end);
        if (trim_start == trim_end) continue;
        const char *text = source + pos + trim_start;
        size_t text_len = trim_end - trim_start;
        while (text_len > 0 && text[0] == '#') {
            text++;
            text_len--;
        }
        utf8_trim(text, text_len, &trim_start, &trim_end);
        text += trim_start;
        text_len = trim_end - trim_start;
        if (text_len == 0) continue;
        size_t take = 0;
        utf8_take(text, text_len, 34, &take);
        buf_append_bytes(out, text, take);
        return;
    }
    buf_append_cstr(out, "tomt program");
}

/* ---------------------------------------------------------- escaped keys */

static void browser_unescape(const char *script, Buf *out) {
    size_t len = strlen(script);
    size_t pos = 0;
    while (pos < len) {
        uint32_t cp = 0;
        size_t before = pos;
        int n = utf8_next(script, len, &pos, &cp);
        if (n == 0) {
            pos = before + 1;
            buf_append_char(out, script[before]);
            continue;
        }
        if (cp != '\\') {
            buf_append_cp(out, cp);
            continue;
        }
        if (pos >= len) continue;
        uint32_t esc = 0;
        if (utf8_next(script, len, &pos, &esc) == 0) continue;
        switch (esc) {
            case 'n': buf_append_char(out, '\n'); break;
            case 'b': buf_append_char(out, '\b'); break;
            case 't': buf_append_char(out, '\t'); break;
            case 'e': buf_append_char(out, '\x1b'); break;
            case 'u': {
                bool braced = pos < len && script[pos] == '{';
                if (braced) pos++;
                Buf hex;
                buf_init(&hex);
                if (braced) {
                    while (pos < len && script[pos] != '}') {
                        buf_append_char(&hex, script[pos++]);
                    }
                    if (pos < len && script[pos] == '}') pos++;
                } else {
                    for (int i = 0; i < 4 && pos < len; i++) {
                        buf_append_char(&hex, script[pos++]);
                    }
                }
                char *end = NULL;
                errno = 0;
                unsigned long value = strtoul(hex.data == NULL ? "" : hex.data,
                                              &end, 16);
                if (hex.len > 0 && end != NULL && *end == '\0' &&
                    errno == 0 && value <= 0x10FFFF &&
                    !(value >= 0xD800 && value <= 0xDFFF)) {
                    buf_append_cp(out, (uint32_t)value);
                }
                buf_free(&hex);
                break;
            }
            default: buf_append_cp(out, esc); break;
        }
    }
}

static void browser_execute(const char *command, FluxApp *app,
                            BrowserScreen *screen);
static void browser_handle_key(GfxKey key, FluxApp *app, BrowserScreen *screen);

static void browser_feed(const char *script, FluxApp *app,
                         BrowserScreen *screen) {
    Buf decoded;
    buf_init(&decoded);
    browser_unescape(script, &decoded);
    size_t pos = 0;
    while (pos < decoded.len) {
        uint32_t cp = 0;
        if (utf8_next(decoded.data, decoded.len, &pos, &cp) == 0) break;
        GfxKey key = {0};
        if (cp == '\n') {
            key.kind = GFX_KEY_ENTER;
        } else if (cp == 0x08) {
            key.kind = GFX_KEY_BACKSPACE;
        } else if (cp == 0x1B) {
            key.kind = GFX_KEY_ESCAPE;
        } else if (cp == '\t') {
            key.kind = GFX_KEY_TAB;
        } else {
            key.kind = GFX_KEY_CHAR;
            key.cp = cp;
        }
        browser_handle_key(key, app, screen);
        if (screen->quit) break;
    }
    buf_free(&decoded);
}

static void browser_handle_key(GfxKey key, FluxApp *app,
                               BrowserScreen *screen) {
    if (screen->mode == MODE_HELP) {
        if (key.kind == GFX_KEY_ESCAPE || key.kind == GFX_KEY_ENTER ||
            key.kind == GFX_KEY_QUIT) {
            screen->mode = MODE_NORMAL;
        }
        return;
    }
    if (screen->mode == MODE_EDIT) {
        switch (key.kind) {
            case GFX_KEY_ESCAPE: {
                buf_clear(&app->source);
                buf_append_bytes(&app->source, screen->edit.data,
                                 screen->edit.len);
                buf_clear(&app->output);
                app->last_ok = true;
                size_t rows = count_lines(screen->edit.data, screen->edit.len);
                buf_clear(&app->status);
                buf_printf(&app->status,
                           "redigerade %zu rad%s — skriv kör för att utvärdera",
                           rows, rows == 1 ? "" : "er");
                browser_set_msg(screen, "källkoden sparades med Esc");
                screen->mode = MODE_NORMAL;
                break;
            }
            case GFX_KEY_ENTER: buf_append_char(&screen->edit, '\n'); break;
            case GFX_KEY_BACKSPACE: {
                size_t cut = 0;
                utf8_drop_last(screen->edit.data, screen->edit.len, &cut);
                screen->edit.len = cut;
                if (screen->edit.data != NULL) screen->edit.data[cut] = '\0';
                break;
            }
            case GFX_KEY_TAB: buf_append_cstr(&screen->edit, "  "); break;
            case GFX_KEY_CHAR: buf_append_cp(&screen->edit, key.cp); break;
            case GFX_KEY_QUIT: screen->quit = true; break;
        }
        return;
    }
    switch (key.kind) {
        case GFX_KEY_QUIT: screen->quit = true; break;
        case GFX_KEY_ESCAPE: buf_clear(&screen->input); break;
        case GFX_KEY_BACKSPACE: {
            size_t cut = 0;
            utf8_drop_last(screen->input.data, screen->input.len, &cut);
            screen->input.len = cut;
            if (screen->input.data != NULL) screen->input.data[cut] = '\0';
            break;
        }
        case GFX_KEY_TAB: buf_append_cstr(&screen->input, "  "); break;
        case GFX_KEY_CHAR: buf_append_cp(&screen->input, key.cp); break;
        case GFX_KEY_ENTER: {
            size_t start = 0, end = 0;
            const char *input_data = screen->input.data == NULL
                                       ? "" : screen->input.data;
            utf8_trim(input_data, screen->input.len, &start, &end);
            Buf command;
            buf_init(&command);
            buf_append_bytes(&command, input_data + start, end - start);
            buf_clear(&screen->input);
            browser_execute(command.data == NULL ? "" : command.data, app,
                            screen);
            buf_free(&command);
            break;
        }
    }
}

static size_t first_whitespace_byte(const char *text, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        size_t before = pos;
        uint32_t cp = 0;
        if (utf8_next(text, len, &pos, &cp) == 0) return before;
        if (cp_is_space(cp)) return before;
    }
    return SIZE_MAX;
}

static void browser_example_message(int number, FluxApp *app,
                                    BrowserScreen *screen) {
    Buf message;
    buf_init(&message);
    buf_printf(&message, "exempel %d · ", number);
    buf_append_bytes(&message, app->status.data, app->status.len);
    buf_free(&screen->msg);
    screen->msg = message;
}

static void browser_execute(const char *command, FluxApp *app,
                            BrowserScreen *screen) {
    size_t length = strlen(command);
    size_t split = first_whitespace_byte(command, length);
    size_t name_len = split == SIZE_MAX ? length : split;
    const char *name = command;
    const char *rest = "";
    size_t rest_len = 0;
    if (split != SIZE_MAX) {
        size_t rs = split, re = length;
        utf8_trim(command + split, length - split, &rs, &re);
        rest = command + split + rs;
        rest_len = re - rs;
    }
    (void)rest_len;
    if (name_len == 0) return;
#define NAME_IS(literal) \
    (name_len == sizeof(literal) - 1 && memcmp(name, literal, name_len) == 0)
    if (NAME_IS("kör")) {
        flux_app_run(app);
        size_t rows = count_lines(app->output.data, app->output.len);
        Buf msg;
        buf_init(&msg);
        buf_printf(&msg, "körde %zu rader", rows);
        buf_free(&screen->msg);
        screen->msg = msg;
    } else if (NAME_IS("exempel") || NAME_IS("exempel:")) {
        while (*rest == ' ' || *rest == '\t') {
            rest++;
            rest_len--;
        }
        size_t token_len = 0;
        while (token_len < rest_len && !cp_is_space((unsigned char)rest[token_len])) {
            token_len++;
        }
        size_t number = 0;
        if (parse_usize(rest, token_len, &number) && number <= INT_MAX) {
            flux_app_load_example(app, (int)number);
            browser_example_message((int)number, app, screen);
        } else {
            browser_set_msg(screen, "användning: exempel N (1–4)");
        }
    } else if (NAME_IS("rensa")) {
        buf_clear(&app->output);
        app->last_ok = true;
        browser_set_status(app, "utdata rensad");
        browser_set_msg(screen, "UTDATA-panelen är tom");
    } else if (NAME_IS("hjälp") || NAME_IS("?")) {
        screen->mode = MODE_HELP;
        browser_set_msg(screen, "hjälp · Esc går tillbaka");
    } else if (NAME_IS("redigera")) {
        buf_clear(&screen->edit);
        buf_append_bytes(&screen->edit, app->source.data, app->source.len);
        screen->mode = MODE_EDIT;
        browser_set_msg(screen, "redigera · Esc sparar");
    } else if (NAME_IS("avsluta") || NAME_IS("sluta") || NAME_IS("stäng")) {
        screen->quit = true;
        browser_set_msg(screen, "avslutar");
    } else {
        size_t number = 0;
        if (parse_usize(name, name_len, &number) && number <= INT_MAX) {
            flux_app_load_example(app, (int)number);
            browser_example_message((int)number, app, screen);
        } else {
            Buf msg;
            buf_init(&msg);
            buf_printf(&msg, "okänt kommando: %.*s — skriv hjälp",
                       (int)name_len, name);
            buf_free(&screen->msg);
            screen->msg = msg;
        }
    }
#undef NAME_IS
}

/* --------------------------------------------------------------- painting */

static BRect brect(double x, double y, double w, double h) {
    return (BRect){x, y, w, h};
}

static double clamp_double(double value, double low, double high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

typedef struct {
    BRect source;
    BRect output;
    BRect examples;
    BRect syntax;
    BRect input;
    BRect topbar;
    double bar_y;
} BrowserLayout;

static BrowserLayout browser_layout(double w, double h) {
    double pad = 18.0;
    double body_y = 120.0;
    double status_h = 26.0;
    double input_h = 32.0;
    double body_bottom = h - status_h - input_h - 26.0;
    double body_h = body_bottom - body_y > 120.0 ? body_bottom - body_y : 120.0;
    double left_w = floor((w - 3.0 * pad) * 0.615);
    double right_w = w - left_w - 3.0 * pad;
    if (right_w < 160.0) right_w = 160.0;
    double source_h = floor(body_h * 0.64);
    double output_h = body_h - source_h - 8.0 > 56.0
                    ? body_h - source_h - 8.0 : 56.0;
    double example_h = floor(body_h * 0.40);
    if (example_h > 206.0) example_h = 206.0;
    if (example_h < 46.0 + 4.0 * 21.0) example_h = 46.0 + 4.0 * 21.0;
    double syntax_h = body_h - example_h - 8.0;
    if (syntax_h < 64.0) syntax_h = 64.0;
    BrowserLayout layout;
    layout.source = brect(pad, body_y, left_w, source_h);
    layout.output = brect(pad, body_y + source_h + 8.0, left_w, output_h);
    layout.examples = brect(pad + left_w + pad, body_y, right_w, example_h);
    layout.syntax = brect(pad + left_w + pad, body_y + example_h + 8.0,
                          right_w, syntax_h);
    layout.input = brect(pad, h - status_h - input_h - 10.0,
                         w - 2.0 * pad, input_h);
    layout.topbar = brect(0.0, 0.0, w, 66.0);
    layout.bar_y = h - status_h;
    return layout;
}

static void browser_draw_panel(GfxCanvas *canvas, BRect rect,
                               const char *title, GfxColor panel, GfxColor line,
                               GfxColor accent) {
    gfx_rounded(canvas, rect.x, rect.y, rect.w, rect.h, 10.0, true, panel,
                true, line);
    gfx_text_bold(canvas, rect.x + 16.0, rect.y + 11.0, 11.5, accent, title);
    gfx_line(canvas, rect.x + 14.0, rect.y + 33.0, rect.x + rect.w - 14.0,
             rect.y + 33.0, line);
}

typedef struct {
    char **items;
    size_t count;
    size_t cap;
} CharLines;

static void charlines_push_owned(CharLines *lines, char *text) {
    if (lines->count == lines->cap) {
        size_t cap = lines->cap == 0 ? 16 : lines->cap * 2;
        char **next = realloc(lines->items, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        lines->items = next;
        lines->cap = cap;
    }
    lines->items[lines->count++] = text;
}

static void charlines_free(CharLines *lines) {
    for (size_t i = 0; i < lines->count; i++) free(lines->items[i]);
    free(lines->items);
    lines->items = NULL;
    lines->count = 0;
    lines->cap = 0;
}

static void browser_wrap(GfxCanvas *canvas, const char *text, double size,
                         double width, CharLines *lines) {
    Buf current;
    buf_init(&current);
    size_t len = strlen(text);
    size_t pos = 0;
    while (pos < len) {
        uint32_t cp = 0;
        if (utf8_next(text, len, &pos, &cp) == 0) break;
        Buf candidate;
        buf_init(&candidate);
        buf_append_bytes(&candidate, current.data == NULL ? "" : current.data,
                         current.len);
        buf_append_cp(&candidate, cp);
        if (gfx_text_width(canvas, size, candidate.data) > width &&
            current.len > 0) {
            charlines_push_owned(lines, buf_take(&current));
            buf_clear(&current);
            buf_append_cp(&current, cp);
        } else {
            buf_append_cp(&current, cp);
        }
        buf_free(&candidate);
    }
    if (current.len > 0) {
        charlines_push_owned(lines, buf_take(&current));
    } else {
        buf_free(&current);
    }
    if (lines->count == 0) {
        charlines_push_owned(lines, (char *)calloc(1, 1));
    }
}

static void browser_paint(GfxCanvas *canvas, const FvlLayout *sheet,
                          FluxApp *app, BrowserScreen *screen) {
    double w = (double)gfx_canvas_width(canvas);
    double h = (double)gfx_canvas_height(canvas);
    GfxColor ink = browser_tone(sheet, "ink", brgb(233, 243, 243));
    GfxColor deep = browser_tone(sheet, "deep", brgb(3, 10, 16));
    GfxColor panel = browser_tone(sheet, "panel", brgb(10, 26, 36));
    GfxColor card = browser_tone(sheet, "panel2", brgb(12, 32, 43));
    GfxColor head = browser_tone(sheet, "head", brgb(10, 27, 37));
    GfxColor line = browser_tone(sheet, "line", brgb(22, 48, 61));
    GfxColor bright = browser_tone(sheet, "bright", brgb(38, 80, 100));
    GfxColor muted = browser_tone(sheet, "muted", brgb(125, 151, 162));
    GfxColor dim = browser_tone(sheet, "dim", brgb(77, 104, 116));
    GfxColor lime = browser_tone(sheet, "lime", brgb(201, 255, 87));
    GfxColor lime2 = browser_tone(sheet, "lime2", brgb(224, 255, 142));
    GfxColor cyan = browser_tone(sheet, "cyan", brgb(90, 215, 255));
    GfxColor amber = browser_tone(sheet, "amber", brgb(255, 180, 92));
    GfxColor red = browser_tone(sheet, "red", brgb(255, 107, 122));
    GfxColor status = browser_tone(sheet, "status", brgb(8, 20, 29));
    BrowserLayout layout = browser_layout(w, h);

    gfx_fill(canvas, 0.0, 0.0, w, h, deep);

    /* top bar */
    gfx_fill(canvas, 0.0, 0.0, w, layout.topbar.h, head);
    gfx_fill(canvas, 0.0, layout.topbar.h - 1.0, w, 1.0, line);
    const char *mark = browser_label(sheet, "märke");
    if (mark == NULL) mark = "FLUX GRAF";
    Buf mark_letter;
    buf_init(&mark_letter);
    size_t mark_len = strlen(mark), pos = 0;
    uint32_t first_cp = 'F';
    if (mark_len > 0) (void)utf8_next(mark, mark_len, &pos, &first_cp);
    buf_append_cp(&mark_letter, first_cp);
    gfx_rounded(canvas, 16.0, 13.0, 38.0, 38.0, 19.0, true, card, true, bright);
    gfx_text_bold(canvas, 28.0, 21.0, 17.0, lime, mark_letter.data);
    gfx_text_bold(canvas, 66.0, 13.0, 18.0, ink, mark);
    gfx_text(canvas, 66.0, 37.0, 11.0, muted,
             "självritad webbläsare · RGBA-framebuffer · svenska");
    buf_free(&mark_letter);
    const char *address = browser_label(sheet, "adress");
    if (address == NULL) address = "flux://graf/arbetsyta/dag";
    double address_w = clamp_double(w * 0.30, 210.0, 400.0);
    double ax = w - address_w - 18.0;
    gfx_rounded(canvas, ax, 18.0, address_w, 28.0, 14.0, true, deep, true, line);
    gfx_fill(canvas, ax + 12.0, 28.0, 6.0, 6.0, lime);
    gfx_text_fit(canvas, ax + 26.0, 24.0, 11.0, cyan, address,
                 address_w - 38.0);
    const char *badge = browser_label(sheet, "bygge");
    if (badge == NULL) badge = "TUI 2.0 · LOKAL";
    double badge_w = gfx_text_width(canvas, 10.0, badge) + 20.0;
    double badge_max = w * 0.22;
    if (badge_w > badge_max) badge_w = badge_max;
    if (ax - badge_w - 80.0 > 66.0) {
        gfx_rounded(canvas, ax - badge_w - 14.0, 22.0, badge_w, 20.0, 8.0,
                    true, card, true, line);
        gfx_text_fit(canvas, ax - badge_w - 4.0, 26.0, 10.0, muted, badge,
                     badge_w - 12.0);
    }

    /* toolbar */
    double bx = 18.0;
    for (size_t i = 0; i < 6; i++) {
        const char *label = COMMAND_LABELS[i];
        const char *key = COMMAND_KEYS[i];
        double button_w = gfx_text_width(canvas, 11.5, label) + 34.0;
        if (button_w < 74.0) button_w = 74.0;
        bool hot = i == 0;
        GfxColor button_fill = hot ? lime : card;
        GfxColor button_border = hot ? lime : line;
        GfxColor button_fg = hot ? deep : muted;
        gfx_rounded(canvas, bx, 78.0, button_w, 30.0, 8.0, true, button_fill,
                    true, button_border);
        gfx_text(canvas, bx + 11.0, 86.0, 11.5, button_fg, label);
        double key_w = gfx_text_width(canvas, 9.0, key) + 12.0;
        if (!hot) {
            gfx_rounded(canvas, bx + button_w - key_w - 6.0, 84.0, key_w,
                        17.0, 6.0, true, deep, true, bright);
            gfx_text_fit(canvas, bx + button_w - key_w - 1.0, 88.0, 9.0, dim,
                         key, key_w - 6.0);
        }
        bx += button_w + 8.0;
    }
    char *graph_json = flux_graph_json_n(app->source.data, app->source.len);
    FluxGraph *graph = flux_graph_parse_json(graph_json);
    free(graph_json);
    size_t edges = 0;
    for (size_t i = 0; i < graph->node_count; i++) edges += graph->nodes[i].dep_count;
    Buf counter;
    buf_init(&counter);
    buf_printf(&counter, "%zu noder · %zu kanter · %zu rader",
               graph->node_count, edges,
               count_lines(app->source.data, app->source.len));
    double counter_w = gfx_text_width(canvas, 10.5, counter.data);
    if (bx + counter_w < w - 22.0) {
        gfx_text(canvas, w - counter_w - 22.0, 87.0, 10.5, dim, counter.data);
    }
    buf_free(&counter);

    /* source panel */
    browser_draw_panel(canvas, layout.source, "KÄLLKOD", panel, line, lime);
    Buf tab;
    buf_init(&tab);
    buf_printf(&tab, "graf.flx · %zu rader",
               count_lines(app->source.data, app->source.len));
    gfx_text_fit(canvas, layout.source.x + 108.0, layout.source.y + 13.0,
                 10.5, dim, tab.data, layout.source.w - 128.0);
    buf_free(&tab);
    double code_x = layout.source.x + 52.0;
    size_t total_rows = count_lines(app->source.data, app->source.len);
    size_t fits = (size_t)floor((layout.source.h - 52.0) / 16.5);
    if (fits < 1) fits = 1;
    bool truncated = total_rows > fits;
    size_t max_rows = truncated ? (fits > 1 ? fits - 1 : 1) : fits;
    double row_y = layout.source.y + 42.0;
    double code_width = layout.source.x + layout.source.w - code_x - 14.0;
    size_t source_pos = 0;
    size_t rows_seen = 0;
    while (rows_seen < max_rows && source_pos < app->source.len) {
        size_t start = source_pos;
        while (source_pos < app->source.len && app->source.data[source_pos] != '\n') {
            source_pos++;
        }
        size_t line_len = source_pos - start;
        if (line_len > 0 && app->source.data[start + line_len - 1] == '\r') {
            line_len--;
        }
        if (source_pos < app->source.len) source_pos++;
        Buf code;
        buf_init(&code);
        buf_append_bytes(&code, app->source.data + start, line_len);
        Buf number;
        buf_init(&number);
        buf_printf(&number, "%3zu", rows_seen + 1);
        gfx_text(canvas, layout.source.x + 16.0, row_y, 10.0, dim, number.data);
        buf_free(&number);
        gfx_fill(canvas, layout.source.x + 44.0, row_y - 1.0, 1.0, 12.0, line);
        GfxColor code_color;
        browser_code_color(sheet, code.data, code.len, ink, cyan, lime2, amber,
                           dim, &code_color);
        gfx_text_fit(canvas, code_x, row_y, 11.5, code_color, code.data,
                     code_width);
        buf_free(&code);
        row_y += 16.5;
        rows_seen++;
    }
    if (total_rows == 0) {
        gfx_text(canvas, code_x, row_y, 11.0, dim,
                 "# tomt program — skriv redigera");
    }
    if (truncated) {
        Buf label;
        buf_init(&label);
        buf_printf(&label, "… %zu rader", total_rows);
        double label_w = gfx_text_width(canvas, 9.5, label.data) + 8.0;
        gfx_rounded(canvas, layout.source.x + layout.source.w - label_w - 14.0,
                    row_y - 3.0, label_w, 15.0, 6.0, true, card, false, card);
        gfx_text_fit(canvas,
                     layout.source.x + layout.source.w - label_w - 10.0,
                     row_y - 1.0, 9.5, dim, label.data, label_w);
        buf_free(&label);
    }

    /* output panel */
    browser_draw_panel(canvas, layout.output, "UTDATA", panel, line, lime);
    GfxColor run = app->last_ok ? lime : red;
    const char *run_label = app->last_ok ? "redo" : "FEL";
    double run_w = gfx_text_width(canvas, 10.0, run_label) + 16.0;
    gfx_rounded(canvas, layout.output.x + layout.output.w - run_w - 14.0,
                layout.output.y + 9.0, run_w, 18.0, 7.0, true, card, true,
                run);
    gfx_text(canvas, layout.output.x + layout.output.w - run_w - 6.0,
             layout.output.y + 12.0, 10.0, run, run_label);
    double wrap_width = layout.output.w - 36.0;
    CharLines out_lines = {0};
    size_t trim_s = 0, trim_e = 0;
    utf8_trim(app->output.data == NULL ? "" : app->output.data,
              app->output.len, &trim_s, &trim_e);
    bool output_empty = trim_s == trim_e;
    if (output_empty) {
        charlines_push_owned(
            &out_lines, strdup("(ingen utdata — skriv kör eller exempel N)"));
    } else {
        size_t pos_out = 0;
        while (pos_out < app->output.len) {
            size_t start = pos_out;
            while (pos_out < app->output.len && app->output.data[pos_out] != '\n') {
                pos_out++;
            }
            size_t raw_len = pos_out - start;
            if (raw_len > 0 && app->output.data[start + raw_len - 1] == '\r') {
                raw_len--;
            }
            if (pos_out < app->output.len) pos_out++;
            if (raw_len == 0) {
                charlines_push_owned(&out_lines, (char *)calloc(1, 1));
            } else {
                Buf raw;
                buf_init(&raw);
                buf_append_bytes(&raw, app->output.data + start, raw_len);
                browser_wrap(canvas, raw.data, 11.0, wrap_width, &out_lines);
                buf_free(&raw);
            }
        }
    }
    double cy = layout.output.y + 40.0;
    size_t visible = (size_t)floor((layout.output.h - 48.0) / 16.0);
    if (visible < 1) visible = 1;
    size_t start_line = out_lines.count > visible ? out_lines.count - visible : 0;
    for (size_t i = start_line; i < out_lines.count; i++) {
        GfxColor color = output_empty ? dim : app->last_ok ? ink : red;
        gfx_text_fit(canvas, layout.output.x + 18.0, cy, 11.0, color,
                     out_lines.items[i], wrap_width);
        cy += 16.0;
    }
    charlines_free(&out_lines);

    /* examples panel */
    Buf example_title;
    buf_init(&example_title);
    buf_printf(&example_title, "EXEMPEL · %d", 4);
    browser_draw_panel(canvas, layout.examples, example_title.data, panel, line,
                       cyan);
    buf_free(&example_title);
    double available = layout.examples.h - 46.0;
    if (available < 24.0) available = 24.0;
    double step = available / 4.0;
    if (step < 22.0) step = 22.0;
    if (step > 42.0) step = 42.0;
    double ey = layout.examples.y + 42.0;
    for (int i = 0; i < 4; i++) {
        if (ey + step - 4.0 > layout.examples.y + layout.examples.h - 4.0) break;
        bool selected = app->example == i + 1;
        if (selected) {
            gfx_rounded(canvas, layout.examples.x + 10.0, ey - 4.0,
                        layout.examples.w - 20.0, step - 4.0, 7.0, true, card,
                        false, card);
            gfx_fill(canvas, layout.examples.x + 10.0, ey - 4.0, 3.0,
                     step - 4.0, lime);
        }
        GfxColor fg = selected ? lime2 : ink;
        char id[16];
        (void)snprintf(id, sizeof(id), "%d", i + 1);
        gfx_rounded(canvas, layout.examples.x + 22.0, ey - 2.0, 17.0, 17.0,
                    6.0, true, deep, true, line);
        gfx_text(canvas, layout.examples.x + 27.0, ey + 1.0, 9.5,
                 selected ? lime : muted, id);
        gfx_text_fit(canvas, layout.examples.x + 46.0, ey, 11.0, fg,
                     FLUX_EXAMPLE_NAMES[i], layout.examples.w - 66.0);
        if (step >= 34.0) {
            Buf blurb;
            buf_init(&blurb);
            Buf hint;
            buf_init(&hint);
            browser_first_hint(FLUX_EXAMPLE_SOURCES[i], &hint);
            buf_printf(&blurb, "%zu rader · %s",
                       count_lines(FLUX_EXAMPLE_SOURCES[i],
                                   strlen(FLUX_EXAMPLE_SOURCES[i])),
                       hint.data == NULL ? "" : hint.data);
            gfx_text_fit(canvas, layout.examples.x + 46.0, ey + 15.0, 9.0,
                         muted, blurb.data, layout.examples.w - 66.0);
            buf_free(&blurb);
            buf_free(&hint);
        }
        ey += step;
    }

    /* syntax panel */
    Buf syntax_title;
    buf_init(&syntax_title);
    buf_printf(&syntax_title, "BYGGEN · %zu trådar", sheet->wire_count);
    browser_draw_panel(canvas, layout.syntax, syntax_title.data, panel, line,
                       amber);
    buf_free(&syntax_title);
    static const char *const groups[4] = {
        "DATAGRAM", "STYRNING", "FUNKTIONER", "BYGGEN"
    };
    static const size_t group_counts[4] = {4, 5, 4, 5};
    static const char *const items[4][5] = {
        {"källa", "nod", "sänka", "skriv", NULL},
        {"variabel", "om", "annars", "medan", "retur"},
        {"funktion", "transformera", "filtrera", "reducera", NULL},
        {"summa", "längd", "förena", "läsfil", "skrivfil"}
    };
    bool compact = layout.syntax.h < 150.0;
    double py = layout.syntax.y + (compact ? 42.0 : 44.0);
    double bottom = compact ? layout.syntax.y + layout.syntax.h - 8.0
                           : layout.syntax.y + layout.syntax.h - 42.0;
    for (int g = 0; g < 4; g++) {
        if (py + 16.0 > bottom) break;
        if (!compact) {
            gfx_text(canvas, layout.syntax.x + 16.0, py, 9.5, amber, groups[g]);
            py += 17.0;
        }
        double px = layout.syntax.x + 16.0;
        for (size_t j = 0; j < group_counts[g]; j++) {
            const char *item = items[g][j];
            double chip_w = gfx_text_width(canvas, 9.5, item) + 16.0;
            if (px + chip_w > layout.syntax.x + layout.syntax.w - 14.0) {
                px = layout.syntax.x + 16.0;
                py += 20.0;
                if (py + 16.0 > bottom) break;
            }
            gfx_rounded(canvas, px, py - 2.0, chip_w, 18.0, 6.0, true, card,
                        true, line);
            gfx_text(canvas, px + 8.0, py + 1.0, 9.5, muted, item);
            px += chip_w + 5.0;
        }
        py += compact ? 23.0 : 25.0;
    }
    if (!compact) {
        gfx_line(canvas, layout.syntax.x + 14.0,
                 layout.syntax.y + layout.syntax.h - 34.0,
                 layout.syntax.x + layout.syntax.w - 14.0,
                 layout.syntax.y + layout.syntax.h - 34.0, line);
        if (sheet->wire_count > 0) {
            Buf wire_text;
            buf_init(&wire_text);
            buf_append_bytes(&wire_text, sheet->wires[0].name.data,
                             sheet->wires[0].name.len);
            buf_append_cstr(&wire_text, " → ");
            buf_append_bytes(&wire_text, sheet->wires[0].target.data,
                             sheet->wires[0].target.len);
            gfx_text_fit(canvas, layout.syntax.x + 16.0,
                         layout.syntax.y + layout.syntax.h - 25.0, 9.0, dim,
                         wire_text.data, layout.syntax.w - 32.0);
            buf_free(&wire_text);
        }
    }

    /* input line */
    gfx_rounded(canvas, layout.input.x, layout.input.y, layout.input.w,
                layout.input.h, 9.0, true, card, true, line);
    gfx_text(canvas, layout.input.x + 12.0, layout.input.y + 8.0, 12.0, lime,
             "›");
    const char *typed = screen->mode == MODE_NORMAL &&
                        screen->input.data != NULL ? screen->input.data : "";
    gfx_text_fit(canvas, layout.input.x + 30.0, layout.input.y + 8.0, 11.5, ink,
                 typed, layout.input.w - 44.0);
    if (screen->mode == MODE_NORMAL) {
        double caret_x = layout.input.x + 30.0 +
                         gfx_text_width(canvas, 11.5, typed);
        gfx_fill(canvas, caret_x + 1.0, layout.input.y + 8.0, 1.5, 14.0, lime);
    } else {
        const char *hint = screen->mode == MODE_EDIT
                             ? "redigeringsläge · Esc sparar · Enter ny rad"
                             : "hjälpläge · Esc stänger";
        gfx_text_fit(canvas, layout.input.x + 30.0, layout.input.y + 8.0, 10.5,
                     dim, hint, layout.input.w - 44.0);
    }

    /* status bar */
    gfx_fill(canvas, 0.0, layout.bar_y, w, 26.0, status);
    gfx_fill(canvas, 0.0, layout.bar_y, w, 1.0, line);
    GfxColor dot = app->last_ok ? lime : red;
    gfx_fill(canvas, 16.0, layout.bar_y + 10.0, 6.0, 6.0, dot);
    Buf left;
    buf_init(&left);
    buf_printf(&left, "FLUX 0.4 · GRAF · %s",
               app->status.data == NULL ? "" : app->status.data);
    double left_w = w * 0.44;
    double measured = gfx_text_width(canvas, 10.5, left.data);
    if (measured < left_w) left_w = measured;
    gfx_text_fit(canvas, 28.0, layout.bar_y + 7.0, 10.5, dot, left.data, left_w);
    buf_free(&left);
    Buf meta;
    buf_init(&meta);
    buf_printf(&meta, "%zu noder · %zu kanter", graph->node_count, edges);
    const char *right = screen->msg.len > 0
                          ? screen->msg.data
                          : "kör · exempel N · rensa · hjälp · redigera · avsluta";
    double right_w = gfx_text_width(canvas, 10.0, right) + 2.0;
    double right_max = w * 0.36;
    if (right_w > right_max) right_w = right_max;
    double right_x = w - right_w - 16.0;
    double meta_x = 28.0 + left_w + 18.0;
    double meta_w = right_x - meta_x - 18.0;
    if (meta_w < 0.0) meta_w = 0.0;
    if (meta_w >= gfx_text_width(canvas, 9.5, meta.data)) {
        gfx_text(canvas, meta_x, layout.bar_y + 7.0, 9.5, muted, meta.data);
    }
    buf_free(&meta);
    gfx_text_fit(canvas, right_x, layout.bar_y + 7.0, 10.0, muted, right,
                 right_w);

    /* overlays */
    if (screen->mode == MODE_EDIT) {
        gfx_fill(canvas, 0.0, 0.0, w, h, (GfxColor){0.02, 0.04, 0.05});
        BRect r = brect(70.0, 96.0, w - 140.0, h - 192.0);
        GfxColor line_color = browser_tone(sheet, "line", brgb(22, 48, 61));
        gfx_rounded(canvas, r.x, r.y, r.w, r.h, 12.0, true, card, true,
                    line_color);
        gfx_text_bold(canvas, r.x + 20.0, r.y + 14.0, 13.5, lime,
                      "REDIGERA · Esc sparar");
        gfx_line(canvas, r.x + 16.0, r.y + 42.0, r.x + r.w - 16.0,
                 r.y + 42.0, line_color);
        double y = r.y + 54.0;
        size_t rows = (size_t)floor((r.h - 92.0) / 16.5);
        if (rows < 1) rows = 1;
        size_t pos_edit = 0, row = 0;
        while (row < rows && pos_edit < screen->edit.len) {
            size_t start = pos_edit;
            while (pos_edit < screen->edit.len &&
                   screen->edit.data[pos_edit] != '\n') pos_edit++;
            size_t raw_len = pos_edit - start;
            if (raw_len > 0 &&
                screen->edit.data[start + raw_len - 1] == '\r') raw_len--;
            if (pos_edit < screen->edit.len) pos_edit++;
            Buf code;
            buf_init(&code);
            buf_append_bytes(&code, screen->edit.data + start, raw_len);
            Buf number;
            buf_init(&number);
            buf_printf(&number, "%3zu", row + 1);
            gfx_text(canvas, r.x + 20.0, y, 10.0, dim, number.data);
            buf_free(&number);
            GfxColor code_color;
            browser_code_color(sheet, code.data, code.len, ink,
                               brgb(90, 215, 255), brgb(224, 255, 142),
                               brgb(255, 180, 92), dim, &code_color);
            gfx_text_fit(canvas, r.x + 54.0, y, 11.5, code_color, code.data,
                         r.w - 80.0);
            buf_free(&code);
            y += 16.5;
            row++;
        }
        gfx_text_fit(canvas, r.x + 20.0, r.y + r.h - 26.0, 10.0, muted,
                     "Enter = ny rad · Backspace = radera · Tab = två mellanslag · Esc = spara",
                     r.w - 40.0);
    }
    if (screen->mode == MODE_HELP) {
        gfx_fill(canvas, 0.0, 0.0, w, h, (GfxColor){0.02, 0.04, 0.05});
        BRect r = brect(150.0, 88.0, w - 300.0, h - 186.0);
        GfxColor line_color = browser_tone(sheet, "line", brgb(22, 48, 61));
        gfx_rounded(canvas, r.x, r.y, r.w, r.h, 14.0, true, card, true,
                    line_color);
        gfx_text_bold(canvas, r.x + 24.0, r.y + 16.0, 14.0, lime,
                      "KOMMANDON · Flux GRAF");
        gfx_line(canvas, r.x + 20.0, r.y + 46.0, r.x + r.w - 20.0,
                 r.y + 46.0, line_color);
        double y = r.y + 60.0;
        for (size_t i = 0; i < 8; i++) {
            if (y > r.y + r.h - 46.0) break;
            gfx_rounded(canvas, r.x + 22.0, y - 3.0, 104.0, 20.0, 6.0, true,
                        (GfxColor){0.05, 0.12, 0.16}, false, card);
            gfx_text_fit(canvas, r.x + 32.0, y + 1.0, 10.5, lime,
                         HELP_LABELS[i], 88.0);
            gfx_text_fit(canvas, r.x + 140.0, y + 1.0, 11.0, ink,
                         HELP_TEXTS[i], r.w - 166.0);
            y += 27.0;
        }
        gfx_text_fit(canvas, r.x + 24.0, r.y + r.h - 26.0, 10.0, muted,
                     "Esc / Enter stänger · inmatningsraden tar svenska kommandon",
                     r.w - 48.0);
    }
    flux_graph_free(graph);
}

static void browser_handle_key(GfxKey key, FluxApp *app, BrowserScreen *screen);

static bool browser_step(void *ctx, GfxCanvas *canvas, GfxKey key,
                         bool has_key) {
    BrowserContext *context = ctx;
    if (has_key) {
        browser_handle_key(key, context->app, context->screen);
    }
    browser_paint(canvas, context->layout, context->app, context->screen);
    return !context->screen->quit;
}

static int browser_run_window(const FvlLayout *layout, FluxApp *app,
                              BrowserScreen *screen) {
    const char *address = browser_label(layout, "adress");
    if (address == NULL) address = "flux://graf/arbetsyta/dag";
    Buf title;
    buf_init(&title);
    buf_printf(&title, "Flux GRAF — %s", address);
    BrowserContext context = {layout, app, screen};
    int result = gfx_run_window(title.data, BROWSER_W, BROWSER_H, browser_step,
                                &context);
    buf_free(&title);
    return result;
}

int flux_browser_command(const FvlLayout *layout, int argc, char **argv,
                         bool require_out) {
    const char *out_path = NULL;
    size_t width = BROWSER_W;
    size_t height = BROWSER_H;
    bool has_example = false;
    int example = 0;
    char *keys = NULL;
    for (int i = 0; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--out") == 0 || strcmp(arg, "-o") == 0) {
            i++;
            if (i >= argc) {
                fprintf(stderr, "browser: --out behöver en sökväg\n");
                free(keys);
                return 2;
            }
            out_path = argv[i];
        } else if (strcmp(arg, "--width") == 0) {
            i++;
            if (i >= argc || !parse_c_size(argv[i], &width)) {
                fprintf(stderr, "browser: --width behöver ett tal\n");
                free(keys);
                return 2;
            }
        } else if (strcmp(arg, "--height") == 0) {
            i++;
            if (i >= argc || !parse_c_size(argv[i], &height)) {
                fprintf(stderr, "browser: --height behöver ett tal\n");
                free(keys);
                return 2;
            }
        } else if (strcmp(arg, "--keys") == 0 || strcmp(arg, "-k") == 0) {
            i++;
            if (i >= argc) {
                fprintf(stderr, "browser: --keys behöver en sträng\n");
                free(keys);
                return 2;
            }
            free(keys);
            keys = strdup(argv[i]);
        } else if (strcmp(arg, "--example") == 0 || strcmp(arg, "-e") == 0) {
            i++;
            size_t number = 0;
            if (i >= argc || !parse_c_size(argv[i], &number)) {
                fprintf(stderr, "browser: --example behöver ett tal\n");
                free(keys);
                return 2;
            }
            has_example = true;
            example = number > (size_t)INT_MAX ? INT_MAX : (int)number;
        } else if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            printf("användning: flux browser [--width N --height N]\n");
            printf("             flux render --out frame.ppm [--width N --height N] [--example N] [--keys TEXT]\n");
            free(keys);
            return 0;
        } else {
            fprintf(stderr, "browser: okänt val %s\n", arg);
            free(keys);
            return 2;
        }
    }

    FluxApp app;
    flux_app_init(&app);
    BrowserScreen screen;
    browser_screen_init(&screen);
    if (has_example) flux_app_load_example(&app, example);

    int result = 0;
    if (out_path != NULL) {
        size_t cw = width < 640 ? 640 : width;
        size_t ch = height < 420 ? 420 : height;
        GfxCanvas *canvas = gfx_canvas_new(cw, ch);
        if (canvas == NULL) {
            fprintf(stderr, "browser: kan inte skapa en %zux%zu yta\n", cw, ch);
            result = 1;
        } else {
            if (keys != NULL) browser_feed(keys, &app, &screen);
            browser_paint(canvas, layout, &app, &screen);
            char *error = NULL;
            if (gfx_write_ppm(canvas, out_path, &error)) {
                printf("wrote %s (%zux%zu)\n", out_path, cw, ch);
            } else {
                fprintf(stderr, "browser: kan inte skriva %s: %s\n", out_path,
                        error == NULL ? "okänt fel" : error);
                result = 1;
            }
            free(error);
            gfx_canvas_free(canvas);
        }
    } else if (require_out) {
        fprintf(stderr, "browser: render behöver --out <fil.ppm>\n");
        result = 2;
    } else {
        result = browser_run_window(layout, &app, &screen);
    }
    free(keys);
    browser_screen_free(&screen);
    flux_app_free(&app);
    return result;
}
