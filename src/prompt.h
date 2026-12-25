#ifndef CROSSPLAY_PROMPT_H
#define CROSSPLAY_PROMPT_H

#include "chat.h"
#include "team.h"

/* Adds one message the way the AIs get to read it. */
void prompt_message(Buffer *out, const Message *message);
/* Starts a conversation: the character, the people, the rules and the chat so far. */
void prompt_first(Buffer *out, const Team *team, size_t member, const Chat *chat);
/* Continues the conversation with this AI: only what was said after it had read "seen" messages. */
void prompt_next(Buffer *out, const Team *team, size_t member, const Chat *chat, size_t seen,
                 const Ai *ai);
/* For an AI that worked but did not say anything. */
extern const char prompt_silent[];
/* A tiny question that only checks whether an AI answers. */
extern const char prompt_check[];

#endif
