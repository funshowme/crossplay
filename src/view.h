#ifndef CROSSPLAY_VIEW_H
#define CROSSPLAY_VIEW_H

#include "chat.h"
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
/* Turns on the color of a member. */
void view_color(Buffer *out, size_t member, bool color);

extern const char view_bold[], view_dim[], view_warning[], view_plain[];

#endif
