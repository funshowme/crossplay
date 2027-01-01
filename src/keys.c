#include "keys.h"
#include "text.h"

#include <limits.h>
#include <string.h>

/* Stop waiting for an endless broken escape sequence. */
enum { MAX_CSI = 256 };

static bool parse_uint(const char **p, const char *end, unsigned *out)
{
    if (*p >= end || **p < '0' || **p > '9') {
        return false;
    }
    unsigned value = 0;
    while (*p < end && **p >= '0' && **p <= '9') {
        unsigned digit = (unsigned)(**p - '0');
        if (value > ((unsigned)INT_MAX - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
        (*p)++;
    }
    *out = value;
    return true;
}

static KeyKind mouse_kind(unsigned button, bool release)
{
    if (release || (button & 32u) != 0 || (button & ~127u) != 0) {
        return KEY_NONE;
    }
    unsigned base = button & ~(4u | 8u | 16u);
    if (base == 0) {
        return KEY_CLICK;
    }
    if (base == 64) {
        return KEY_WHEEL_UP;
    }
    if (base == 65) {
        return KEY_WHEEL_DOWN;
    }
    return KEY_NONE;
}

static void read_sgr_mouse(const char *body, const char *end, char final, Key *key)
{
    const char *p = body + 1;
    unsigned button, x, y;
    if (!parse_uint(&p, end, &button) || p >= end || *p++ != ';'
        || !parse_uint(&p, end, &x) || p >= end || *p++ != ';'
        || !parse_uint(&p, end, &y) || p != end || x == 0 || y == 0) {
        return;
    }
    KeyKind kind = mouse_kind(button, final == 'm');
    if (kind != KEY_NONE) {
        key->kind = kind;
        key->x = (int)(x - 1);
        key->y = (int)(y - 1);
    }
}

static KeyKind letter_key(char final, bool allow_f1)
{
    switch (final) {
    case 'A': return KEY_UP;
    case 'B': return KEY_DOWN;
    case 'C': return KEY_RIGHT;
    case 'D': return KEY_LEFT;
    case 'H': return KEY_HOME;
    case 'F': return KEY_END;
    case 'P': return allow_f1 ? KEY_HELP : KEY_NONE;
    default: return KEY_NONE;
    }
}

static KeyKind tilde_key(unsigned number, bool modified)
{
    switch (number) {
    case 1:
    case 7: return KEY_HOME;
    case 4:
    case 8: return KEY_END;
    case 5: return KEY_PAGE_UP;
    case 6: return KEY_PAGE_DOWN;
    case 3: return modified ? KEY_NONE : KEY_DELETE;
    case 11: return modified ? KEY_NONE : KEY_HELP;
    case 200: return modified ? KEY_NONE : KEY_PASTE;
    case 201: return modified ? KEY_NONE : KEY_PASTE_END;
    default: return KEY_NONE;
    }
}

static void read_csi_body(const char *body, size_t length, char final, Key *key)
{
    const char *end = body + length;
    if (length != 0 && *body == '<' && (final == 'M' || final == 'm')) {
        read_sgr_mouse(body, end, final, key);
        return;
    }
    if (length == 0) {
        key->kind = final == 'Z' ? KEY_BACKTAB : letter_key(final, true);
        return;
    }
    if ((length == 4 && final == 'u'
         && (memcmp(body, "13;2", 4) == 0 || memcmp(body, "13;5", 4) == 0))
        || (length == 7 && final == '~' && memcmp(body, "27;2;13", 7) == 0)) {
        key->kind = KEY_NEW_LINE;
        return;
    }
    const char *p = body;
    unsigned first = 0;
    unsigned mod = 0;
    if (!parse_uint(&p, end, &first)) {
        return;
    }
    bool modified = false;
    if (p < end) {
        if (*p++ != ';' || !parse_uint(&p, end, &mod) || p != end || mod == 0) {
            return;
        }
        modified = true;
    }
    if (final == '~') {
        key->kind = tilde_key(first, modified);
    } else if (modified && first == 1) {
        key->kind = letter_key(final, false);
    }
}

static size_t read_ss3(const char *bytes, size_t count, bool last, Key *key)
{
    size_t end = 2;
    while (end < count && (unsigned char)bytes[end] >= 0x20 && (unsigned char)bytes[end] < 0x40) {
        end++;
    }
    if (end == count) {
        return last || end >= MAX_CSI ? count : 0;
    }
    unsigned char final = (unsigned char)bytes[end];
    if (final < 0x40 || final > 0x7e) {
        return end;
    }
    if (end == 2) {
        key->kind = letter_key((char)final, true);
    } else {
        /* Some terminals send ESC O 1 ; mod <letter> for modified navigation keys. */
        const char *p = bytes + 2;
        const char *stop = bytes + end;
        unsigned first = 0, mod = 0;
        if (parse_uint(&p, stop, &first) && first == 1 && p < stop && *p++ == ';'
            && parse_uint(&p, stop, &mod) && mod != 0 && p == stop) {
            key->kind = letter_key((char)final, false);
        }
    }
    return end + 1;
}

static size_t read_csi(const char *bytes, size_t count, bool last, Key *key)
{
    if (count == 2) {
        return last ? 2 : 0;
    }
    /* Linux console F1..F5: ESC [ [ A .. ESC [ [ E. */
    if (bytes[2] == '[') {
        if (count < 4) {
            return last ? count : 0;
        }
        if (bytes[3] == 'A') {
            key->kind = KEY_HELP;
        }
        return 4;
    }
    /* Legacy X10 mouse: ESC [ M cb cx cy (coordinates are byte - 33). */
    if (bytes[2] == 'M') {
        if (count < 6) {
            return last ? count : 0;
        }
        unsigned cb = (unsigned char)bytes[3];
        unsigned cx = (unsigned char)bytes[4];
        unsigned cy = (unsigned char)bytes[5];
        if (cb >= 32 && cx >= 33 && cy >= 33) {
            KeyKind kind = mouse_kind(cb - 32, false);
            if (kind != KEY_NONE) {
                key->kind = kind;
                key->x = (int)(cx - 33);
                key->y = (int)(cy - 33);
            }
        }
        return 6;
    }
    size_t end = 2;
    while (end < count && (unsigned char)bytes[end] >= 0x20 && (unsigned char)bytes[end] < 0x40) {
        end++;
    }
    if (end == count) {
        return last || end >= MAX_CSI ? count : 0;
    }
    unsigned char final = (unsigned char)bytes[end];
    if (final < 0x40 || final > 0x7e) {
        return end;
    }
    read_csi_body(bytes + 2, end - 2, (char)final, key);
    return end + 1;
}

size_t key_read(const char *bytes, size_t count, bool last, Key *key)
{
    *key = (Key){0};
    if (count == 0) {
        return 0;
    }
    unsigned char byte = (unsigned char)*bytes;
    if (byte == 27) {
        if (count == 1) {
            if (!last) {
                return 0;
            }
            key->kind = KEY_ESCAPE;
            return 1;
        }
        if (bytes[1] == '[') {
            return read_csi(bytes, count, last, key);
        }
        if (bytes[1] == 'O') {
            return read_ss3(bytes, count, last, key);
        }
        if (bytes[1] == '\r' || bytes[1] == '\n') {
            key->kind = KEY_NEW_LINE;
            return 2;
        }
        key->kind = KEY_ESCAPE;
        return 1;
    }
    static const KeyKind control[32] = {
        [1] = KEY_HOME, [3] = KEY_INTERRUPT, [4] = KEY_CLOSE, [5] = KEY_END,
        [6] = KEY_RIGHT, [8] = KEY_BACKSPACE, [9] = KEY_TAB, [10] = KEY_NEW_LINE,
        [11] = KEY_DELETE_AFTER, [12] = KEY_REDRAW, [13] = KEY_ENTER, [14] = KEY_DOWN,
        [16] = KEY_UP, [21] = KEY_DELETE_BEFORE, [23] = KEY_DELETE_WORD
    };
    if (byte < 32) {
        key->kind = control[byte];
        return 1;
    }
    if (byte == 127) {
        key->kind = KEY_BACKSPACE;
        return 1;
    }
    if (byte < 0x80) {
        key->kind = KEY_TEXT;
        key->text = bytes;
        key->length = 1;
        return 1;
    }
    if (byte < 0xc2 || byte > 0xf4) {
        return 1;
    }
    size_t size = byte < 0xe0 ? 2 : byte < 0xf0 ? 3 : 4;
    for (size_t i = 1; i < size && i < count; i++) {
        if (((unsigned char)bytes[i] & 0xc0) != 0x80) {
            return 1;
        }
    }
    if (size > count) {
        return last ? count : 0;
    }
    char letter[5] = {0};
    memcpy(letter, bytes, size);
    Glyph glyph = text_glyph(letter);
    if ((size_t)glyph.bytes == size && glyph.code >= 32 && !(glyph.code >= 127 && glyph.code < 160)) {
        key->kind = KEY_TEXT;
        key->text = bytes;
        key->length = size;
    }
    return (size_t)glyph.bytes;
}
