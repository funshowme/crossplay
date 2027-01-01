#include "draw.h"
#include "home.h"
#include "lang.h"
#include "text.h"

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

/* The length of the home folder at the start of a path, or 0. */
static size_t home_length(const char *path)
{
    char *home = home_folder();
    size_t length = home == NULL ? 0 : strlen(home);
    while (length != 0 && strchr("/\\", home[length - 1]) != NULL) {
        length--;
    }
    bool inside = length != 0 && strncmp(path, home, length) == 0
        && strchr("/\\", path[length]) != NULL;
    free(home);
    return inside ? length : 0;
}

void draw_path(Buffer *out, const char *path, int columns)
{
    Buffer whole = {0};
    size_t home = home_length(path);
    buffer_format(&whole, "%s%s", home != 0 ? "~" : "", path + home);
    const char *text = whole.data;
    if (width_of(text) > columns) {
        int room = columns - width_of("…");
        while (*text != '\0' && width_of(text) > room) {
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
