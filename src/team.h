#ifndef CROSSPLAY_TEAM_H
#define CROSSPLAY_TEAM_H

#include "ai.h"
#include "lang.h"

enum { MAX_MEMBERS = 8 };
/* The job of a character without one. */
#define USUAL_ROLE T("隊員", "Teammate")

/* One character in the chat room and the AI that plays it. */
typedef struct {
    char *name;
    char *role;
    char *persona;
    const Ai *ai;
    char *model;            /* NULL uses the AI's own default, like the next two */
    const Ai *backup;       /* plays the character when the first AI cannot; may be NULL */
    char *backup_model;
    char *effort;
    char *command;          /* only for "custom" */
    Can can;
} Member;

typedef struct {
    char *me;               /* what the human is called */
    unsigned max_turns;     /* replies in a row before the human is asked */
    unsigned timeout_minutes;
    Member members[MAX_MEMBERS];
    size_t count;
} Team;

/* Reads the text of team.ini, which may have no members yet. On failure it adds an
   explanation for the human. */
bool team_parse(Team *team, const char *text, Buffer *problem);
void team_free(Team *team);
void member_free(Member *member);

/* Adds the start of a new team.ini: the settings and what they mean, but no member. */
void team_template(Buffer *out, const char *me);
/* Adds the part of team.ini that is about one member. */
void team_write(Buffer *out, const Member *member);
/* Checks both versions of the roster. Keeps the original lines for everything that did
   not change, including comments and settings meant for other versions of the program. */
bool team_patch(Buffer *out, const Buffer *ini, const Team *before, const Team *after,
                Buffer *problem);

/* Returns why nobody can have this name, or NULL for a good one. */
const char *team_name_problem(const char *name);
/* Whether the human or a member already has this name. */
bool team_has(const Team *team, const char *name);

/* What the member may do, as a short phrase. */
const char *team_can(const Member *member);

/* Who is meant by the "@..." at the start of the text: the index of a member or one of these.
   "before" is the character in front of it, because "me@codex.com" is an address. */
enum { MENTION_NOBODY = -1, MENTION_ME = -2, MENTION_ALL = -3 };
int team_mention(const Team *team, const char *text, const char *end, char before,
                 size_t *length);
/* Collects the members mentioned in a message, in order. Code and the speaker are left out.
   Use MENTION_NOBODY as the speaker for a message from the human. */
size_t team_mentions(const Team *team, const char *text, int speaker, size_t found[MAX_MEMBERS]);

#endif
