#include "text.h"

#include <string.h>

typedef struct {
    uint32_t first;
    uint32_t last;
} Range;

/* From the Unicode East Asian Width table, rounded to simple blocks. */
static const Range wide[] = {
    {0x1100, 0x115f}, {0x231a, 0x231b}, {0x2329, 0x232a}, {0x23e9, 0x23ec},
    {0x23f0, 0x23f0}, {0x23f3, 0x23f3}, {0x25fd, 0x25fe}, {0x2614, 0x2615},
    {0x2648, 0x2653}, {0x267f, 0x267f}, {0x2693, 0x2693}, {0x26a1, 0x26a1},
    {0x26aa, 0x26ab}, {0x26bd, 0x26be}, {0x26c4, 0x26c5}, {0x26ce, 0x26ce},
    {0x26d4, 0x26d4}, {0x26ea, 0x26ea}, {0x26f2, 0x26f3}, {0x26f5, 0x26f5},
    {0x26fa, 0x26fa}, {0x26fd, 0x26fd}, {0x2705, 0x2705}, {0x270a, 0x270b},
    {0x2728, 0x2728}, {0x274c, 0x274c}, {0x274e, 0x274e}, {0x2753, 0x2755},
    {0x2757, 0x2757}, {0x2795, 0x2797}, {0x27b0, 0x27b0}, {0x27bf, 0x27bf},
    {0x2b1b, 0x2b1c}, {0x2b50, 0x2b50}, {0x2b55, 0x2b55}, {0x2e80, 0x303e},
    {0x3041, 0xa4cf}, {0xa960, 0xa97f}, {0xac00, 0xd7a3}, {0xf900, 0xfaff},
    {0xfe10, 0xfe19}, {0xfe30, 0xfe6f}, {0xff01, 0xff60}, {0xffe0, 0xffe6},
    {0x16fe0, 0x18cff}, {0x1aff0, 0x1b2ff}, {0x1f004, 0x1f004}, {0x1f0cf, 0x1f0cf},
    {0x1f18e, 0x1f18e}, {0x1f191, 0x1f19a}, {0x1f200, 0x1f320}, {0x1f32d, 0x1f335},
    {0x1f337, 0x1f37c}, {0x1f37e, 0x1f393}, {0x1f3a0, 0x1f3ca}, {0x1f3cf, 0x1f3d3},
    {0x1f3e0, 0x1f3f0}, {0x1f3f4, 0x1f3f4}, {0x1f3f8, 0x1f43e}, {0x1f440, 0x1f440},
    {0x1f442, 0x1f4fc}, {0x1f4ff, 0x1f53d}, {0x1f54b, 0x1f54e}, {0x1f550, 0x1f567},
    {0x1f57a, 0x1f57a}, {0x1f595, 0x1f596}, {0x1f5a4, 0x1f5a4}, {0x1f5fb, 0x1f64f},
    {0x1f680, 0x1f6c5}, {0x1f6cc, 0x1f6cc}, {0x1f6d0, 0x1f6d2}, {0x1f6d5, 0x1f6d7},
    {0x1f6dc, 0x1f6df}, {0x1f6eb, 0x1f6ec}, {0x1f6f4, 0x1f6fc}, {0x1f7e0, 0x1f7eb},
    {0x1f7f0, 0x1f7f0}, {0x1f90c, 0x1f93a}, {0x1f93c, 0x1f945}, {0x1f947, 0x1f9ff},
    {0x1fa70, 0x1faff}, {0x20000, 0x3fffd}
};

/* Symbols that are two columns wide in some Chinese fonts and one column anywhere else. */
static const Range symbols[] = {
    {0xa7, 0xa8}, {0xb0, 0xb1}, {0xb7, 0xb7}, {0xd7, 0xd7}, {0xf7, 0xf7}, {0x391, 0x3c9},
    {0x401, 0x451}, {0x2010, 0x2027}, {0x2030, 0x203e}, {0x20ac, 0x20ac}, {0x2103, 0x2126},
    {0x2160, 0x2199}, {0x21d2, 0x21d4}, {0x2200, 0x22bf}, {0x2312, 0x2312}, {0x2460, 0x25ef},
    {0x2605, 0x266f}
};
static bool symbols_are_wide;

static const Range joining[] = {
    {0x300, 0x36f}, {0x483, 0x489}, {0x591, 0x5bd}, {0x610, 0x61a}, {0x64b, 0x65f},
    {0xe31, 0xe31}, {0xe34, 0xe3a}, {0xe47, 0xe4e}, {0x1ab0, 0x1aff}, {0x1dc0, 0x1dff},
    {0x20d0, 0x20ff}, {0xfe20, 0xfe2f}
};

/* Empty letters, marks for the direction, parts of emoji, and letters that only an AI can read. */
static const Range hidden[] = {
    {0xad, 0xad}, {0x34f, 0x34f}, {0x61c, 0x61c}, {0x115f, 0x1160}, {0x180b, 0x180f},
    {0x200b, 0x200f}, {0x2028, 0x202e}, {0x2060, 0x206f}, {0x3164, 0x3164}, {0xfe00, 0xfe0f},
    {0xfeff, 0xfeff}, {0xffa0, 0xffa0}, {0xfff9, 0xfffb}, {0x1f3fb, 0x1f3ff}, {0xe0000, 0xe0fff}
};

static bool in_ranges(uint32_t code, const Range *ranges, size_t count)
{
    for (size_t i = 0; i < count && ranges[i].first <= code; i++) {
        if (code <= ranges[i].last) {
            return true;
        }
    }
    return false;
}

void text_wide_symbols(bool are_wide)
{
    symbols_are_wide = are_wide;
}

bool text_hidden(uint32_t code)
{
    return in_ranges(code, hidden, sizeof(hidden) / sizeof(*hidden));
}

static Glyph make_glyph(uint32_t code, int bytes)
{
    int width = 1;
    if (in_ranges(code, joining, sizeof(joining) / sizeof(*joining)) || text_hidden(code)) {
        width = 0;
    } else if (in_ranges(code, wide, sizeof(wide) / sizeof(*wide))
               || (symbols_are_wide
                   && in_ranges(code, symbols, sizeof(symbols) / sizeof(*symbols)))) {
        width = 2;
    }
    return (Glyph){code, bytes, width};
}

Glyph text_glyph(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;
    const Glyph broken = {0xfffd, 1, 1};
    if (*p < 0x80) {
        return (Glyph){*p, 1, 1};
    }
    int bytes = *p >= 0xf0 ? 4 : *p >= 0xe0 ? 3 : 2;
    if (*p < 0xc2 || *p > 0xf4) {
        return broken;
    }
    uint32_t code = *p & (0x7fu >> bytes);
    for (int i = 1; i < bytes; i++) {
        if ((p[i] & 0xc0) != 0x80) {
            return broken;
        }
        code = code << 6 | (p[i] & 0x3f);
    }
    if ((bytes == 3 && code < 0x800) || (bytes == 4 && code < 0x10000)
        || (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff) {
        return broken;
    }
    return make_glyph(code, bytes);
}

int text_width(const char *text, size_t length)
{
    int width = 0;
    for (size_t i = 0; i < length;) {
        Glyph glyph = text_glyph(text + i);
        width += glyph.width;
        i += (size_t)glyph.bytes;
    }
    return width;
}

/* Returns the length of the terminal command that starts with ESC. */
static size_t escape_length(const char *text, size_t length)
{
    if (length < 2) {
        return length;
    }
    size_t i = 2;
    if (text[1] == '[') {
        /* ESC [ parameters letter */
        while (i < length && (unsigned char)text[i] >= 0x20 && (unsigned char)text[i] < 0x40) {
            i++;
        }
        return i < length ? i + 1 : length;
    }
    if (text[1] == ']' || text[1] == 'P' || text[1] == '_' || text[1] == '^') {
        /* ESC ] text, ended by BEL or by ESC \ */
        while (i < length && text[i] != '\a' && text[i] != '\x1b') {
            i++;
        }
        return i < length && text[i] == '\a' ? i + 1
            : i + 1 < length && text[i + 1] == '\\' ? i + 2 : i;
    }
    return i;
}

void text_clean(Buffer *out, const char *text, size_t length)
{
    for (size_t i = 0; i < length;) {
        if (text[i] == '\x1b') {
            i += escape_length(text + i, length - i);
            continue;
        }
        if (text[i] == '\r') {
            /* A line that ends with CR LF, or is written over and over like a progress bar. */
            if (i + 1 >= length || text[i + 1] != '\n') {
                buffer_text(out, "\n");
            }
            i++;
            continue;
        }
        Glyph glyph = text_glyph(text + i);
        uint32_t code = glyph.code;
        if (i + (size_t)glyph.bytes > length) {
            break;
        }
        bool control = (code < 32 && code != '\n' && code != '\t') || (code >= 127 && code < 160);
        /* Direction marks can make text look different from what it really is. */
        bool direction = (code >= 0x200e && code <= 0x200f) || (code >= 0x202a && code <= 0x202e)
            || (code >= 0x2066 && code <= 0x2069);
        if (code == 0xfffd) {
            buffer_text(out, "\xef\xbf\xbd");
        } else if (!control && !direction) {
            buffer_add(out, text + i, (size_t)glyph.bytes);
        }
        i += (size_t)glyph.bytes;
    }
}

static bool is_space(uint32_t code)
{
    return code == ' ' || code == '\t' || code == '\r' || code == '\n';
}

/* Whether text still needs more than "columns" after white space is collapsed. */
static bool exceeds_width(const char *text, size_t length, int columns)
{
    int used = 0;
    bool space = false;
    for (size_t i = 0; i < length;) {
        Glyph glyph = text_glyph(text + i);
        if (is_space(glyph.code)) {
            space = true;
            i++;
            continue;
        }
        int width = glyph.width + (space ? 1 : 0);
        if (width > columns - used) {
            return true;
        }
        used += width;
        space = false;
        i += (size_t)glyph.bytes;
    }
    return false;
}

void text_fit(Buffer *out, const char *text, int columns)
{
    size_t length = strlen(text);
    text = text_trim(text, &length);
    bool cut = exceeds_width(text, length, columns);
    int limit = cut ? columns - text_width("…", strlen("…")) : columns;
    int used = 0;
    bool space = false;
    for (size_t i = 0; i < length;) {
        Glyph glyph = text_glyph(text + i);
        if (is_space(glyph.code)) {
            space = true;
            i++;
            continue;
        }
        int width = glyph.width + (space ? 1 : 0);
        if (width > limit - used) {
            buffer_text(out, "…");
            return;
        }
        if (space) {
            buffer_text(out, " ");
        }
        buffer_add(out, text + i, (size_t)glyph.bytes);
        used += width;
        space = false;
        i += (size_t)glyph.bytes;
    }
}

static bool is_latin(uint32_t code)
{
    return (code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z')
        || (code >= 'a' && code <= 'z');
}

static bool is_chinese(uint32_t code)
{
    return code >= 0x3400 && code <= 0x9fff;
}

void text_space(Buffer *out, const char *text)
{
    uint32_t before = ' ';
    while (*text != '\0') {
        Glyph glyph = text_glyph(text);
        if ((is_chinese(before) && is_latin(glyph.code))
            || (is_latin(before) && is_chinese(glyph.code))) {
            buffer_text(out, " ");
        }
        buffer_add(out, text, (size_t)glyph.bytes);
        before = glyph.code;
        text += glyph.bytes;
    }
}

const char *text_trim(const char *text, size_t *length)
{
    while (*length != 0 && strchr(" \t\r\n", *text) != NULL) {
        text++;
        --*length;
    }
    while (*length != 0 && strchr(" \t\r\n", text[*length - 1]) != NULL) {
        --*length;
    }
    return text;
}

bool text_fence(Fence *fence, const char *line, const char *end)
{
    const char *p = line;
    /* Any number of spaces, because a block can be part of a list. */
    while (p < end && *p == ' ') {
        p++;
    }
    if (p == end || (*p != '`' && *p != '~')) {
        return false;
    }
    char mark = *p;
    size_t length = 0;
    while (p < end && *p == mark) {
        length++;
        p++;
    }
    if (fence->mark == 0) {
        if (length < 3 || (mark == '`' && memchr(p, '`', (size_t)(end - p)) != NULL)) {
            return false;
        }
        *fence = (Fence){mark, length};
    } else {
        if (mark != fence->mark || length < fence->length) {
            return false;
        }
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) {
            p++;
        }
        if (p != end) {
            return false;
        }
        *fence = (Fence){0};
    }
    return true;
}

size_t text_code(const char *text, const char *end, size_t *ticks)
{
    size_t count = 0;
    while (text + count < end && text[count] == '`') {
        count++;
    }
    *ticks = count;
    if (count == 0) {
        return 0;
    }
    for (const char *p = text + count; p < end;) {
        if (*p != '`') {
            p++;
            continue;
        }
        size_t close = 0;
        while (p + close < end && p[close] == '`') {
            close++;
        }
        if (close == count) {
            return (size_t)(p + close - text);
        }
        p += close;
    }
    return 0;
}

bool text_is_letter(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool text_same(const char *a, const char *b, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        char x = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] + 32) : a[i];
        char y = b[i] >= 'A' && b[i] <= 'Z' ? (char)(b[i] + 32) : b[i];
        if (x != y || x == '\0') {
            return x == y;
        }
    }
    return true;
}

static bool is_one_of(uint32_t code, const char *characters)
{
    while (*characters != '\0') {
        Glyph glyph = text_glyph(characters);
        if (glyph.code == code) {
            return true;
        }
        characters += glyph.bytes;
    }
    return false;
}

bool text_can_break(Glyph before, Glyph after)
{
    /* Chinese punctuation never starts a line, and an opening bracket never ends one. */
    if (after.width == 0 || is_one_of(after.code, "、。，．：；？！）］｝〕〉》」』】〗”’…—～％.,:;?!)]}%")
        || is_one_of(before.code, "（［｛〔〈《「『【〖“‘([{")) {
        return false;
    }
    if (after.code == ' ') {
        return false;
    }
    return before.code == ' ' || before.width == 2 || after.width == 2
        || is_one_of(before.code, "/-");
}
