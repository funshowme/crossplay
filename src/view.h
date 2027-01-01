#ifndef CROSSPLAY_VIEW_H
#define CROSSPLAY_VIEW_H

#include "chat.h"
#include "screen.h"
#include "team.h"

/* How to show the chat. Without a width nothing is wrapped and Markdown stays as it is. */
typedef struct {
    int width;
    bool color;
    bool time;
} View;

/* Every line ends with "\n". The message ends with an empty line. */
void view_message(Buffer *out, const Team *team, const Message *message, View view);
/* Plain text, wrapped. In a line that starts with spaces, everything after the first word
   stays in a column of its own. */
void view_text(Buffer *out, const char *text, View view);
/* The members with their jobs, AIs and permissions. */
void view_members(Buffer *out, const Team *team, View view);
/* The same list with reply counts and reported token use in this chat. */
void view_who(Buffer *out, const Team *team, const Chat *chat, View view);
/* Who plays this member, and what they may do. */
void view_player(Buffer *out, const Member *member);
/* How often they answered in this chat, and the tokens for that. */
void view_usage(Buffer *out, const Team *team, const Chat *chat, size_t index);
/* These draw into the window and return how many rows they take. Without a screen they only
   count. The first one is for plain text like view_text, the second one understands the
   Markdown and the names in a message, and the last one is about the files and commands.
   "read" has the files that were looked at, or is NULL. */
int view_draw_text(Screen *screen, int x, int y, int width, const char *text, int look);
int view_draw_words(Screen *screen, int x, int y, int width, const Team *team, const char *text);
int view_draw_work(Screen *screen, int x, int y, int width, const List *read,
                   const Message *message);
/* Turns on the color of a member. */
void view_color(Buffer *out, size_t member, bool color);

extern const char view_bold[], view_dim[], view_warning[], view_plain[];

#endif
