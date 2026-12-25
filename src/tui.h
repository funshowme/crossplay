#ifndef CROSSPLAY_TUI_H
#define CROSSPLAY_TUI_H

#include "room.h"

typedef enum {
    TUI_DONE,
    TUI_CANCELED,       /* the human left before there was a character */
    TUI_UNUSABLE        /* this terminal cannot show it */
} TuiResult;

/* Asks the questions that make the first character of a project, and saves it. The team is
   the one without members from setup_project. For both functions "interrupted" says whether
   the system asked the program to end. */
TuiResult tui_create(const char *folder, Team *team, bool (*interrupted)(void));
/* Shows the chat room until the human leaves. */
TuiResult tui_run(Room *room, bool (*interrupted)(void));

#endif
