#include "screen.h"
#include "text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* A wide character owns the place to its right too. That place has width 0. */
struct ScreenCell {
    char text[12];          /* one character and the marks that join it */
    uint8_t width;
    uint8_t color;
    uint8_t back;
    uint8_t flags;
};

static ScreenCell space(int back)
{
    /* An empty place looks like a space, but has no letter for a mark to join. */
    int color = back < COLOR_COUNT ? COLOR_TEXT : COLOR_TEXT + COLOR_COUNT;
    return (ScreenCell){.width = 1, .color = (uint8_t)color, .back = (uint8_t)back};
}

static ScreenCell *row_of(const Screen *screen, int y)
{
    return screen->cells + (size_t)y * (size_t)screen->width;
}

void screen_start(Screen *screen, Colors colors)
{
    *screen = (Screen){.colors = colors, .caret_x = -1, .caret_y = -1};
}

void screen_free(Screen *screen)
{
    free(screen->cells);
    free(screen->sent);
    *screen = (Screen){0};
}

void screen_forget(Screen *screen)
{
    screen->known = false;
}

void screen_clear(Screen *screen, int width, int height)
{
    if (width < 1 || height < 1 || (size_t)width > SIZE_MAX / sizeof(ScreenCell) / (size_t)height) {
        width = height = 0;
    }
    size_t count = (size_t)width * (size_t)height;
    if (width != screen->width || height != screen->height) {
        screen->cells = must_realloc(screen->cells, count * sizeof(ScreenCell));
        screen->sent = must_realloc(screen->sent, count * sizeof(ScreenCell));
        screen->width = width;
        screen->height = height;
        screen_forget(screen);
    }
    for (size_t i = 0; i < count; i++) {
        screen->cells[i] = space(COLOR_BASE);
    }
    screen->clip = (Area){0, 0, width, height};
    screen->caret_x = screen->caret_y = -1;
    screen->zone_count = 0;
}

/* The clip is always inside the window. The other rectangle can be anywhere. */
static Area inside(Area area, Area clip)
{
    int x = area.x < clip.x ? clip.x : area.x;
    int y = area.y < clip.y ? clip.y : area.y;
    int right = clip.x + clip.width;
    int bottom = clip.y + clip.height;
    int64_t end_x = (int64_t)area.x + area.width;
    int64_t end_y = (int64_t)area.y + area.height;
    if (x >= right || y >= bottom || end_x <= x || end_y <= y) {
        return (Area){0};
    }
    right = end_x < right ? (int)end_x : right;
    bottom = end_y < bottom ? (int)end_y : bottom;
    return (Area){x, y, right - x, bottom - y};
}

static bool contains(Area area, int x, int y)
{
    return x >= area.x && y >= area.y && x < area.x + area.width && y < area.y + area.height;
}

Area screen_clip(Screen *screen, Area area)
{
    Area before = screen->clip;
    screen->clip = inside(area, (Area){0, 0, screen->width, screen->height});
    return before;
}

/* Before writing over half a character, turn the other half into a space. This is the only
   thing that can change a place just outside the clip. */
static void separate(ScreenCell *row, int first, int end, int width)
{
    if (first > 0 && row[first].width == 0) {
        row[first - 1] = space(row[first - 1].back);
    }
    if (end < width && row[end].width == 0) {
        row[end] = space(row[end].back);
    }
}

void screen_fill(Screen *screen, Area area, int back)
{
    area = inside(area, screen->clip);
    ScreenCell empty = space(back >= 0 && back < COLOR_COUNT ? back : COLOR_BASE);
    int end = area.x + area.width;
    for (int y = area.y; y < area.y + area.height; y++) {
        ScreenCell *row = row_of(screen, y);
        separate(row, area.x, end, screen->width);
        for (int x = area.x; x < end; x++) {
            row[x] = empty;
        }
    }
}

/* A part of a string need not end with NUL. Do not read past its last byte even when the
   last character is broken. */
static Glyph read_glyph(const char *text, size_t left)
{
    if (left >= 4 || (unsigned char)*text < 128) {
        return text_glyph(text);
    }
    char last[4] = {0};
    memcpy(last, text, left);
    return text_glyph(last);
}

/* Keep the same column count even on terminals that join emoji or choose another symbol
   when they see a variation selector. Direction marks can also hide the real order of words. */
static bool invisible(uint32_t code)
{
    return code == 0x61c || (code >= 0x180b && code <= 0x180f)
        || (code >= 0x200b && code <= 0x200f) || (code >= 0x202a && code <= 0x202e)
        || (code >= 0x2060 && code <= 0x206f) || (code >= 0xfe00 && code <= 0xfe0f)
        || code == 0xfeff || (code >= 0x1f3fb && code <= 0x1f3ff)
        || (code >= 0xe0100 && code <= 0xe01ef);
}

static void join_mark(ScreenCell *row, int x, int left, const char *text, size_t length)
{
    int at = x - 1;
    if (row[at].width == 0) {
        at--;
    }
    if (at >= left && row[at].width == x - at && row[at].text[0] != '\0') {
        ScreenCell *cell = &row[at];
        size_t used = strlen(cell->text);
        if (used + length < sizeof(cell->text)) {
            memcpy(cell->text + used, text, length);
            cell->text[used + length] = '\0';
        }
    }
}

int screen_part(Screen *screen, int x, int y, const char *text, size_t length, int look)
{
    Area clip = screen->clip;
    int right = clip.x + clip.width;
    ScreenCell *row = y >= clip.y && y < clip.y + clip.height ? row_of(screen, y) : NULL;
    int color = look & ~(LOOK_BOLD | LOOK_UNDER);
    if (color < 0 || color >= COLOR_COUNT) {
        color = COLOR_TEXT;
    }
    for (size_t i = 0; i < length;) {
        const char *part = text + i;
        Glyph glyph = read_glyph(part, length - i);
        i += (size_t)glyph.bytes;
        uint32_t code = glyph.code;
        if (code == '\n' || code == '\t') {
            part = " ";
        } else if (code < 32 || (code >= 127 && code < 160) || invisible(code)) {
            continue;
        } else if (code == 0xfffd) {
            part = "\xef\xbf\xbd";
            glyph.bytes = 3;
        }
        if (glyph.width == 0) {
            if (row != NULL && x > clip.x && x <= right) {
                join_mark(row, x, clip.x, part, (size_t)glyph.bytes);
            }
            continue;
        }
        int end = x > INT_MAX - glyph.width ? INT_MAX : x + glyph.width;
        if (row != NULL && end > clip.x && x < right) {
            int first = x < clip.x ? clip.x : x;
            int last = end > right ? right : end;
            separate(row, first, last, screen->width);
            if (last - first < glyph.width) {
                row[first] = space(row[first].back);
            } else {
                ScreenCell cell = {.width = (uint8_t)glyph.width, .back = row[x].back,
                                   .color = (uint8_t)color,
                                   .flags = (uint8_t)(look & (LOOK_BOLD | LOOK_UNDER))};
                memcpy(cell.text, part, (size_t)glyph.bytes);
                row[x] = cell;
                if (glyph.width == 2) {
                    row[x + 1] = (ScreenCell){.color = cell.color, .back = cell.back};
                }
            }
        }
        x = end;
    }
    return x;
}

int screen_text(Screen *screen, int x, int y, const char *text, int look)
{
    return screen_part(screen, x, y, text, strlen(text), look);
}

void screen_right(Screen *screen, int end, int y, const char *text, int look)
{
    /* Measure with the same rules for controls and broken characters as when drawing. */
    int width = screen_text(screen, 0, -1, text, look);
    if (end > screen->clip.x) {
        screen_text(screen, end - width, y, text, look);
    }
}

void screen_box(Screen *screen, Area area, int color)
{
    if (area.width < 2 || area.height < 2) {
        return;
    }
    bool plain = text_width("─", strlen("─")) != 1;
    Area part = inside(area, screen->clip);
    int64_t right = (int64_t)area.x + area.width - 1;
    int64_t bottom = (int64_t)area.y + area.height - 1;
    for (int y = part.y; y < part.y + part.height; y++) {
        bool top = y == area.y;
        if (top || y == bottom) {
            for (int x = part.x; x < part.x + part.width; x++) {
                const char *line = plain ? "-" : "─";
                if (x == area.x) {
                    line = plain ? "+" : top ? "╭" : "╰";
                } else if (x == right) {
                    line = plain ? "+" : top ? "╮" : "╯";
                }
                screen_text(screen, x, y, line, color);
            }
        } else {
            screen_text(screen, area.x, y, plain ? "|" : "│", color);
            if (right < screen->width) {
                screen_text(screen, (int)right, y, plain ? "|" : "│", color);
            }
        }
    }
}

void screen_caret(Screen *screen, int x, int y)
{
    bool shown = contains(screen->clip, x, y);
    screen->caret_x = shown ? x : -1;
    screen->caret_y = shown ? y : -1;
}

void screen_zone(Screen *screen, Area area, int what)
{
    area = inside(area, screen->clip);
    if (area.width != 0 && screen->zone_count < MAX_ZONES) {
        screen->zones[screen->zone_count++] = (Zone){area, what};
    }
}

int screen_touched(const Screen *screen, int x, int y)
{
    for (size_t i = screen->zone_count; i-- > 0;) {
        if (contains(screen->zones[i].area, x, y)) {
            return screen->zones[i].what;
        }
    }
    return -1;
}

/* The second half of the palette is for the picture behind a dialog. */
void screen_fade(Screen *screen)
{
    size_t count = (size_t)screen->width * (size_t)screen->height;
    for (size_t i = 0; i < count; i++) {
        ScreenCell *cell = &screen->cells[i];
        if (cell->color < COLOR_COUNT) {
            cell->color += COLOR_COUNT;
        }
        if (cell->back < COLOR_COUNT) {
            cell->back += COLOR_COUNT;
        }
    }
    screen->zone_count = 0;
    screen_caret(screen, -1, -1);
}

static const int palette[COLOR_COUNT] = {
    [COLOR_BASE] = 0x1e1e2e, [COLOR_SIDE] = 0x181825, [COLOR_RAISED] = 0x313244,
    [COLOR_PICKED] = 0x313244, [COLOR_LINE] = 0x585b70, [COLOR_TEXT] = 0xcdd6f4,
    [COLOR_SOFT] = 0xa6adc8, [COLOR_DIM] = 0x8a90aa, [COLOR_ACCENT] = 0xb4befe,
    [COLOR_WARN] = 0xf9e2af, [COLOR_BAD] = 0xf38ba8, [COLOR_CODE] = 0x89dceb,
    [COLOR_MEMBER] = 0x89b4fa, 0xfab387, 0xa6e3a1, 0xf5c2e7, 0x94e2d5, 0xf9e2af, 0xcba6f7, 0xeba0ac
};

static int rgb(int color)
{
    int value = palette[color % COLOR_COUNT];
    if (color < COLOR_COUNT) {
        return value;
    }
    /* Keep 45 percent of the color and mix it with the dark background. */
    int mixed = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        int part = (value >> shift) & 255;
        int dark = (0x11111b >> shift) & 255;
        mixed |= ((part * 45 + dark * 55 + 50) / 100) << shift;
    }
    return mixed;
}

/* The first 16 colors depend on the terminal theme. The rest are a cube of six levels
   per channel followed by 24 shades of gray. */
static int closest(int value)
{
    static const int levels[] = {0, 95, 135, 175, 215, 255};
    int best = 0;
    int distance = INT_MAX;
    for (int i = 16; i < 256; i++) {
        int gray = 8 + (i - 232) * 10;
        int r = (value >> 16) - (i < 232 ? levels[(i - 16) / 36] : gray);
        int g = ((value >> 8) & 255) - (i < 232 ? levels[(i - 16) / 6 % 6] : gray);
        int b = (value & 255) - (i < 232 ? levels[(i - 16) % 6] : gray);
        int difference = r * r + g * g + b * b;
        if (difference < distance) {
            best = i;
            distance = difference;
        }
    }
    return best;
}

static int indexed(int color)
{
    static int numbers[COLOR_COUNT * 2];
    if (numbers[color] == 0) {
        numbers[color] = closest(rgb(color));
    }
    return numbers[color];
}

enum { FAINT = 1, REVERSE = 2 };

typedef struct {
    int front;
    int back;
    int flags;
} Style;

static Style style_of(const ScreenCell *cell, Colors colors)
{
    if (colors == COLORS_RGB) {
        return (Style){rgb(cell->color), rgb(cell->back), cell->flags};
    }
    if (colors == COLORS_256) {
        return (Style){indexed(cell->color), indexed(cell->back), cell->flags};
    }
    int front = cell->color % COLOR_COUNT;
    int back = cell->back % COLOR_COUNT;
    int flags = cell->flags;
    if (front == COLOR_DIM || front == COLOR_LINE || cell->color >= COLOR_COUNT) {
        flags |= FAINT;
    }
    if (front == COLOR_ACCENT || front == COLOR_WARN || front == COLOR_BAD) {
        flags |= LOOK_BOLD;
    }
    if (back == COLOR_PICKED || back == COLOR_ACCENT) {
        flags |= REVERSE;
    }
    return (Style){0, 0, flags};
}

static bool same_style(Style a, Style b)
{
    return a.front == b.front && a.back == b.back && a.flags == b.flags;
}

static void set_style(Buffer *out, Style style, Colors colors)
{
    buffer_text(out, "\x1b[0");
    if (style.flags & LOOK_BOLD) {
        buffer_text(out, ";1");
    }
    if (style.flags & FAINT) {
        buffer_text(out, ";2");
    }
    if (style.flags & LOOK_UNDER) {
        buffer_text(out, ";4");
    }
    if (style.flags & REVERSE) {
        buffer_text(out, ";7");
    }
    if (colors == COLORS_RGB) {
        buffer_format(out, ";38;2;%d;%d;%d;48;2;%d;%d;%d",
                      style.front >> 16, (style.front >> 8) & 255, style.front & 255,
                      style.back >> 16, (style.back >> 8) & 255, style.back & 255);
    } else if (colors == COLORS_256) {
        buffer_format(out, ";38;5;%d;48;5;%d", style.front, style.back);
    }
    buffer_text(out, "m");
}

/* After a symbol or emoji, terminals disagree on where the next character will go. */
static bool known_width(const char *text)
{
    Glyph glyph = text_glyph(text);
    uint32_t c = glyph.code;
    return text[glyph.bytes] == '\0' && (c < 128 || (c >= 0x2500 && c <= 0x257f)
        || (c >= 0x3000 && c <= 0x9fff) || (c >= 0xac00 && c <= 0xd7a3)
        || (c >= 0xf900 && c <= 0xfaff) || (c >= 0x20000 && c <= 0x3fffd));
}

static void move_to(Buffer *out, int x, int y)
{
    buffer_format(out, "\x1b[%d;%dH", y + 1, x + 1);
}

static const char *letter(const ScreenCell *cell)
{
    return cell->text[0] == '\0' ? " " : cell->text;
}

void screen_send(Screen *screen, Buffer *out)
{
    if (screen->width == 0 || screen->height == 0) {
        return;
    }
    bool drawing = false;
    Style last = {0};
    for (int y = 0; y < screen->height; y++) {
        int next = -1;
        const ScreenCell *row = row_of(screen, y);
        const ScreenCell *sent = screen->sent + (size_t)y * (size_t)screen->width;
        for (int x = 0; x < screen->width; x++) {
            const ScreenCell *cell = &row[x];
            if (cell->width == 0 || (screen->known && memcmp(cell, &sent[x], sizeof(*cell)) == 0)) {
                continue;
            }
            /* Different colors can look exactly alike on a terminal with a smaller palette. */
            Style style = style_of(cell, screen->colors);
            const char *text = letter(cell);
            if (screen->known && cell->width == sent[x].width
                && strcmp(text, letter(&sent[x])) == 0
                && same_style(style, style_of(&sent[x], screen->colors))) {
                continue;
            }
            if (!drawing) {
                buffer_text(out, "\x1b[?2026h\x1b[?25l");
            }
            if (x != next) {
                move_to(out, x, y);
            }
            if (!drawing || !same_style(style, last)) {
                set_style(out, style, screen->colors);
                last = style;
            }
            drawing = true;
            buffer_text(out, text);
            next = known_width(text) ? x + cell->width : -1;
        }
    }

    /* Always move explicitly after the last cell. Even with wrapping on, the next character
       must never scroll the bottom row away. A caret move by itself needs no repaint. */
    if (drawing) {
        size_t count = (size_t)screen->width * (size_t)screen->height;
        memcpy(screen->sent, screen->cells, count * sizeof(ScreenCell));
        buffer_text(out, "\x1b[0m");
    }
    if (screen->caret_x >= 0) {
        if (drawing || screen->caret_x != screen->sent_x || screen->caret_y != screen->sent_y) {
            move_to(out, screen->caret_x, screen->caret_y);
        }
        if (drawing || screen->sent_x < 0) {
            buffer_text(out, "\x1b[?25h");
        }
    } else if (drawing || screen->sent_x >= 0) {
        if (!drawing) {
            buffer_text(out, "\x1b[?25l");
        }
        move_to(out, 0, 0);
    }
    if (drawing) {
        buffer_text(out, "\x1b[?2026l");
    }
    screen->sent_x = screen->caret_x;
    screen->sent_y = screen->caret_y;
    screen->known = true;
}
