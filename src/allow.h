#ifndef CROSSPLAY_ALLOW_H
#define CROSSPLAY_ALLOW_H

#include "keys.h"
#include "room.h"
#include "screen.h"

/* The table in which the human chooses what every character may do. Nothing changes before it
   is saved. */

typedef enum { ALLOW_NOTHING, ALLOW_SAVE, ALLOW_CANCEL } AllowChoice;

typedef struct {
    Can can[MAX_MEMBERS];
    size_t count;           /* how many characters there were when the table was opened */
    size_t line;            /* 0 is everybody, then come the characters and then the buttons */
    size_t button;
    Buffer problem;         /* why it could not be saved */
} Allow;

void allow_open(Allow *allow, const Room *room);
void allow_free(Allow *allow);
AllowChoice allow_key(Allow *allow, const Room *room, KeyKind key);
/* "what" is the zone that was clicked, or -1. */
AllowChoice allow_click(Allow *allow, const Room *room, int what);
void allow_draw(const Allow *allow, Screen *screen, const Room *room);

#endif
