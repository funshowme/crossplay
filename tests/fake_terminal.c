/* A small terminal for tests. It reads the bytes the user would have received, without
   knowing anything about the picture the program meant to draw. */

#include "fake_terminal.h"
#include "text.h"

#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FakeCell {
    char text[32];
    int width;
    FakeLook look;
};

static const FakeLook plain = {.fg = -1, .bg = -1};

static void problem(FakeTerminal *t, const char *format, ...)
{
    if (t->problems++ == 0) {
        va_list arguments;
        va_start(arguments, format);
        vsnprintf(t->problem, sizeof(t->problem), format, arguments);
        va_end(arguments);
    }
}

static FakeCell blank(FakeLook look)
{
    return (FakeCell){" ", 1, look};
}

static size_t row_start(const FakeTerminal *t, int y)
{
    return (size_t)y * (size_t)t->width;
}

static FakeCell *resized(FakeTerminal *t, FakeCell *old, int width, int height)
{
    FakeCell *cells = must_realloc(NULL, (size_t)width * (size_t)height * sizeof(*cells));
    for (int y = 0; y < height; y++) {
        FakeCell *row = cells + (size_t)y * (size_t)width;
        int keep = 0;
        if (old != NULL && y < t->height) {
            keep = t->width < width ? t->width : width;
            memcpy(row, old + row_start(t, y), (size_t)keep * sizeof(*row));
            if (row[keep - 1].width == 2) {
                keep--;         /* the right half is gone */
            }
        }
        for (int x = keep; x < width; x++) {
            row[x] = blank(plain);
        }
    }
    free(old);
    return cells;
}

void fake_resize(FakeTerminal *t, int width, int height)
{
    if (width < 1 || height < 1 || (size_t)width > SIZE_MAX / sizeof(FakeCell) / (size_t)height) {
        problem(t, "Invalid terminal size %d x %d", width, height);
        return;
    }
    if (t->width == width && t->height == height) {
        return;
    }
    t->cells = resized(t, t->cells, width, height);
    if (t->alternate) {
        t->main_cells = resized(t, t->main_cells, width, height);
        t->saved_x = t->saved_x < width ? t->saved_x : width - 1;
        t->saved_y = t->saved_y < height ? t->saved_y : height - 1;
        t->saved_edge = false;
    }
    t->width = width;
    t->height = height;
    t->cursor_x = t->cursor_x < width ? t->cursor_x : width - 1;
    t->cursor_y = t->cursor_y < height ? t->cursor_y : height - 1;
    t->at_edge = false;
}

void fake_start(FakeTerminal *t, int width, int height)
{
    *t = (FakeTerminal){.cursor_shown = true, .wraps = true, .look = plain};
    fake_resize(t, width, height);
}

void fake_free(FakeTerminal *t)
{
    free(t->cells);
    free(t->main_cells);
    buffer_free(&t->pending);
    buffer_free(&t->clipboard);
    *t = (FakeTerminal){0};
}

static void switch_screen(FakeTerminal *t, bool alternate)
{
    if (t->alternate == alternate) {
        return;
    }
    if (alternate) {
        t->main_cells = t->cells;
        t->saved_x = t->cursor_x;
        t->saved_y = t->cursor_y;
        t->saved_edge = t->at_edge;
        t->saved_look = t->look;
        t->cells = resized(t, NULL, t->width, t->height);
        t->cursor_x = t->cursor_y = 0;
        t->at_edge = false;
    } else {
        free(t->cells);
        t->cells = t->main_cells;
        t->main_cells = NULL;
        t->cursor_x = t->saved_x;
        t->cursor_y = t->saved_y;
        t->at_edge = t->saved_edge;
        t->look = t->saved_look;
    }
    t->alternate = alternate;
}

void fake_row(const FakeTerminal *t, int y, Buffer *out)
{
    if (y < 0 || y >= t->height) {
        return;
    }
    const FakeCell *row = t->cells + row_start(t, y);
    int end = t->width;
    while (end > 0 && strcmp(row[end - 1].text, " ") == 0) {
        end--;
    }
    for (int x = 0; x < end; x++) {
        if (row[x].width > 0) {
            buffer_text(out, row[x].text);
        }
    }
}

void fake_text(const FakeTerminal *t, Buffer *out)
{
    for (int y = 0; y < t->height; y++) {
        fake_row(t, y, out);
        buffer_text(out, "\n");
    }
}

static bool find_in_row(const FakeTerminal *t, const char *text, int y, int *x)
{
    Buffer row = {0};
    fake_row(t, y, &row);
    const char *start = buffer_string(&row);
    const char *found = strstr(start, text);
    if (found != NULL && x != NULL) {
        *x = text_width(start, (size_t)(found - start));
    }
    buffer_free(&row);
    return found != NULL;
}

bool fake_find(const FakeTerminal *t, const char *text, int *x, int *y)
{
    for (int i = 0; i < t->height; i++) {
        if (find_in_row(t, text, i, x)) {
            if (y != NULL) {
                *y = i;
            }
            return true;
        }
    }
    return false;
}

int fake_button(const FakeTerminal *t, const Screen *screen, const char *text)
{
    for (int y = 0; y < t->height; y++) {
        int x = 0;
        if (find_in_row(t, text, y, &x) && screen_touched(screen, x, y) >= 0) {
            return screen_touched(screen, x, y);
        }
    }
    return -1;
}

static bool shows(const FakeTerminal *t, int x, int y, const char *text)
{
    return strcmp(t->cells[row_start(t, y) + (size_t)x].text, text) == 0;
}

bool fake_box(const FakeTerminal *t, int *left, int *top, int *right, int *bottom)
{
    int x = 0;
    int y = 0;
    if (!fake_find(t, "╭", left, top) || !fake_find(t, "╮", right, &y) || y != *top
        || !fake_find(t, "╰", &x, bottom) || x != *left
        || !fake_find(t, "╯", &x, &y) || x != *right || y != *bottom) {
        return false;
    }
    for (y = 0; y < t->height; y++) {
        for (x = 0; x < t->width; x++) {
            const char *expected = NULL;
            if (x < *left || x > *right || y < *top || y > *bottom) {
                expected = " ";
            } else if (y > *top && y < *bottom && (x == *left || x == *right)) {
                expected = "│";
            } else if (y == *bottom && x > *left && x < *right) {
                expected = "─";
            }
            if (expected != NULL && !shows(t, x, y, expected)) {
                return false;
            }
        }
    }
    /* The title is in the line at the top. */
    return shows(t, *left + 1, *top, "─") && shows(t, *right - 1, *top, "─");
}

FakeLook fake_look(const FakeTerminal *t, int x, int y)
{
    return x >= 0 && x < t->width && y >= 0 && y < t->height
        ? t->cells[row_start(t, y) + (size_t)x].look : plain;
}

static void move_cursor(FakeTerminal *t, int64_t x, int64_t y)
{
    if (x < 0 || y < 0 || x >= t->width || y >= t->height) {
        problem(t, "Cursor outside %d x %d at (%lld, %lld)", t->width, t->height,
                (long long)x, (long long)y);
        return;
    }
    t->cursor_x = (int)x;
    t->cursor_y = (int)y;
    t->at_edge = false;
}

static void new_line(FakeTerminal *t)
{
    t->at_edge = false;
    t->cursor_x = 0;
    if (t->cursor_y + 1 < t->height) {
        t->cursor_y++;
        return;
    }
    size_t size = row_start(t, t->height - 1);
    memmove(t->cells, t->cells + t->width, size * sizeof(*t->cells));
    for (int x = 0; x < t->width; x++) {
        t->cells[size + (size_t)x] = blank(t->look);
    }
    t->scrolls++;
}

/* Overwriting either half removes the whole character. */
static void erase_at(FakeCell *cell, FakeLook look)
{
    if (cell->width == 0) {
        cell[-1] = blank(cell[-1].look);
    } else if (cell->width == 2) {
        cell[1] = blank(cell[1].look);
    }
    *cell = blank(look);
}

/* Real terminals do not agree about these, and some of them hide or move other characters. */
static bool hidden(uint32_t code)
{
    return (code >= 0x200b && code <= 0x200f) || (code >= 0x202a && code <= 0x202e)
        || (code >= 0x2060 && code <= 0x206f) || (code >= 0xfe00 && code <= 0xfe0f)
        || (code >= 0xe0000 && code <= 0xe0fff);
}

static void put(FakeTerminal *t, const char *text, Glyph glyph)
{
    if (glyph.width == 0) {
        int x = t->cursor_x - !t->at_edge;
        if (x < 0) {
            problem(t, "A mark without a character on row %d", t->cursor_y);
            return;
        }
        FakeCell *cell = t->cells + row_start(t, t->cursor_y) + x;
        if (cell->width == 0) {
            cell--;
        }
        size_t used = strlen(cell->text);
        if (used + (size_t)glyph.bytes >= sizeof(cell->text)) {
            problem(t, "Too many marks at (%d, %d)", x, t->cursor_y);
            return;
        }
        memcpy(cell->text + used, text, (size_t)glyph.bytes);
        cell->text[used + (size_t)glyph.bytes] = '\0';
        return;
    }
    /* A full row wraps only when the next printable character arrives. */
    if (t->at_edge && t->wraps) {
        new_line(t);
    }
    if (glyph.width > t->width - t->cursor_x) {
        problem(t, "Wide character cut at (%d, %d)", t->cursor_x, t->cursor_y);
        return;
    }
    FakeCell *cell = t->cells + row_start(t, t->cursor_y) + t->cursor_x;
    erase_at(cell, t->look);
    if (glyph.width == 2) {
        erase_at(cell + 1, t->look);
        cell[1] = (FakeCell){.look = t->look};
    }
    cell->width = glyph.width;
    memcpy(cell->text, text, (size_t)glyph.bytes);
    cell->text[glyph.bytes] = '\0';
    t->painted += (size_t)glyph.width;
    t->cursor_x += glyph.width;
    t->at_edge = t->cursor_x == t->width;
    if (t->at_edge) {
        t->cursor_x--;
    }
}

static void set_mode(FakeTerminal *t, int number, bool on)
{
    switch (number) {
    case 7:
        t->wraps = on;
        t->at_edge = false;
        break;
    case 25:
        t->cursor_shown = on;
        break;
    case 1000:
    case 1002:
    case 1003:
        t->mouse = on;
        break;
    case 1006:
        t->sgr_mouse = on;
        break;
    case 1049:
        switch_screen(t, on);
        break;
    case 2004:
        t->paste = on;
        break;
    case 2026:
        t->syncing = on;
        break;
    default:
        problem(t, "Unknown terminal mode %d", number);
        break;
    }
}

static bool set_look(FakeLook *look, const int *args, int count)
{
    if (count == 0) {
        *look = plain;
    }
    for (int i = 0; i < count; i++) {
        int code = args[i];
        if (code == 0) {
            *look = plain;
        } else if (code == 1) {
            look->bold = true;
        } else if (code == 2) {
            look->dim = true;
        } else if (code == 22) {
            look->bold = look->dim = false;
        } else if (code == 4 || code == 24) {
            look->under = code == 4;
        } else if (code == 7 || code == 27) {
            look->reverse = code == 7;
        } else if (code == 38 || code == 48) {
            int color;
            bool rgb = i + 1 < count && args[i + 1] == 2;
            if (rgb && i + 4 < count && args[i + 2] <= 255 && args[i + 3] <= 255
                && args[i + 4] <= 255) {
                color = args[i + 2] * 65536 + args[i + 3] * 256 + args[i + 4];
                i += 4;
            } else if (i + 2 < count && args[i + 1] == 5 && args[i + 2] <= 255) {
                color = args[i + 2];
                i += 2;
            } else {
                return false;
            }
            if (code == 38) {
                look->fg = color;
                look->fg_rgb = rgb;
            } else {
                look->bg = color;
                look->bg_rgb = rgb;
            }
        } else if ((code >= 30 && code <= 37) || (code >= 90 && code <= 97) || code == 39) {
            look->fg = code == 39 ? -1 : code < 90 ? code - 30 : code - 90 + 8;
            look->fg_rgb = false;
        } else if ((code >= 40 && code <= 47) || (code >= 100 && code <= 107) || code == 49) {
            look->bg = code == 49 ? -1 : code < 100 ? code - 40 : code - 100 + 8;
            look->bg_rgb = false;
        } else {
            return false;
        }
    }
    return true;
}

/* The part between ESC [ and the final letter. */
static bool csi(FakeTerminal *t, const char *text, size_t length, char letter)
{
    int args[24] = {0};
    bool mode = length != 0 && *text == '?';
    size_t i = mode ? 1 : 0;
    int count = i < length ? 1 : 0;
    for (; i < length; i++) {
        if (text[i] == ';') {
            if (++count > (int)(sizeof(args) / sizeof(*args))) {
                return false;
            }
        } else if (text[i] >= '0' && text[i] <= '9') {
            int digit = text[i] - '0';
            int *value = &args[count - 1];
            if (*value > (INT_MAX - digit) / 10) {
                return false;
            }
            *value = *value * 10 + digit;
        } else {
            return false;
        }
    }
    if (mode) {
        if (count == 0 || (letter != 'h' && letter != 'l')) {
            return false;
        }
        for (int j = 0; j < count; j++) {
            set_mode(t, args[j], letter == 'h');
        }
        return true;
    }
    if (letter == 'm') {
        return set_look(&t->look, args, count);
    }
    if ((letter == 'H' || letter == 'f') && count <= 2) {
        move_cursor(t, args[1] == 0 ? 0 : args[1] - 1, args[0] == 0 ? 0 : args[0] - 1);
        return true;
    }
    if (count > 1) {
        return false;
    }
    int64_t n = args[0] == 0 ? 1 : args[0];
    if (letter == 'A' || letter == 'B') {
        move_cursor(t, t->cursor_x, t->cursor_y + (letter == 'A' ? -n : n));
    } else if (letter == 'C' || letter == 'D') {
        move_cursor(t, t->cursor_x + (letter == 'D' ? -n : n), t->cursor_y);
    } else if (letter == 'G') {
        move_cursor(t, n - 1, t->cursor_y);
    } else if ((letter == 'J' || letter == 'K') && args[0] <= 2) {
        size_t row = row_start(t, t->cursor_y);
        size_t at = row + (size_t)t->cursor_x;
        size_t first = letter == 'J' ? 0 : row;
        size_t end = row_start(t, letter == 'J' ? t->height : t->cursor_y + 1);
        for (size_t k = args[0] == 0 ? at : first; k < (args[0] == 1 ? at + 1 : end); k++) {
            erase_at(t->cells + k, t->look);
        }
        t->at_edge = false;
    } else {
        return false;
    }
    return true;
}

static int digit64(char c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    return c == '+' ? 62 : c == '/' ? 63 : -1;
}

static bool decode(Buffer *out, const char *text, size_t length)
{
    if (length % 4 != 0) {
        return false;
    }
    for (size_t i = 0; i < length; i += 4) {
        bool last = i + 4 == length;
        bool third = !last || text[i + 2] != '=';
        bool fourth = !last || text[i + 3] != '=';
        int a = digit64(text[i]);
        int b = digit64(text[i + 1]);
        int c = third ? digit64(text[i + 2]) : 0;
        int d = fourth ? digit64(text[i + 3]) : 0;
        if (a < 0 || b < 0 || c < 0 || d < 0 || (!third && (fourth || b % 16 != 0))
            || (!fourth && c % 4 != 0)) {
            return false;
        }
        unsigned char bytes[] = {(unsigned char)(a * 4 + b / 16),
                                 (unsigned char)(b * 16 + c / 4), (unsigned char)(c * 64 + d)};
        buffer_add(out, (const char *)bytes, fourth ? 3 : third ? 2 : 1);
    }
    return true;
}

static void osc(FakeTerminal *t, const char *text, size_t length)
{
    size_t start = length >= 5 && memcmp(text, "52;c;", 5) == 0 ? 5
        : length >= 4 && memcmp(text, "52;;", 4) == 0 ? 4 : 0;
    Buffer decoded = {0};
    if (start == 0) {
        problem(t, "Unknown OSC");
    } else if (!decode(&decoded, text + start, length - start)) {
        buffer_free(&decoded);
        problem(t, "Invalid base64 in OSC 52");
    } else {
        buffer_free(&t->clipboard);
        t->clipboard = decoded;
    }
}

/* Zero means the program has sent only the beginning of the code. Do not read a long
   clipboard message from the start again each time a few more bytes arrive. */
static size_t escape(FakeTerminal *t, const char *text, size_t length, size_t previous)
{
    if (length < 2) {
        return 0;
    }
    size_t i = previous > 3 ? previous - 1 : 2;
    if (text[1] == '[') {
        for (; i < length; i++) {
            unsigned char c = (unsigned char)text[i];
            if (c < 0x20 || c > 0x7e) {
                problem(t, "Bad byte in CSI: %u", (unsigned)c);
                return i + 1;
            }
            if (c >= 0x40) {
                if (!csi(t, text + 2, i - 2, text[i])) {
                    problem(t, "Unknown or invalid CSI %.*s", (int)(i > 80 ? 79 : i - 1), text + 2);
                }
                return i + 1;
            }
        }
        return 0;
    }
    if (text[1] == ']') {
        for (; i < length; i++) {
            if (text[i] == '\a') {
                osc(t, text + 2, i - 2);
                return i + 1;
            }
            if (text[i] == '\x1b') {
                if (i + 1 == length) {
                    return 0;
                }
                if (text[i + 1] != '\\') {
                    problem(t, "Bad end of OSC");
                } else {
                    osc(t, text + 2, i - 2);
                }
                return i + 2;
            }
        }
        return 0;
    }
    problem(t, "Unknown ESC followed by byte %u", (unsigned)(unsigned char)text[1]);
    return 2;
}

void fake_write(FakeTerminal *t, const char *bytes, size_t length)
{
    t->bytes += length;
    if (length == 0 || t->cells == NULL) {
        return;
    }
    Buffer *input = &t->pending;
    size_t previous = input->size;
    buffer_add(input, bytes, length);
    size_t used = 0;
    while (used < input->size) {
        const char *text = input->data + used;
        size_t left = input->size - used;
        unsigned char c = (unsigned char)*text;
        if (c == 27) {
            size_t size = escape(t, text, left, used == 0 ? previous : 0);
            if (size == 0) {
                break;
            }
            used += size;
        } else if (c < 32 || c == 127) {
            if (c == '\r') {
                move_cursor(t, 0, t->cursor_y);
            } else if (c == '\n') {
                new_line(t);
            } else if (c != '\a') {
                problem(t, "Unexpected control byte %u", (unsigned)c);
            }
            used++;
        } else {
            size_t size = c < 0xc2 || c > 0xf4 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
            if (left < size) {
                /* Only wait if these bytes could still belong to one character. */
                size_t i = 1;
                while (i < left && (text[i] & 0xc0) == 0x80) {
                    i++;
                }
                if (i == left) {
                    break;
                }
            }
            Glyph glyph = text_glyph(text);
            if (glyph.code == 0xfffd && glyph.bytes == 1) {
                problem(t, "Bad UTF-8 starting with byte %u", (unsigned)c);
            } else if ((glyph.code >= 128 && glyph.code < 160) || hidden(glyph.code)) {
                problem(t, "Unexpected control U+%04x", (unsigned)glyph.code);
            } else {
                put(t, text, glyph);
            }
            used += (size_t)glyph.bytes;
        }
    }
    if (used != 0) {
        input->size -= used;
        memmove(input->data, input->data + used, input->size + 1);
    }
}

bool fake_has_chinese(const FakeTerminal *t)
{
    Buffer text = {0};
    bool found = false;
    fake_text(t, &text);
    for (size_t i = 0; i < text.size && !found;) {
        Glyph glyph = text_glyph(text.data + i);
        found = (glyph.code >= 0x3000 && glyph.code <= 0x9fff)
            || (glyph.code >= 0xff00 && glyph.code <= 0xffef);
        i += (size_t)glyph.bytes;
    }
    buffer_free(&text);
    return found;
}
