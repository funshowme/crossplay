#ifndef CROSSPLAY_TUI_H
#define CROSSPLAY_TUI_H

#include "room.h"

typedef enum {
    TUI_DONE,
    TUI_CANCELED,       /* the human left before the chat room was open */
    TUI_UNUSABLE        /* this terminal cannot show it */
} TuiResult;

/* All of these open the window when it is not open yet, and leave it open. "interrupted" says
   whether the system asked the program to end. */

/* Shows who is in a team that the human did not agree to yet. TUI_DONE means that they agree. */
TuiResult tui_agree(const char *folder, const Team *team, bool (*interrupted)(void));
/* Proposes characters for a project without any, and saves them. The team is the one without
   members from setup_project, and has the characters afterwards. */
TuiResult tui_start(const char *folder, Team *team, bool (*interrupted)(void));
/* Shows the chat room until the human leaves. */
TuiResult tui_run(Room *room, bool (*interrupted)(void));

/* Gives the terminal back. This comes before anything is printed. */
void tui_close(void);

#endif
