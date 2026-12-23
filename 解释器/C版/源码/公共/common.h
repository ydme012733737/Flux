#ifndef FLUX_COMMON_H
#define FLUX_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* All slices are UTF-8 unless a function explicitly says otherwise. */
typedef struct {
    char *data;
    size_t len;
} Str;

typedef struct Buf {
    char *data;
    size_t len;
    size_t cap;
} Buf;

typedef struct {
    void **ptrs;
    size_t count;
    size_t cap;
} Arena;

void common_init(void);

void arena_init(Arena *arena);
void arena_free(Arena *arena);
void *arena_alloc(Arena *arena, size_t size);
void *arena_memdup(Arena *arena, const void *data, size_t size);
char *arena_strndup(Arena *arena, const char *data, size_t len);
Str str_from_bytes(Arena *arena, const char *data, size_t len);
Str str_from_cstr(Arena *arena, const char *data);
Str str_concat(Arena *arena, Str a, Str b);
bool str_eq(Str a, Str b);
bool str_eq_cstr(Str a, const char *b);
bool str_has_prefix_cstr(Str a, const char *prefix);

void buf_init(Buf *buf);
void buf_free(Buf *buf);
void buf_clear(Buf *buf);
void buf_reserve(Buf *buf, size_t extra);
void buf_append_bytes(Buf *buf, const void *data, size_t len);
void buf_append_cstr(Buf *buf, const char *text);
void buf_append_char(Buf *buf, char ch);
void buf_append_cp(Buf *buf, uint32_t cp);
void buf_printf(Buf *buf, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
char *buf_take(Buf *buf);

/* Decode one UTF-8 code point. Returns the consumed byte count, or 0 at the
 * end of the slice or on malformed input. */
int utf8_next(const char *text, size_t len, size_t *pos, uint32_t *cp);
/* Byte offset of the code point immediately before `pos`. */
size_t utf8_prev(const char *text, size_t pos);
size_t utf8_count(const char *text, size_t len);
size_t utf8_count_str(Str text);
bool utf8_valid(const char *text, size_t len);
bool cp_is_alpha(uint32_t cp);
bool cp_is_alnum(uint32_t cp);
bool cp_is_space(uint32_t cp);
uint32_t cp_to_upper(uint32_t cp);
uint32_t cp_to_lower(uint32_t cp);
void utf8_upper(Arena *arena, Str text, Str *out);
void utf8_lower(Arena *arena, Str text, Str *out);

void utf8_trim(const char *text, size_t len, size_t *start, size_t *end);
size_t count_lines(const char *text, size_t len);
void utf8_take(const char *text, size_t len, size_t nchars, size_t *out_len);
void utf8_drop_last(const char *text, size_t len, size_t *out_len);

/* Flux Display for the f64 values in Flux (shortest round trip,
 * decimal notation, with the language's integer shortcut). */
void format_number(Buf *out, double value);

/* Allocate and set a human-readable error message. Returns false. */
bool set_error_msg(int line, char **message, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
void clear_error_msg(char **message);

#endif
