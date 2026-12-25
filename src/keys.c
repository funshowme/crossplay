#include "keys.h"
#include "text.h"

#include <string.h>

/* What comes after ESC [ for the keys that matter here. */
static const struct {
    const char *code;
    KeyKind kind;
} codes[] = {
    {"A", KEY_UP}, {"B", KEY_DOWN}, {"C", KEY_RIGHT}, {"D", KEY_LEFT},
    {"H", KEY_HOME}, {"F", KEY_END}, {"1~", KEY_HOME}, {"4~", KEY_END},
    {"7~", KEY_HOME}, {"8~", KEY_END}, {"3~", KEY_DELETE},
    {"200~", KEY_PASTE}, {"201~", KEY_PASTE_END},
    {"13;2u", KEY_NEW_LINE}, {"13;5u", KEY_NEW_LINE}, {"27;2;13~", KEY_NEW_LINE}
};

static size_t read_code(const char *bytes, size_t count, bool last, Key *key)
{
    /* ESC [ parameters letter, or ESC O letter */
    size_t end = 2;
    while (end < count && (unsigned char)bytes[end] >= 0x20 && (unsigned char)bytes[end] < 0x40) {
        end++;
    }
    if (end == count) {
        return last ? count : 0;
    }
    size_t length = end - 1;
    for (size_t i = 0; i < sizeof(codes) / sizeof(*codes); i++) {
        if (strlen(codes[i].code) == length && memcmp(bytes + 2, codes[i].code, length) == 0) {
            key->kind = codes[i].kind;
        }
    }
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
            key->kind = KEY_ESCAPE;
            return last ? 1 : 0;
        }
        if (bytes[1] == '[' || bytes[1] == 'O') {
            if (count == 2 && !last) {
                return 0;
            }
            return read_code(bytes, count, last, key);
        }
        if (bytes[1] == '\r' || bytes[1] == '\n') {
            key->kind = KEY_NEW_LINE;
            return 2;
        }
        key->kind = KEY_ESCAPE;
        return 1;
    }
    static const KeyKind control[32] = {
        [1] = KEY_HOME, [2] = KEY_LEFT, [3] = KEY_INTERRUPT, [4] = KEY_CLOSE, [5] = KEY_END,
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
    size_t size = byte < 0x80 ? 1 : byte < 0xe0 ? 2 : byte < 0xf0 ? 3 : 4;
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
