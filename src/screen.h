#ifndef CROSSPLAY_SCREEN_H
#define CROSSPLAY_SCREEN_H

#include "buffer.h"
#include "terminal.h"

#include <stdint.h>

/* The window as a grid of characters. For every change the program draws the whole picture
   again, and only the characters that became different are sent to the terminal. The first
   column and the first row are 0. */

/* What a color is used for. The colors themselves are in screen.c. The look of a text is one of
   them, and the last two can be added to it. */
enum {
    COLOR_BASE,         /* behind the chat */
    COLOR_SIDE,         /* behind the column on the left and everything that pops up */
    COLOR_RAISED,       /* behind the words of the human and behind buttons */
    COLOR_PICKED,       /* behind the chosen line. Like RAISED, but it also shows without colors */
    COLOR_LINE,
    COLOR_TEXT,
    COLOR_SOFT,
    COLOR_DIM,
    COLOR_ACCENT,
    COLOR_WARN,
    COLOR_BAD,
    COLOR_CODE,
    COLOR_MEMBER,       /* the first of eight, one for every member */
    COLOR_COUNT = COLOR_MEMBER + 8,
    LOOK_BOLD = 64,
    LOOK_UNDER = 128
};

typedef struct {
    int x;
    int y;
    int width;
    int height;
} Area;

/* One place in the grid. Only screen.c knows what is in it. */
typedef struct ScreenCell ScreenCell;

/* A part of the window that can be clicked, and the number of what it does. */
typedef struct {
    Area area;
    int what;
} Zone;

enum { MAX_ZONES = 128 };

typedef struct {
    int width;
    int height;
    Colors colors;
    ScreenCell *cells;  /* the picture that is being drawn */
    ScreenCell *sent;   /* what the terminal shows, if "known" is true */
    bool known;
    Area clip;          /* nothing is drawn outside of it */
    int caret_x;        /* -1 hides the caret */
    int caret_y;
    int sent_x;         /* where the terminal has the caret */
    int sent_y;
    Zone zones[MAX_ZONES];
    size_t zone_count;
} Screen;

void screen_start(Screen *screen, Colors colors);
void screen_free(Screen *screen);

/* Begins a new picture of this size: empty, without a caret and without zones. */
void screen_clear(Screen *screen, int width, int height);
/* Draws only inside of this part from now on. Returns the part that was used before. */
Area screen_clip(Screen *screen, Area area);
/* Puts text on top of what is there and keeps the color behind it. Returns the column after
   the text, also when a part of it is outside. Control characters never get into the grid. */
int screen_text(Screen *screen, int x, int y, const char *text, int look);
int screen_part(Screen *screen, int x, int y, const char *text, size_t length, int look);
/* The same for a text that ends before this column. */
void screen_right(Screen *screen, int end, int y, const char *text, int look);
/* Removes everything in this part and gives it another color. */
void screen_fill(Screen *screen, Area area, int back);
/* Draws a frame along the edge of this part. */
void screen_box(Screen *screen, Area area, int color);
/* Makes everything darker that was drawn so far. Nothing of it can be clicked any more, and it
   has no caret. */
void screen_fade(Screen *screen);
void screen_caret(Screen *screen, int x, int y);

/* The part that is inside of the clip can be clicked from now on. */
void screen_zone(Screen *screen, Area area, int what);
/* What was drawn last at this place, or -1. */
int screen_touched(const Screen *screen, int x, int y);

/* Adds the codes that turn what the terminal shows into the picture. Adds nothing at all when
   it looks like that already. */
void screen_send(Screen *screen, Buffer *out);
/* The terminal may show something else now, so the next time everything is sent. */
void screen_forget(Screen *screen);

#endif
