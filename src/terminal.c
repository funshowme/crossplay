#include "terminal.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

void terminal_print(int stream, const char *format, ...)
{
    va_list arguments;
    Buffer text = {0};
    va_start(arguments, format);
    buffer_arguments(&text, format, arguments);
    va_end(arguments);
    terminal_write(stream, buffer_string(&text), text.size);
    buffer_free(&text);
}

static bool same_word(const char *a, const char *b)
{
    return a != NULL && text_same(a, b, strlen(b) + 1);
}

static bool has_rgb_term(const char *term)
{
    static const char *const names[] = {
        "xterm-kitty", "kitty", "xterm-ghostty", "ghostty",
        "alacritty", "foot", "foot-extra", "wezterm", "contour", "rio"
    };
    if (term == NULL) {
        return false;
    }
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
        if (same_word(term, names[i])) {
            return true;
        }
    }
    size_t length = strlen(term);
    return length > 7 && text_same(term + length - 7, "-direct", 8);
}

Colors terminal_palette(void)
{
    if (!terminal_colors(TO_OUTPUT)) {
        return COLORS_NONE;
    }
    char *term = process_getenv("TERM");
    if (term != NULL && strcmp(term, "dumb") == 0) {
        free(term);
        return COLORS_NONE;
    }
    char *colorterm = process_getenv("COLORTERM");
    char *wt = process_getenv("WT_SESSION");
    Colors colors = COLORS_256;
    if (wt != NULL || same_word(colorterm, "truecolor") || same_word(colorterm, "24bit")
        || has_rgb_term(term)) {
        colors = COLORS_RGB;
    }
    free(wt);
    free(colorterm);
    free(term);
    return colors;
}

void terminal_base64(Buffer *out, const char *data, size_t length)
{
    static const char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const unsigned char *bytes = (const unsigned char *)data;
    for (size_t i = 0; i < length; i += 3) {
        unsigned a = bytes[i];
        unsigned b = i + 1 < length ? bytes[i + 1] : 0;
        unsigned c = i + 2 < length ? bytes[i + 2] : 0;
        unsigned triple = (a << 16) | (b << 8) | c;
        char part[4] = {
            table[(triple >> 18) & 63],
            table[(triple >> 12) & 63],
            i + 1 < length ? table[(triple >> 6) & 63] : '=',
            i + 2 < length ? table[triple & 63] : '='
        };
        buffer_add(out, part, 4);
    }
}
