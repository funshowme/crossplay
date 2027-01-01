#ifndef CROSSPLAY_MENU_H
#define CROSSPLAY_MENU_H

#include "editor.h"
#include "room.h"
#include "screen.h"

/* The list that appears above the input after "/" or "@". */

/* One line of it. */
typedef struct {
    const char *name;       /* a command, or somebody who can be mentioned. Like "about", it
                               is only good until the team changes */
    const char *about;
    int member;             /* who it is, or -1 */
    const Ai *ai;
} Item;

enum { MAX_ITEMS = 16 };

typedef struct {
    Item items[MAX_ITEMS];
    size_t count;           /* 0 while there is nothing to choose */
    size_t picked;
    bool closed;            /* the human does not want to see it, until they type on */
    size_t from;            /* the part of the message that the chosen one replaces */
    size_t to;
    char *typed;            /* what the list was made for */
} Menu;

void menu_free(Menu *menu);
/* Looks at the message that is being typed and finds what fits. */
void menu_update(Menu *menu, const Room *room, const Editor *editor);
/* Goes to another line. After the last one comes the first one. */
void menu_move(Menu *menu, int lines);
void menu_close(Menu *menu);
/* Puts the chosen line into the message. */
void menu_complete(Menu *menu, Editor *editor);
/* Draws the list so that it ends above "bottom". */
void menu_draw(const Menu *menu, Screen *screen, int x, int top, int bottom, int width);

/* Whether the text starts with "/" and a word. That is never sent to an AI, even when there is
   no such command. Anything else, for example a path, is a message. */
bool menu_is_command(const char *text);
/* Splits such a text into the command, in small letters, and what follows, on one line. */
bool menu_split(const char *text, Buffer *command, Buffer *rest);
/* Whether there is such a command. */
bool menu_has(const char *command);
/* Returns what follows after a command, or NULL when nothing does, when it is another command
   or when there is more than one line. */
const char *menu_rest(const char *text, const char *command);

#endif
