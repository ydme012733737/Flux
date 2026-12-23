#include "gfx.h"

#include "common.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef void *id;
typedef void *SEL;

extern id objc_getClass(const char *name);
extern SEL sel_registerName(const char *name);
extern void *objc_msgSend(void);

static id gfx_cls(const char *name) {
    return objc_getClass(name);
}

static SEL gfx_sel(const char *name) {
    return sel_registerName(name);
}

static id gfx_m0(id object, const char *selector) {
    typedef id (*Fn)(id, SEL);
    return ((Fn)(void *)objc_msgSend)(object, gfx_sel(selector));
}

static id gfx_nsstring(const char *text) {
    typedef id (*Alloc)(id, SEL);
    typedef id (*Init)(id, SEL, const char *);
    id object = ((Alloc)(void *)objc_msgSend)(gfx_cls("NSString"), gfx_sel("alloc"));
    return ((Init)(void *)objc_msgSend)(object, gfx_sel("initWithUTF8String:"),
                                        text);
}

struct GfxCanvas {
    size_t w;
    size_t h;
    unsigned char *buf;
    CGContextRef ctx;
    CGColorSpaceRef space;
};

static double gfx_bottom(const GfxCanvas *canvas, double top, double height) {
    return (double)canvas->h - (top + height);
}

GfxCanvas *gfx_canvas_new(size_t width, size_t height) {
    if (width == 0 || height == 0 || width > 16384 || height > 16384) {
        return NULL;
    }
    GfxCanvas *canvas = calloc(1, sizeof(*canvas));
    if (canvas == NULL) return NULL;
    canvas->w = width;
    canvas->h = height;
    canvas->buf = calloc(width * height, 4);
    if (canvas->buf == NULL) {
        free(canvas);
        return NULL;
    }
    canvas->space = CGColorSpaceCreateDeviceRGB();
    if (canvas->space == NULL) {
        free(canvas->buf);
        free(canvas);
        return NULL;
    }
    uint32_t info = (uint32_t)kCGImageAlphaPremultipliedLast |
                    (uint32_t)kCGBitmapByteOrder32Big;
    canvas->ctx = CGBitmapContextCreate(canvas->buf, width, height, 8,
                                        width * 4, canvas->space, info);
    if (canvas->ctx == NULL) {
        CGColorSpaceRelease(canvas->space);
        free(canvas->buf);
        free(canvas);
        return NULL;
    }
    return canvas;
}

void gfx_canvas_free(GfxCanvas *canvas) {
    if (canvas == NULL) return;
    if (canvas->ctx != NULL) CGContextRelease(canvas->ctx);
    if (canvas->space != NULL) CGColorSpaceRelease(canvas->space);
    free(canvas->buf);
    free(canvas);
}

size_t gfx_canvas_width(const GfxCanvas *canvas) {
    return canvas == NULL ? 0 : canvas->w;
}

size_t gfx_canvas_height(const GfxCanvas *canvas) {
    return canvas == NULL ? 0 : canvas->h;
}

const unsigned char *gfx_canvas_pixels(const GfxCanvas *canvas) {
    return canvas == NULL ? NULL : canvas->buf;
}

void gfx_fill(GfxCanvas *canvas, double x, double y, double w, double h,
              GfxColor color) {
    CGContextSetRGBFillColor(canvas->ctx, color.r, color.g, color.b, 1.0);
    CGContextFillRect(canvas->ctx,
                      CGRectMake(x, gfx_bottom(canvas, y, h), w, h));
}

void gfx_stroke(GfxCanvas *canvas, double x, double y, double w, double h,
                GfxColor color) {
    CGContextSetRGBStrokeColor(canvas->ctx, color.r, color.g, color.b, 1.0);
    CGContextSetLineWidth(canvas->ctx, 1.0);
    CGContextStrokeRect(canvas->ctx,
                        CGRectMake(x, gfx_bottom(canvas, y, h), w, h));
}

void gfx_line(GfxCanvas *canvas, double x1, double y1, double x2, double y2,
              GfxColor color) {
    CGContextSetRGBStrokeColor(canvas->ctx, color.r, color.g, color.b, 1.0);
    CGContextSetLineWidth(canvas->ctx, 1.0);
    CGContextMoveToPoint(canvas->ctx, x1, (double)canvas->h - y1);
    CGContextAddLineToPoint(canvas->ctx, x2, (double)canvas->h - y2);
    CGContextStrokePath(canvas->ctx);
}

void gfx_rounded(GfxCanvas *canvas, double x, double y, double w, double h,
                 double radius, bool has_fill, GfxColor fill, bool has_stroke,
                 GfxColor stroke) {
    CGPathRef path = CGPathCreateWithRoundedRect(
        CGRectMake(x, gfx_bottom(canvas, y, h), w, h), radius, radius, NULL);
    if (has_fill) {
        CGContextSetRGBFillColor(canvas->ctx, fill.r, fill.g, fill.b, 1.0);
        CGContextAddPath(canvas->ctx, path);
        CGContextFillPath(canvas->ctx);
    }
    if (has_stroke) {
        CGContextSetRGBStrokeColor(canvas->ctx, stroke.r, stroke.g, stroke.b,
                                   1.0);
        CGContextSetLineWidth(canvas->ctx, 1.0);
        CGContextAddPath(canvas->ctx, path);
        CGContextStrokePath(canvas->ctx);
    }
    CGPathRelease(path);
}

static CFStringRef gfx_cfstring(const char *text, size_t len) {
    return CFStringCreateWithBytes(kCFAllocatorDefault, (const UInt8 *)text,
                                   (CFIndex)len, kCFStringEncodingUTF8, false);
}

static bool gfx_starts_rtl(const char *text, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        uint32_t cp = 0;
        if (utf8_next(text, len, &pos, &cp) == 0) break;
        if ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return false;
        if ((cp >= 0x0590 && cp <= 0x08FF) ||
            (cp >= 0xFB1D && cp <= 0xFDFF) ||
            (cp >= 0xFE70 && cp <= 0xFEFF)) {
            return true;
        }
        if (cp_is_alnum(cp)) return false;
    }
    return false;
}

static void gfx_text_font(GfxCanvas *canvas, double x, double y, double size,
                          GfxColor color, const char *text, size_t len,
                          const char *family) {
    if (len == 0) return;
    Buf shaped;
    buf_init(&shaped);
    const char *shown = text;
    size_t shown_len = len;
    if (gfx_starts_rtl(text, len)) {
        buf_append_cp(&shaped, 0x200F);
        buf_append_bytes(&shaped, text, len);
        shown = shaped.data;
        shown_len = shaped.len;
    }
    CFStringRef font_name = gfx_cfstring(family, strlen(family));
    CTFontRef font = CTFontCreateWithName(font_name, size, NULL);
    CFRelease(font_name);
    CGColorRef cg_color = CGColorCreateGenericRGB(color.r, color.g, color.b, 1.0);
    const void *keys[2] = {kCTFontAttributeName, kCTForegroundColorAttributeName};
    const void *values[2] = {font, cg_color};
    CFDictionaryRef attributes = CFDictionaryCreate(
        kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFStringRef string = gfx_cfstring(shown, shown_len);
    CFAttributedStringRef attributed =
        CFAttributedStringCreate(kCFAllocatorDefault, string, attributes);
    CTLineRef line = CTLineCreateWithAttributedString(attributed);
    double ascent = CTFontGetAscent(font);
    CGContextSetTextPosition(canvas->ctx, x,
                             (double)canvas->h - (y + ascent));
    CTLineDraw(line, canvas->ctx);
    CFRelease(line);
    CFRelease(attributed);
    CFRelease(string);
    CFRelease(attributes);
    CFRelease(cg_color);
    CFRelease(font);
    buf_free(&shaped);
}

void gfx_text(GfxCanvas *canvas, double x, double y, double size,
              GfxColor color, const char *text) {
    gfx_text_font(canvas, x, y, size, color, text, strlen(text), "Menlo");
}

void gfx_text_bold(GfxCanvas *canvas, double x, double y, double size,
                   GfxColor color, const char *text) {
    gfx_text_font(canvas, x, y, size, color, text, strlen(text), "Menlo-Bold");
}

static double gfx_text_width_n(const GfxCanvas *canvas, double size,
                               const char *text, size_t len) {
    (void)canvas;
    if (len == 0) return 0;
    CFStringRef font_name = gfx_cfstring("Menlo", 5);
    CTFontRef font = CTFontCreateWithName(font_name, size, NULL);
    CFRelease(font_name);
    CGColorRef color = CGColorCreateGenericRGB(1.0, 1.0, 1.0, 1.0);
    const void *keys[2] = {kCTFontAttributeName, kCTForegroundColorAttributeName};
    const void *values[2] = {font, color};
    CFDictionaryRef attributes = CFDictionaryCreate(
        kCFAllocatorDefault, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
        &kCFTypeDictionaryValueCallBacks);
    CFStringRef string = gfx_cfstring(text, len);
    CFAttributedStringRef attributed =
        CFAttributedStringCreate(kCFAllocatorDefault, string, attributes);
    CTLineRef line = CTLineCreateWithAttributedString(attributed);
    double width = CTLineGetTypographicBounds(line, NULL, NULL, NULL);
    CFRelease(line);
    CFRelease(attributed);
    CFRelease(string);
    CFRelease(attributes);
    CFRelease(color);
    CFRelease(font);
    return width;
}

double gfx_text_width(const GfxCanvas *canvas, double size, const char *text) {
    return gfx_text_width_n(canvas, size, text, strlen(text));
}

void gfx_text_fit(GfxCanvas *canvas, double x, double y, double size,
                  GfxColor color, const char *text, double max_width) {
    if (max_width <= 0) return;
    size_t len = strlen(text);
    size_t cut = len;
    size_t chosen = len;
    if (gfx_text_width_n(canvas, size, text, len) > max_width) {
        while (cut > 0) {
            cut = utf8_prev(text, cut);
            if (gfx_text_width_n(canvas, size, text, cut) <= max_width) {
                chosen = cut;
                break;
            }
        }
    }
    gfx_text_font(canvas, x, y, size, color, text, chosen, "Menlo");
}

bool gfx_write_ppm(const GfxCanvas *canvas, const char *path, char **error) {
    *error = NULL;
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        Buf message;
        buf_init(&message);
        buf_printf(&message, "%s", strerror(errno));
        *error = buf_take(&message);
        return false;
    }
    bool ok = fprintf(file, "P6\n%zu %zu\n255\n", canvas->w, canvas->h) > 0;
    if (ok) {
        size_t count = canvas->w * canvas->h;
        for (size_t i = 0; i < count; i++) {
            if (fwrite(canvas->buf + i * 4, 1, 3, file) != 3) {
                ok = false;
                break;
            }
        }
    }
    if (fclose(file) != 0) ok = false;
    if (!ok) {
        int saved = errno;
        Buf message;
        buf_init(&message);
        buf_printf(&message, "%s", strerror(saved));
        free(*error);
        *error = buf_take(&message);
    }
    return ok;
}

typedef enum {
    GFX_NATIVE_CHAR,
    GFX_NATIVE_ENTER,
    GFX_NATIVE_BACKSPACE,
    GFX_NATIVE_ESCAPE,
    GFX_NATIVE_QUIT,
    GFX_NATIVE_TAB
} GfxNativeKeyKind;

typedef struct {
    GfxNativeKeyKind kind;
    uint32_t cp;
} GfxNativeKey;

static bool gfx_decode_key(id event, GfxNativeKey *out) {
    typedef uint64_t (*FnU64)(id, SEL);
    typedef id (*FnId)(id, SEL);
    uint64_t code = ((FnU64)(void *)objc_msgSend)(event, gfx_sel("keyCode"));
    uint64_t flags = ((FnU64)(void *)objc_msgSend)(event,
                                                  gfx_sel("modifierFlags"));
    bool command = (flags & (UINT64_C(1) << 20)) != 0;
    if (code == 36 || code == 76) {
        *out = (GfxNativeKey){GFX_NATIVE_ENTER, 0};
        return true;
    }
    if (code == 51 || code == 117) {
        *out = (GfxNativeKey){GFX_NATIVE_BACKSPACE, 0};
        return true;
    }
    if (code == 53) {
        *out = (GfxNativeKey){GFX_NATIVE_ESCAPE, 0};
        return true;
    }
    if (code == 48) {
        *out = (GfxNativeKey){GFX_NATIVE_TAB, 0};
        return true;
    }
    /* NSEvent exposes its typed characters through -characters (an NSString);
     * -UTF8String is an NSString method, not an NSEvent method. */
    id characters = ((FnId)(void *)objc_msgSend)(event, gfx_sel("characters"));
    id pointer = characters == NULL
                   ? NULL
                   : ((FnId)(void *)objc_msgSend)(characters,
                                                  gfx_sel("UTF8String"));
    const char *text = pointer == NULL ? NULL : (const char *)pointer;
    if (text == NULL) return false;
    if (command && (text[0] == 'q' || text[0] == 'Q') && text[1] == '\0') {
        *out = (GfxNativeKey){GFX_NATIVE_QUIT, 0};
        return true;
    }
    size_t len = strlen(text);
    size_t pos = 0;
    uint32_t cp = 0;
    int n = utf8_next(text, len, &pos, &cp);
    if (n == 0 || pos != len) return false;
    *out = (GfxNativeKey){GFX_NATIVE_CHAR, cp};
    return true;
}

static id gfx_canvas_nsimage(GfxCanvas *canvas) {
    size_t byte_count = canvas->w * canvas->h * 4;
    CGDataProviderRef provider =
        CGDataProviderCreateWithData(NULL, canvas->buf, byte_count, NULL);
    uint32_t info = (uint32_t)kCGImageAlphaPremultipliedLast |
                    (uint32_t)kCGBitmapByteOrder32Big;
    CGImageRef cg = CGImageCreate(canvas->w, canvas->h, 8, 32, canvas->w * 4,
                                  canvas->space, info, provider, NULL, false,
                                  kCGRenderingIntentDefault);
    CGSize size = {(CGFloat)canvas->w, (CGFloat)canvas->h};
    typedef id (*FnInitImage)(id, SEL, CGImageRef, CGSize);
    id allocated = gfx_m0(gfx_cls("NSImage"), "alloc");
    id image = ((FnInitImage)(void *)objc_msgSend)(
        allocated, gfx_sel("initWithCGImage:size:"), cg, size);
    if (cg != NULL) CGImageRelease(cg);
    if (provider != NULL) CGDataProviderRelease(provider);
    return image;
}

int gfx_run_window(const char *title, size_t width, size_t height, GfxStep step,
                   void *ctx) {
    GfxCanvas *canvas = gfx_canvas_new(width, height);
    if (canvas == NULL) return 1;
    GfxKey initial_key = {0};
    if (!step(ctx, canvas, initial_key, false)) {
        gfx_canvas_free(canvas);
        return 0;
    }

    id application = gfx_m0(gfx_cls("NSApplication"), "sharedApplication");
    typedef void (*FnSetPolicy)(id, SEL, long long);
    ((FnSetPolicy)(void *)objc_msgSend)(application,
                                        gfx_sel("setActivationPolicy:"), 0);

    id window_alloc = gfx_m0(gfx_cls("NSWindow"), "alloc");
    CGRect rect = CGRectMake(80.0, 80.0, (double)width, (double)height);
    typedef id (*FnWindowInit)(id, SEL, CGRect, uint64_t, uint64_t, bool);
    id window = ((FnWindowInit)(void *)objc_msgSend)(
        window_alloc, gfx_sel("initWithContentRect:styleMask:backing:defer:"),
        rect, 7, 2, false);
    id title_string = gfx_nsstring(title);
    typedef void (*FnSetId)(id, SEL, id);
    ((FnSetId)(void *)objc_msgSend)(window, gfx_sel("setTitle:"), title_string);

    id image_view_alloc = gfx_m0(gfx_cls("NSImageView"), "alloc");
    typedef id (*FnViewInit)(id, SEL, CGRect);
    id image_view = ((FnViewInit)(void *)objc_msgSend)(
        image_view_alloc, gfx_sel("initWithFrame:"), rect);
    ((FnSetId)(void *)objc_msgSend)(window, gfx_sel("setContentView:"),
                                   image_view);
    typedef void (*FnNil)(id, SEL, id);
    ((FnNil)(void *)objc_msgSend)(window, gfx_sel("makeKeyAndOrderFront:"),
                                  NULL);
    typedef bool (*FnBoolArg)(id, SEL, bool);
    ((FnBoolArg)(void *)objc_msgSend)(application,
                                      gfx_sel("activateIgnoringOtherApps:"),
                                      true);

    id image = gfx_canvas_nsimage(canvas);
    ((FnSetId)(void *)objc_msgSend)(image_view, gfx_sel("setImage:"), image);

    bool running = true;
    while (running) {
        id pool_alloc = gfx_m0(gfx_cls("NSAutoreleasePool"), "alloc");
        id pool = gfx_m0(pool_alloc, "init");
        id date = gfx_m0(gfx_cls("NSDate"), "distantPast");
        typedef id (*FnNextEvent)(id, SEL, uint64_t, id, id, bool);
        id event = ((FnNextEvent)(void *)objc_msgSend)(
            application, gfx_sel("nextEventMatchingMask:untilDate:inMode:dequeue:"),
            UINT64_MAX, date, (id)kCFRunLoopDefaultMode, true);
        if (event == NULL) {
            usleep(6000);
        } else {
            typedef uint64_t (*FnU64)(id, SEL);
            uint64_t type = ((FnU64)(void *)objc_msgSend)(event,
                                                         gfx_sel("type"));
            if (type == 10) {
                GfxNativeKey native;
                if (gfx_decode_key(event, &native)) {
                    GfxKey key = {0};
                    switch (native.kind) {
                        case GFX_NATIVE_CHAR:
                            key.kind = GFX_KEY_CHAR;
                            key.cp = native.cp;
                            break;
                        case GFX_NATIVE_ENTER: key.kind = GFX_KEY_ENTER; break;
                        case GFX_NATIVE_BACKSPACE: key.kind = GFX_KEY_BACKSPACE; break;
                        case GFX_NATIVE_ESCAPE: key.kind = GFX_KEY_ESCAPE; break;
                        case GFX_NATIVE_QUIT: key.kind = GFX_KEY_QUIT; break;
                        case GFX_NATIVE_TAB: key.kind = GFX_KEY_TAB; break;
                    }
                    bool keep = step(ctx, canvas, key, true);
                    id next = gfx_canvas_nsimage(canvas);
                    ((FnSetId)(void *)objc_msgSend)(image_view,
                                                    gfx_sel("setImage:"), next);
                    typedef void (*FnRelease)(id, SEL);
                    ((FnRelease)(void *)objc_msgSend)(image, gfx_sel("release"));
                    image = next;
                    ((FnNil)(void *)objc_msgSend)(window,
                                                  gfx_sel("displayIfNeeded"),
                                                  NULL);
                    if (!keep) running = false;
                }
            } else {
                ((FnSetId)(void *)objc_msgSend)(application, gfx_sel("sendEvent:"),
                                               event);
            }
            typedef bool (*FnBool0)(id, SEL);
            bool visible = ((FnBool0)(void *)objc_msgSend)(window,
                                                           gfx_sel("isVisible"));
            if (!visible) running = false;
        }
        typedef void (*FnVoid0)(id, SEL);
        ((FnVoid0)(void *)objc_msgSend)(pool, gfx_sel("drain"));
    }
    typedef void (*FnRelease)(id, SEL);
    ((FnRelease)(void *)objc_msgSend)(image, gfx_sel("release"));
    gfx_canvas_free(canvas);
    return 0;
}
