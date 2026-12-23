#ifndef FLUX_GFX_H
#define FLUX_GFX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    double r;
    double g;
    double b;
} GfxColor;

typedef enum {
    GFX_KEY_CHAR,
    GFX_KEY_ENTER,
    GFX_KEY_BACKSPACE,
    GFX_KEY_ESCAPE,
    GFX_KEY_QUIT,
    GFX_KEY_TAB
} GfxKeyKind;

typedef struct {
    GfxKeyKind kind;
    uint32_t cp;
} GfxKey;

typedef struct GfxCanvas GfxCanvas;

GfxCanvas *gfx_canvas_new(size_t width, size_t height);
void gfx_canvas_free(GfxCanvas *canvas);
size_t gfx_canvas_width(const GfxCanvas *canvas);
size_t gfx_canvas_height(const GfxCanvas *canvas);

void gfx_fill(GfxCanvas *canvas, double x, double y, double w, double h,
              GfxColor color);
void gfx_stroke(GfxCanvas *canvas, double x, double y, double w, double h,
                GfxColor color);
void gfx_line(GfxCanvas *canvas, double x1, double y1, double x2, double y2,
              GfxColor color);
void gfx_rounded(GfxCanvas *canvas, double x, double y, double w, double h,
                 double radius, bool has_fill, GfxColor fill, bool has_stroke,
                 GfxColor stroke);
void gfx_text(GfxCanvas *canvas, double x, double y, double size, GfxColor color,
              const char *text);
void gfx_text_bold(GfxCanvas *canvas, double x, double y, double size,
                   GfxColor color, const char *text);
double gfx_text_width(const GfxCanvas *canvas, double size, const char *text);
void gfx_text_fit(GfxCanvas *canvas, double x, double y, double size,
                  GfxColor color, const char *text, double max_width);
bool gfx_write_ppm(const GfxCanvas *canvas, const char *path, char **error);

/* Native self-drawn NSWindow. `step(ctx, canvas, key, has_key)` is invoked
 * once before opening, then after each key event. It returns false to quit. */
typedef bool (*GfxStep)(void *ctx, GfxCanvas *canvas, GfxKey key, bool has_key);
int gfx_run_window(const char *title, size_t width, size_t height, GfxStep step,
                   void *ctx);

/* Unit-test-friendly canvas snapshot access (RGBA bytes, 4 per pixel). */
const unsigned char *gfx_canvas_pixels(const GfxCanvas *canvas);

#endif
