#ifndef CROSSPLAY_DRAW_H
#define CROSSPLAY_DRAW_H

#include "screen.h"

/* Small things that look the same wherever they are in the window. */

/* What happens when something in the chat is clicked. */
enum {
    DO_MEMBER,                          /* and the number of the member: write to them */
    DO_ADD = DO_MEMBER + 8,
    DO_NAME,                            /* change the name of the human */
    DO_HELP,
    DO_NEXT,                            /* write to the next one */
    DO_MENTION,
    DO_MENU,
    DO_STOP,
    DO_UP,                              /* look at what was said before */
    DO_END,                             /* back to the end of the conversation */
    DO_CLOSE,
    DO_ITEM                             /* and the number of a line that can be chosen */
};

/* A key and what it does, for the line that explains the keys. */
typedef struct {
    const char *key;
    const char *use;
    int what;           /* clicking on it does the same, or -1 */
} KeyHint;

/* Draws text that is cut with "…" when it needs more columns. Returns the column after it. */
int draw_fit(Screen *screen, int x, int y, int columns, const char *text, int look);
/* Draws a button and returns the column after it. "what" is for screen_zone. */
int draw_button(Screen *screen, int x, int y, const char *label, int look, bool picked, int what);
/* Explains the keys between two columns. What does not fit any more is left out. */
void draw_keys(Screen *screen, int x, int y, int end, const KeyHint *hints, size_t count);
/* Darkens what was drawn so far and puts an empty frame with a title over it. */
void draw_popup(Screen *screen, Area area, const char *title);
/* A sign that something is going on. It looks different for every step. */
const char *draw_busy(unsigned step);
/* One piece of a line from top to bottom. */
const char *draw_bar(void);

/* Adds a path that fits into so many columns. The home folder becomes "~", and when there is
   not enough room the start is left out, because the end says more. */
void draw_path(Buffer *out, const char *path, int columns);
/* "12 秒" or "3 分 05 秒" */
void draw_duration(Buffer *out, uint64_t milliseconds);

#endif
