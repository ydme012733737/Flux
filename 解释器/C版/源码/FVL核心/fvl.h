#ifndef FVL_H
#define FVL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "common.h"

#define FVL_LANGUAGE_NAME "Flux View Language (FVL)"

typedef struct {
    int line;
    char *message;
} FvlError;

typedef enum { FVL_CELLS, FVL_PERCENT } FvlLengthKind;

typedef struct {
    FvlLengthKind kind;
    int64_t value;
} FvlLength;

typedef struct {
    Str name;
    unsigned char r;
    unsigned char g;
    unsigned char b;
} FvlTone;

typedef struct {
    Str name;
    int line;
    bool has_fg;
    Str fg;
    bool has_bg;
    Str bg;
    bool has_border;
    Str border;
    bool bold;
} FvlStyle;

typedef struct {
    Str kind;
    Str id;
    FvlLength x;
    FvlLength y;
    FvlLength w;
    FvlLength h;
    Str label;
    Str note;
    Str glyph;
    Str action;
    Str data;
    Str align;
    Str style;
    bool has_border;
    bool border;
    int line;
} FvlElement;

typedef struct {
    Str name;
    Str target;
} FvlWire;

typedef struct {
    Arena arena;
    Str title;
    int64_t cols;
    int64_t rows;
    FvlTone *tones;
    size_t tone_count;
    FvlStyle *styles;
    size_t style_count;
    FvlElement *elements;
    size_t element_count;
    FvlWire *wires;
    size_t wire_count;
    size_t steps;
} FvlLayout;

void fvl_error_init(FvlError *error);
void fvl_error_free(FvlError *error);
void fvl_layout_init(FvlLayout *layout);
void fvl_layout_free(FvlLayout *layout);

/* Lex, parse and evaluate FVL source. On success `layout` owns an arena and
 * must be released with fvl_layout_free(). On failure `error` is populated. */
bool fvl_run(const char *source, FvlLayout *layout, FvlError *error);

const FvlTone *fvl_find_tone(const FvlLayout *layout, const char *name);
const FvlStyle *fvl_find_style(const FvlLayout *layout, const char *name);
const FvlElement *fvl_find_element(const FvlLayout *layout, const char *id);

#endif
