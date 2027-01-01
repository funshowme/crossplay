#ifndef CROSSPLAY_FAKE_TERMINAL_H
#define CROSSPLAY_FAKE_TERMINAL_H

#include "buffer.h"
#include "screen.h"

/* -1 means the default color. Otherwise a color is a palette number, or 0xRRGGBB when
   the corresponding rgb flag is set. Reverse is kept separate from the two colors. */
typedef struct {
    int fg;
    int bg;
    bool bold;
    bool dim;
    bool reverse;
    bool under;
    bool fg_rgb;
    bool bg_rgb;
} FakeLook;

typedef struct FakeCell FakeCell;

typedef struct {
    int width;
    int height;
    int cursor_x;
    int cursor_y;
    bool cursor_shown;
    bool alternate;
    bool wraps;
    bool mouse;
    bool paste;
    Buffer clipboard;
    size_t bytes;
    unsigned problems;
    char problem[256];      /* the first problem */

    bool sgr_mouse;
    bool syncing;
    unsigned scrolls;
    size_t painted;         /* columns written, including spaces and both halves of a wide letter */
    Buffer pending;         /* waiting for the rest of a character or a terminal code */
    FakeLook look;
    FakeCell *cells;
    bool at_edge;           /* the last character ended at the right edge */

    /* The main screen while the other one is in use. */
    FakeCell *main_cells;
    int saved_x;
    int saved_y;
    FakeLook saved_look;
    bool saved_edge;
} FakeTerminal;

void fake_start(FakeTerminal *t, int width, int height);
void fake_free(FakeTerminal *t);
void fake_resize(FakeTerminal *t, int width, int height);
/* A write can end in the middle of a UTF-8 character or a terminal code. */
void fake_write(FakeTerminal *t, const char *bytes, size_t length);
/* Adds one row without the spaces at its end, or all rows with a newline after each. */
void fake_row(const FakeTerminal *t, int y, Buffer *out);
void fake_text(const FakeTerminal *t, Buffer *out);
/* Coordinates start at 0. Either output may be NULL. */
bool fake_find(const FakeTerminal *t, const char *text, int *x, int *y);
/* What a click on this text means, or -1. The same text can also be where no click counts. */
int fake_button(const FakeTerminal *t, const Screen *screen, const char *text);
/* Finds the only box. Its frame has to be whole, and nothing may be outside. */
bool fake_box(const FakeTerminal *t, int *left, int *top, int *right, int *bottom);
FakeLook fake_look(const FakeTerminal *t, int x, int y);
/* Whether there is a Chinese letter or mark anywhere, for the English version. */
bool fake_has_chinese(const FakeTerminal *t);

#endif
