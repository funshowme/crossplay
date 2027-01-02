#ifndef CROSSPLAY_CHAT_H
#define CROSSPLAY_CHAT_H

#include "ai.h"

/* One line of the conversation. A message without a name is a notice from crossplay itself. */
typedef struct {
    char *time;         /* local time, such as 2026-12-24 22:30:05 */
    char *name;
    char *text;
    char *about;        /* the member a notice is about, or NULL */
    char *ai;           /* the AI that played the member. NULL for the human */
    char *session;      /* its conversation id, used to continue later */
    size_t seen;        /* how many messages it had read when it answered */
    Tokens tokens;      /* for this reply, if the AI reported both counts */
    List changed;
    List ran;
} Message;

/* The conversation, kept in memory and in .crossplay/chat.jsonl. */
typedef struct {
    char *folder;
    Message *messages;
    size_t count;
    bool saved;         /* false after a message could not be written to the file */
} Chat;

/* Loads the conversation from this .crossplay folder. Returns false when it cannot be read. */
bool chat_open(Chat *chat, const char *folder);
/* Takes over the strings in the message and sets its time. */
void chat_add(Chat *chat, Message message);
/* Moves the conversation to .crossplay/old and starts an empty one. */
bool chat_restart(Chat *chat);
/* Formats the current local time with strftime. The caller frees it. */
char *chat_time(const char *format);
void chat_close(Chat *chat);

#endif
