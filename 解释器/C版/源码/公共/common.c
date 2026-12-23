#include "common.h"

#include <errno.h>
#include <locale.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

void common_init(void) {
    const char *locales[] = {
        "en_US.UTF-8", "en_US.utf8", "UTF-8", "C.UTF-8", "sv_SE.UTF-8", NULL
    };
    for (size_t i = 0; locales[i] != NULL; i++) {
        if (setlocale(LC_CTYPE, locales[i]) != NULL) {
            return;
        }
    }
    (void)setlocale(LC_CTYPE, "");
}

void arena_init(Arena *arena) {
    arena->ptrs = NULL;
    arena->count = 0;
    arena->cap = 0;
}

void arena_free(Arena *arena) {
    for (size_t i = 0; i < arena->count; i++) {
        free(arena->ptrs[i]);
    }
    free(arena->ptrs);
    arena->ptrs = NULL;
    arena->count = 0;
    arena->cap = 0;
}

void *arena_alloc(Arena *arena, size_t size) {
    if (size == 0) {
        size = 1;
    }
    void *ptr = calloc(1, size);
    if (ptr == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    if (arena->count == arena->cap) {
        size_t cap = arena->cap == 0 ? 64 : arena->cap * 2;
        void **next = realloc(arena->ptrs, cap * sizeof(*next));
        if (next == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        arena->ptrs = next;
        arena->cap = cap;
    }
    arena->ptrs[arena->count++] = ptr;
    return ptr;
}

void *arena_memdup(Arena *arena, const void *data, size_t size) {
    void *ptr = arena_alloc(arena, size + 1);
    if (size > 0) {
        memcpy(ptr, data, size);
    }
    ((unsigned char *)ptr)[size] = 0;
    return ptr;
}

char *arena_strndup(Arena *arena, const char *data, size_t len) {
    return (char *)arena_memdup(arena, data, len);
}

Str str_from_bytes(Arena *arena, const char *data, size_t len) {
    Str out;
    out.data = arena_strndup(arena, data, len);
    out.len = len;
    return out;
}

Str str_from_cstr(Arena *arena, const char *data) {
    return str_from_bytes(arena, data, strlen(data));
}

Str str_concat(Arena *arena, Str a, Str b) {
    char *data = arena_alloc(arena, a.len + b.len + 1);
    if (a.len > 0) {
        memcpy(data, a.data, a.len);
    }
    if (b.len > 0) {
        memcpy(data + a.len, b.data, b.len);
    }
    data[a.len + b.len] = '\0';
    Str out = {data, a.len + b.len};
    return out;
}

bool str_eq(Str a, Str b) {
    return a.len == b.len && (a.len == 0 || memcmp(a.data, b.data, a.len) == 0);
}

bool str_eq_cstr(Str a, const char *b) {
    return a.len == strlen(b) && (a.len == 0 || memcmp(a.data, b, a.len) == 0);
}

bool str_has_prefix_cstr(Str a, const char *prefix) {
    size_t n = strlen(prefix);
    return a.len >= n && memcmp(a.data, prefix, n) == 0;
}

void buf_init(Buf *buf) {
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void buf_free(Buf *buf) {
    free(buf->data);
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
}

void buf_clear(Buf *buf) {
    buf->len = 0;
    if (buf->data != NULL) {
        buf->data[0] = '\0';
    }
}

void buf_reserve(Buf *buf, size_t extra) {
    size_t needed = buf->len + extra + 1;
    if (needed <= buf->cap) {
        return;
    }
    size_t cap = buf->cap == 0 ? 64 : buf->cap;
    while (cap < needed) {
        if (cap > SIZE_MAX / 2) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        cap *= 2;
    }
    char *data = realloc(buf->data, cap);
    if (data == NULL) {
        fprintf(stderr, "Flux: slut på minne\n");
        exit(1);
    }
    buf->data = data;
    buf->cap = cap;
}

void buf_append_bytes(Buf *buf, const void *data, size_t len) {
    buf_reserve(buf, len);
    if (len > 0) {
        memcpy(buf->data + buf->len, data, len);
    }
    buf->len += len;
    buf->data[buf->len] = '\0';
}

void buf_append_cstr(Buf *buf, const char *text) {
    buf_append_bytes(buf, text, strlen(text));
}

void buf_append_char(Buf *buf, char ch) {
    buf_reserve(buf, 1);
    buf->data[buf->len++] = ch;
    buf->data[buf->len] = '\0';
}

static int utf8_encode_into(char *dst, uint32_t cp) {
    if (cp <= 0x7F) {
        dst[0] = (char)cp;
        return 1;
    }
    if (cp <= 0x7FF) {
        dst[0] = (char)(0xC0 | (cp >> 6));
        dst[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp <= 0xFFFF) {
        dst[0] = (char)(0xE0 | (cp >> 12));
        dst[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        dst[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    dst[0] = (char)(0xF0 | (cp >> 18));
    dst[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    dst[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    dst[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

void buf_append_cp(Buf *buf, uint32_t cp) {
    char encoded[4];
    int len = utf8_encode_into(encoded, cp);
    buf_append_bytes(buf, encoded, (size_t)len);
}

void buf_printf(Buf *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (n < 0) {
        va_end(ap);
        return;
    }
    buf_reserve(buf, (size_t)n);
    (void)vsnprintf(buf->data + buf->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    buf->len += (size_t)n;
}

char *buf_take(Buf *buf) {
    if (buf->data == NULL) {
        char *empty = calloc(1, 1);
        if (empty == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
        return empty;
    }
    char *data = buf->data;
    buf->data = NULL;
    buf->len = 0;
    buf->cap = 0;
    return data;
}

bool utf8_valid(const char *text, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        unsigned char first = (unsigned char)text[pos];
        if (first == 0) {
            pos++;
            continue;
        }
        int width;
        uint32_t cp;
        if (first < 0x80) {
            width = 1;
            cp = first;
        } else if ((first & 0xE0) == 0xC0) {
            width = 2;
            cp = first & 0x1F;
        } else if ((first & 0xF0) == 0xE0) {
            width = 3;
            cp = first & 0x0F;
        } else if ((first & 0xF8) == 0xF0) {
            width = 4;
            cp = first & 0x07;
        } else {
            return false;
        }
        if (pos + (size_t)width > len) {
            return false;
        }
        for (int i = 1; i < width; i++) {
            unsigned char next = (unsigned char)text[pos + (size_t)i];
            if ((next & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (next & 0x3F);
        }
        if ((width == 2 && cp < 0x80) || (width == 3 && cp < 0x800) ||
            (width == 4 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF)) {
            return false;
        }
        pos += (size_t)width;
    }
    return true;
}

int utf8_next(const char *text, size_t len, size_t *pos, uint32_t *cp) {
    if (*pos >= len) {
        return 0;
    }
    unsigned char first = (unsigned char)text[*pos];
    if (first < 0x80) {
        *cp = first;
        (*pos)++;
        return 1;
    }
    int width;
    uint32_t value;
    if ((first & 0xE0) == 0xC0) {
        width = 2;
        value = first & 0x1F;
    } else if ((first & 0xF0) == 0xE0) {
        width = 3;
        value = first & 0x0F;
    } else if ((first & 0xF8) == 0xF0) {
        width = 4;
        value = first & 0x07;
    } else {
        return 0;
    }
    if (*pos + (size_t)width > len) {
        return 0;
    }
    for (int i = 1; i < width; i++) {
        unsigned char next = (unsigned char)text[*pos + (size_t)i];
        if ((next & 0xC0) != 0x80) {
            return 0;
        }
        value = (value << 6) | (next & 0x3F);
    }
    *cp = value;
    *pos += (size_t)width;
    return width;
}

size_t utf8_prev(const char *text, size_t pos) {
    if (pos == 0) {
        return 0;
    }
    pos--;
    while (pos > 0 && ((unsigned char)text[pos] & 0xC0) == 0x80) {
        pos--;
    }
    return pos;
}

size_t utf8_count(const char *text, size_t len) {
    size_t pos = 0;
    size_t count = 0;
    while (pos < len) {
        size_t before = pos;
        uint32_t cp;
        int n = utf8_next(text, len, &pos, &cp);
        if (n == 0) {
            pos = before + 1;
        }
        count++;
    }
    return count;
}

size_t utf8_count_str(Str text) {
    return utf8_count(text.data, text.len);
}

bool cp_is_alpha(uint32_t cp) {
    if (cp < 0x80) {
        return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
    }
    return iswalpha((wint_t)cp) != 0;
}

bool cp_is_alnum(uint32_t cp) {
    if (cp < 0x80) {
        return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z') ||
               (cp >= '0' && cp <= '9');
    }
    return iswalnum((wint_t)cp) != 0;
}

bool cp_is_space(uint32_t cp) {
    if (cp < 0x80) {
        return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' ||
               cp == '\f' || cp == '\v';
    }
    return iswspace((wint_t)cp) != 0;
}

uint32_t cp_to_upper(uint32_t cp) {
    wint_t value = towupper((wint_t)cp);
    return value == WEOF ? cp : (uint32_t)value;
}

uint32_t cp_to_lower(uint32_t cp) {
    wint_t value = towlower((wint_t)cp);
    return value == WEOF ? cp : (uint32_t)value;
}

static void utf8_map_case(Arena *arena, Str text, Str *out, bool upper) {
    Buf buf;
    buf_init(&buf);
    size_t pos = 0;
    while (pos < text.len) {
        size_t before = pos;
        uint32_t cp = 0;
        int n = utf8_next(text.data, text.len, &pos, &cp);
        if (n == 0) {
            pos = before + 1;
            buf_append_char(&buf, text.data[before]);
            continue;
        }
        uint32_t mapped = upper ? cp_to_upper(cp) : cp_to_lower(cp);
        buf_append_cp(&buf, mapped);
    }
    *out = str_from_bytes(arena, buf.data == NULL ? "" : buf.data, buf.len);
    buf_free(&buf);
}

void utf8_upper(Arena *arena, Str text, Str *out) {
    utf8_map_case(arena, text, out, true);
}

void utf8_lower(Arena *arena, Str text, Str *out) {
    utf8_map_case(arena, text, out, false);
}

void utf8_trim(const char *text, size_t len, size_t *start, size_t *end) {
    size_t s = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t before = pos;
        uint32_t cp = 0;
        int n = utf8_next(text, len, &pos, &cp);
        if (n == 0) {
            pos = before + 1;
            break;
        }
        if (!cp_is_space(cp)) {
            pos = before;
            break;
        }
        s = pos;
    }
    size_t e = len;
    while (e > 0) {
        size_t prev = utf8_prev(text, e);
        size_t p = prev;
        uint32_t cp = 0;
        if (utf8_next(text, len, &p, &cp) == 0 || !cp_is_space(cp)) {
            break;
        }
        e = prev;
    }
    if (e < s) {
        e = s;
    }
    *start = s;
    *end = e;
}

size_t count_lines(const char *text, size_t len) {
    if (len == 0) {
        return 0;
    }
    size_t lines = 0;
    size_t pos = 0;
    while (pos < len) {
        size_t start = pos;
        while (pos < len && text[pos] != '\n') {
            pos++;
        }
        if (pos == len && start == pos) {
            break;
        }
        if (pos < len && text[pos] == '\n') {
            if (pos > start && text[pos - 1] == '\r') {
                /* Flux's line view strips a trailing CR from a line. */
            }
            pos++;
            if (pos == len) {
                lines++;
                break;
            }
            lines++;
        } else {
            lines++;
        }
    }
    return lines;
}

void utf8_take(const char *text, size_t len, size_t nchars, size_t *out_len) {
    size_t pos = 0;
    size_t count = 0;
    while (pos < len && count < nchars) {
        size_t before = pos;
        uint32_t cp = 0;
        if (utf8_next(text, len, &pos, &cp) == 0) {
            pos = before + 1;
        }
        count++;
    }
    *out_len = pos;
}

void utf8_drop_last(const char *text, size_t len, size_t *out_len) {
    *out_len = utf8_prev(text, len);
}

static bool shortest_roundtrip(double value, char *best, size_t best_size) {
    bool found = false;
    for (int precision = 1; precision <= 17; precision++) {
        char candidate[64];
        (void)snprintf(candidate, sizeof(candidate), "%.*g", precision, value);
        char *end = NULL;
        errno = 0;
        double parsed = strtod(candidate, &end);
        if (end != candidate && *end == '\0' && parsed == value) {
            (void)snprintf(best, best_size, "%s", candidate);
            found = true;
            break;
        }
    }
    if (!found) {
        (void)snprintf(best, best_size, "%.17g", value);
    }
    return found;
}

static void expand_decimal(Buf *out, const char *text) {
    bool negative = false;
    const char *p = text;
    if (*p == '-') {
        negative = true;
        p++;
    } else if (*p == '+') {
        p++;
    }
    const char *exponent_marker = strchr(p, 'e');
    if (exponent_marker == NULL) {
        exponent_marker = strchr(p, 'E');
    }
    char mantissa[64];
    size_t mantissa_len = 0;
    int exponent = 0;
    if (exponent_marker != NULL) {
        mantissa_len = (size_t)(exponent_marker - p);
        if (mantissa_len >= sizeof(mantissa)) {
            mantissa_len = sizeof(mantissa) - 1;
        }
        memcpy(mantissa, p, mantissa_len);
        mantissa[mantissa_len] = '\0';
        exponent = atoi(exponent_marker + 1);
    } else {
        (void)snprintf(mantissa, sizeof(mantissa), "%s", p);
        mantissa_len = strlen(mantissa);
    }

    char digits[64];
    size_t digit_count = 0;
    int point_position = -1;
    for (size_t i = 0; i < mantissa_len; i++) {
        char c = mantissa[i];
        if (c == '.') {
            point_position = (int)digit_count;
        } else {
            digits[digit_count++] = c;
        }
    }
    digits[digit_count] = '\0';
    if (point_position < 0) {
        point_position = (int)digit_count;
    }
    point_position += exponent;

    if (negative) {
        buf_append_char(out, '-');
    }
    if (point_position <= 0) {
        buf_append_cstr(out, "0.");
        for (int i = 0; i < -point_position; i++) {
            buf_append_char(out, '0');
        }
        buf_append_cstr(out, digits);
    } else if ((size_t)point_position >= digit_count) {
        buf_append_bytes(out, digits, digit_count);
        for (size_t i = digit_count; i < (size_t)point_position; i++) {
            buf_append_char(out, '0');
        }
    } else {
        buf_append_bytes(out, digits, (size_t)point_position);
        buf_append_char(out, '.');
        buf_append_cstr(out, digits + point_position);
    }
}

void format_number(Buf *out, double value) {
    if (value == 0.0) {
        buf_append_char(out, '0');
        return;
    }
    if (isnan(value)) {
        buf_append_cstr(out, "NaN");
        return;
    }
    if (isinf(value)) {
        buf_append_cstr(out, value < 0 ? "-inf" : "inf");
        return;
    }
    if (isfinite(value) && trunc(value) == value && fabs(value) < 1e15) {
        buf_printf(out, "%lld", (long long)value);
        return;
    }
    char text[64];
    (void)shortest_roundtrip(value, text, sizeof(text));
    /* The C library may emit an exponent. Flux Display uses decimal
     * notation for the values accepted by this language, so expand it. */
    if (strchr(text, 'e') != NULL || strchr(text, 'E') != NULL) {
        expand_decimal(out, text);
    } else {
        buf_append_cstr(out, text);
    }
}

bool set_error_msg(int line, char **message, const char *fmt, ...) {
    (void)line;
    if (*message != NULL) {
        free(*message);
        *message = NULL;
    }
    va_list ap;
    va_start(ap, fmt);
    char *formatted = NULL;
    int n = vasprintf(&formatted, fmt, ap);
    va_end(ap);
    if (n < 0) {
        formatted = strdup("okänt fel");
        if (formatted == NULL) {
            fprintf(stderr, "Flux: slut på minne\n");
            exit(1);
        }
    }
    *message = formatted;
    return false;
}

void clear_error_msg(char **message) {
    free(*message);
    *message = NULL;
}
