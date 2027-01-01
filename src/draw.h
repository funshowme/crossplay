#ifndef CROSSPLAY_DRAW_H
#define CROSSPLAY_DRAW_H

#include "screen.h"

/* Small things that look the same wherever they are in the window. */

/* What happens when something in the chat is clicked. */
enum {
    DO_MEMBER,                          /* and the number of the member: write to them */
    DO_ADD = DO_MEMBER + 8,
    DO_EDIT,                            /* change the one who gets the message */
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
/* Draws a text that may need several rows, and returns how many. With NULL as the screen it
   only counts them. Names and numbers get some room between Chinese characters. */
int draw_words(Screen *screen, int x, int y, int columns, const char *text, int look);

typedef struct {
    const char *text;
    int look;
} Paragraph;

/* Draws them below each other like draw_words. After the first one, it leaves out what would
   need more than "most" rows, so that nothing ends in the middle of a sentence. */
int draw_paragraphs(Screen *screen, int x, int y, int columns, int most, const Paragraph *texts,
                    size_t count);
/* Draws a button and returns the column after it. "what" is for screen_zone. */
int draw_button(Screen *screen, int x, int y, const char *label, int look, bool picked, int what);
/* Draws several values next to each other. The picked one stands out. When they do not fit before
   "end", only that one is there, between two arrows. "what" is the zone of the first one. When
   "picked" is the count, none of them is, and one more label says why. */
void draw_choices(Screen *screen, int x, int y, int end, const char *const *labels, size_t count,
                  size_t picked, int what);
/* Explains the keys between two columns. What does not fit any more is left out. */
void draw_keys(Screen *screen, int x, int y, int end, const KeyHint *hints, size_t count);
/* Darkens what was drawn so far and puts an empty frame with a title over it. */
void draw_popup(Screen *screen, Area area, const char *title);
/* A sign that something is going on. It looks different for every step. */
const char *draw_busy(unsigned step);
/* One piece of a line from top to bottom. */
const char *draw_bar(void);
/* The sign in front of somebody. It is always one column wide. */
const char *draw_dot(void);

/* Adds a path that fits into so many columns. The home folder becomes "~", and when there is
   not enough room the start is left out, because the end says more. */
void draw_path(Buffer *out, const char *path, int columns);
/* "12 秒" or "3 分 05 秒" */
void draw_duration(Buffer *out, uint64_t milliseconds);

#endif
