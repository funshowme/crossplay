#ifndef CROSSPLAY_ROOM_H
#define CROSSPLAY_ROOM_H

#include "chat.h"
#include "files.h"
#include "team.h"
#include "turn.h"

/* What an AI remembers by itself: its conversation and how much of the chat is in it. */
typedef struct {
    char *session;
    size_t seen;
} Memory;

/* Why a member could not answer the last time. */
typedef struct {
    Failure failure;        /* FAIL_NONE after a good answer */
    const Ai *ai;           /* it may have been the backup */
} Trouble;

/* The chat room: who is there, what was said and who speaks next. One member speaks at a time. */
typedef struct {
    char *folder;           /* the project everyone works in */
    Team team;
    Chat chat;
    FileLock lock;

    int speaker;            /* the member who is answering, or -1 */
    Member pending;         /* a new version of the speaker, already saved in team.ini */
    bool removing;          /* the speaker leaves after this reply */
    bool by_backup;         /* the backup AI plays the speaker */
    bool resumed;           /* the speaker continues an earlier conversation */
    bool silent;            /* the speaker finished without a word and was asked for one */
    Tokens silent_tokens;   /* what that first call used, kept until the follow-up ends */
    size_t read;            /* how many messages the speaker got to read */
    Turn turn;

    size_t queue[MAX_MEMBERS];
    size_t waiting;
    unsigned replies;       /* since the human last spoke */
    unsigned failures;      /* members who could not answer, since the room was opened */

    Memory memory[MAX_MEMBERS][2];      /* with the first AI and with the backup */
    bool on_backup[MAX_MEMBERS];        /* the first AI cannot be used for now */
    Trouble trouble[MAX_MEMBERS];
} Room;

/* Takes over the approved team on success. On failure the caller still owns it
   and must call team_free. */
bool room_open(Room *room, const char *folder, Team *team, Buffer *problem);
void room_close(Room *room);

void room_say(Room *room, const char *text);
/* Lets a new member join the conversation. The team must have a free place, and the room
   takes over the strings of the member. */
void room_join(Room *room, const Member *member);
typedef enum { CHANGE_FAILED, CHANGE_NOW, CHANGE_AFTER_REPLY } Change;

/* These save the changes now. A speaker finishes the entire reply with the old settings.
   Indices are those of room->team, even while the speaker is about to leave. */
Change room_edit(Room *room, size_t index, const Member *next, Buffer *problem);
Change room_allow(Room *room, const Can can[MAX_MEMBERS], Buffer *problem);
Change room_remove(Room *room, size_t index, Buffer *problem);
/* What the form should show. NULL when this member has already been removed. */
const Member *room_member(const Room *room, size_t index);
bool room_rename_me(Room *room, const char *name, Buffer *problem);

/* Does whatever is possible without waiting. Returns whether anything changed. */
bool room_step(Room *room);
/* Whether somebody is answering or will do so without help from the human. */
bool room_active(const Room *room);
/* Whether members are waiting because max_turns was reached. */
bool room_paused(const Room *room);
void room_continue(Room *room);
/* Ends the current answer and sends everybody who is waiting away. */
void room_stop(Room *room);
/* Puts the conversation away and starts a new one. */
bool room_restart(Room *room);

/* The member who gets a message without a mention: whoever is speaking, or asked the human
   something, or was mentioned by the human before. Otherwise the first member. */
size_t room_listener(const Room *room);
/* The index of a member, or -1. */
int room_find(const Room *room, const char *name);
/* Adds in simple words what went wrong and what the human can do about it. */
void room_explain(Buffer *out, const Ai *ai, const Member *member, Failure failure);

#endif
