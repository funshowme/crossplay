#ifndef CROSSPLAY_SIDE_H
#define CROSSPLAY_SIDE_H

#include "room.h"
#include "screen.h"

enum { SIDE_WIDTH = 30 };

/* A file that was changed in this conversation, and by whom. */
typedef struct {
    char *path;
    char *who;
} Changed;

/* What the column on the left needs to remember between two pictures. */
typedef struct {
    Changed *files;
    size_t count;
    size_t messages;    /* how many messages were already searched for files */
    size_t live;        /* the same for the files of the answer that is not finished */
    int speaker;
} Side;

void side_free(Side *side);

/* Whether everybody fits into a column of this height. */
bool side_fits(const Room *room, int height);
/* Draws who is here, what they do and what they changed. "chosen" are the ones who will get
   the message that is being typed, and the link to the settings is for the first of them.
   "step" moves the sign of the one who is answering. */
void side_draw(Side *side, Screen *screen, Area area, const Room *room,
               const bool chosen[MAX_MEMBERS], size_t first, unsigned step);
/* The same in one line, for a narrow window. */
void side_draw_line(Screen *screen, Area area, const Room *room,
                    const bool chosen[MAX_MEMBERS], unsigned step);

#endif
