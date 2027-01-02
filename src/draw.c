#include "draw.h"
#include "home.h"
#include "lang.h"
#include "text.h"
#include "view.h"

#include <stdlib.h>
#include <string.h>

static int width_of(const char *text)
{
    return text_width(text, strlen(text));
}

int draw_fit(Screen *screen, int x, int y, int columns, const char *text, int look)
{
    if (columns <= 0) {
        return x;
    }
    Buffer line = {0};
    text_fit(&line, text, columns);
    x = screen_text(screen, x, y, buffer_string(&line), look);
    buffer_free(&line);
    return x;
}

int draw_words(Screen *screen, int x, int y, int columns, const char *text, int look)
{
    Buffer spaced = {0};
    text_space(&spaced, text);
    int rows = view_draw_text(screen, x, y, columns, buffer_string(&spaced), look);
    buffer_free(&spaced);
    return rows;
}

int draw_paragraphs(Screen *screen, int x, int y, int columns, int most, const Paragraph *texts,
                    size_t count)
{
    int rows = 0;
    for (size_t i = 0; i < count; i++) {
        if (*texts[i].text == '\0') {
            continue;
        }
        int needed = draw_words(NULL, 0, 0, columns, texts[i].text, texts[i].look);
        if (rows == 0 || rows + needed <= most) {
            draw_words(screen, x, y + rows, columns, texts[i].text, texts[i].look);
            rows += needed;
        }
    }
    return rows;
}

int draw_button(Screen *screen, int x, int y, const char *label, int look, bool picked, int what)
{
    Area area = {x, y, width_of(label) + 4, 1};
    screen_fill(screen, area, picked ? COLOR_ACCENT : COLOR_RAISED);
    if (screen->colors == COLORS_NONE && !picked) {
        /* Nothing else shows that this is a button. */
        screen_text(screen, x, y, "[", look);
        screen_text(screen, x + area.width - 1, y, "]", look);
    }
    screen_text(screen, x + 2, y, label, picked ? COLOR_BASE | LOOK_BOLD : look);
    screen_zone(screen, area, what);
    return x + area.width;
}

static void draw_choice(Screen *screen, int x, int y, int width, const char *label, bool picked,
                        int what)
{
    Area area = {x, y, width, 1};
    if (picked) {
        screen_fill(screen, area, COLOR_ACCENT);
    }
    draw_fit(screen, x + 1, y, width - 2, label, picked ? COLOR_BASE | LOOK_BOLD : COLOR_SOFT);
    screen_zone(screen, area, what);
}

void draw_choices(Screen *screen, int x, int y, int end, const char *const *labels, size_t count,
                  size_t picked, int what)
{
    int needed = 0;
    for (size_t i = 0; i < count; i++) {
        needed += width_of(labels[i]) + 2;
    }
    if (needed + (int)count - 1 <= end - x) {
        for (size_t i = 0; i < count; i++) {
            int width = width_of(labels[i]) + 2;
            draw_choice(screen, x, y, width, labels[i], i == picked, what + (int)i);
            x += width + 1;
        }
        return;
    }
    int width = width_of(labels[picked]) + 2;
    width = width < end - x - 4 ? width : end - x - 4;
    bool none = picked == count;
    if (picked != 0) {
        draw_choice(screen, x, y, 3, "<", false, what + (none ? 0 : (int)picked - 1));
    }
    draw_choice(screen, x + 2, y, width, labels[picked], !none, what + (int)picked);
    if (none || picked + 1 < count) {
        draw_choice(screen, x + 1 + width, y, 3, ">", false, what + (int)(none ? count - 1 : picked + 1));
    }
}

void draw_keys(Screen *screen, int x, int y, int end, const KeyHint *hints, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        int width = width_of(hints[i].key) + 1 + width_of(hints[i].use);
        if (x + width > end) {
            return;
        }
        int after = screen_text(screen, x, y, hints[i].key, COLOR_SOFT | LOOK_BOLD);
        screen_text(screen, after + 1, y, hints[i].use, COLOR_DIM);
        if (hints[i].what >= 0) {
            screen_zone(screen, (Area){x, y, width, 1}, hints[i].what);
        }
        x += width + 3;
    }
}

void draw_popup(Screen *screen, Area area, const char *title)
{
    screen_fade(screen);
    screen_fill(screen, area, COLOR_SIDE);
    screen_box(screen, area, COLOR_ACCENT);
    Buffer text = {0};
    buffer_text(&text, " ");
    text_fit(&text, title, area.width - 6);
    buffer_text(&text, " ");
    screen_text(screen, area.x + 2, area.y, text.data, COLOR_TEXT | LOOK_BOLD);
    buffer_free(&text);
}

const char *draw_busy(unsigned step)
{
    static const char *const dots[] = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
    static const char *const lines[] = {"|", "/", "-", "\\"};
    /* Old Windows consoles do not have the dots in their font. */
    return width_of("─") == 1 ? dots[step % 10] : lines[step % 4];
}

const char *draw_bar(void)
{
    return width_of("│") == 1 ? "│" : "|";
}

const char *draw_dot(void)
{
    return width_of("●") == 1 ? "●" : "*";
}

/* Whether the path starts with this. Windows has two kinds of slashes, and does not care about
   capital letters. */
static bool path_starts(const char *path, const char *start, size_t length)
{
#ifdef _WIN32
    for (size_t i = 0; i < length; i++) {
        bool slash = strchr("/\\", start[i]) != NULL;
        if (path[i] == '\0' || (slash ? strchr("/\\", path[i]) == NULL
                                : !text_same(path + i, start + i, 1))) {
            return false;
        }
    }
    return true;
#else
    return strncmp(path, start, length) == 0;
#endif
}

/* The length of the home folder at the start of a path, or 0. */
static size_t home_length(const char *path)
{
    char *home = home_folder();
    size_t length = home == NULL ? 0 : strlen(home);
    while (length != 0 && strchr("/\\", home[length - 1]) != NULL) {
        length--;
    }
    bool inside = length != 0 && path_starts(path, home, length)
        && strchr("/\\", path[length]) != NULL;
    free(home);
    return inside ? length : 0;
}

void draw_path(Buffer *out, const char *path, int columns)
{
    if (columns <= 0) {
        return;
    }
    Buffer whole = {0};
    size_t home = home_length(path);
    buffer_format(&whole, "%s%s", home != 0 ? "~" : "", path + home);
    const char *text = whole.data;
    if (width_of(text) > columns) {
        int room = columns - width_of("…");
        /* A mark that belongs to a letter before it goes with that letter. */
        while (*text != '\0' && (width_of(text) > room || text_glyph(text).width == 0)) {
            text += text_glyph(text).bytes;
        }
        buffer_text(out, "…");
    }
    buffer_text(out, text);
    buffer_free(&whole);
}

void draw_duration(Buffer *out, uint64_t milliseconds)
{
    unsigned seconds = (unsigned)(milliseconds / 1000);
    if (seconds < 60) {
        buffer_format(out, T("%u 秒", "%u s"), seconds);
    } else {
        buffer_format(out, T("%u 分 %02u 秒", "%u min %02u s"), seconds / 60, seconds % 60);
    }
}
