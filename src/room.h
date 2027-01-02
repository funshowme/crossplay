#ifndef CROSSPLAY_ROOM_H
#define CROSSPLAY_ROOM_H

#include "chat.h"
#include "files.h"
#include "team.h"
#include "turn.h"
#include "watch.h"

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
    Watch watch;            /* one comparison across all calls for this reply */
    bool skip_mentions;     /* stopped after the answer, while looking for changed files */

    size_t queue[MAX_MEMBERS];
    size_t waiting;
    unsigned replies;       /* since the human last spoke */
    unsigned failures;      /* members who could not answer, since the room was opened */

    Memory memory[MAX_MEMBERS][2];      /* with the first AI and with the backup */
    bool on_backup[MAX_MEMBERS];        /* the first AI cannot be used for now */
    bool no_commands[AI_COUNT];         /* these AIs cannot run commands on this computer */
    Trouble trouble[MAX_MEMBERS];
} Room;

/* Takes over the approved team on success. On failure the caller still owns it
   and must call team_free. */
bool room_open(Room *room, const char *folder, Team *team, Buffer *problem);
void room_close(Room *room);

void room_say(Room *room, const char *text);

typedef enum { CHANGE_FAILED, CHANGE_NOW, CHANGE_AFTER_REPLY } Change;

/* These save a change at once. Whoever is speaking finishes the whole reply with the old
   settings. Indices are those of room->team, even while the speaker is about to leave. On
   failure they add an explanation. */
bool room_add(Room *room, const Member *member, Buffer *problem);
Change room_edit(Room *room, size_t index, const Member *next, Buffer *problem);
Change room_allow(Room *room, const Can can[MAX_MEMBERS], Buffer *problem);
Change room_remove(Room *room, size_t index, Buffer *problem);
bool room_rename_me(Room *room, const char *name, Buffer *problem);
/* The member as it was saved the last time. NULL when it is about to leave. */
const Member *room_member(const Room *room, size_t index);

/* Does whatever is possible without waiting. Returns whether anything changed. */
bool room_step(Room *room);
/* Whether somebody is answering or will do so without help from the human. */
bool room_active(const Room *room);
/* Whether members are waiting because max_turns was reached. */
bool room_paused(const Room *room);
void room_continue(Room *room);
/* Ends the current answer and sends everybody who is waiting away. */
void room_stop(Room *room);
/* What the speaker is doing now, in a few words. */
const char *room_doing(const Room *room);
/* Puts the conversation away and starts a new one. */
bool room_restart(Room *room);
/* Puts the conversation away and starts a new one with these characters, who keep nothing of what
   the old ones knew. Takes over the members on success. */
bool room_change_team(Room *room, Team *team, Buffer *problem);

/* The members that a message of the human mentions, without the one who is about to leave.
   Returns how many there are. */
size_t room_mentions(const Room *room, const char *text, size_t found[MAX_MEMBERS]);
/* The member who gets a message without a mention: whoever is speaking, or asked the human
   something, or was mentioned by the human before. Otherwise the first member. */
size_t room_listener(const Room *room);
/* The index of a member, or -1. */
int room_find(const Room *room, const char *name);
/* Adds in simple words what went wrong and what the human can do about it. */
void room_explain(Buffer *out, const Ai *ai, const Member *member, Failure failure);

#endif
