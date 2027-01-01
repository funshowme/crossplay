#ifndef CROSSPLAY_TALK_H
#define CROSSPLAY_TALK_H

#include "room.h"
#include "screen.h"

/* The conversation in the window: what it looks like, and which part of it is visible. */
typedef struct {
    int *rows;          /* how many rows every message takes */
    size_t count;
    int width;          /* the width for which that is true */
    long all;           /* rows of everything */
    long top;           /* rows above the visible part */
    int height;         /* rows that are visible */
    bool away;          /* the human looks at something older, which has to stay where it is */
    size_t seen;        /* messages that were there when the human left the end */
} Talk;

void talk_free(Talk *talk);
/* Forgets everything about the messages, because there are others now. */
void talk_restart(Talk *talk);

/* Draws the conversation into this part of the window. "step" moves the sign of the one who is
   answering, and "what" is for clicks that lead back to the end. The way back is drawn in the
   row below this part. */
void talk_draw(Talk *talk, Screen *screen, Area area, const Room *room, unsigned step, int what);

/* Moves the visible part up or down. */
void talk_scroll(Talk *talk, int rows);
void talk_page(Talk *talk, bool up);
void talk_end(Talk *talk);
/* Whether there is something above the visible part. */
bool talk_has_more(const Talk *talk);

#endif
