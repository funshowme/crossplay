#ifndef CROSSPLAY_LINEUP_H
#define CROSSPLAY_LINEUP_H

#include "team.h"

/* Builds a default team from the installed AIs: up to three AIs get one character each, two AIs
   get two characters, and one AI plays two characters. An AI that is only known from the public
   list joins when there would be less than two. Returns false when no AI is installed.
   team->me should be set first. */
bool lineup_make(Team *team);

/* The ready-made teams of the first page, in the order of its buttons. */
typedef enum {
    LINEUP_CODE, LINEUP_REPORT, LINEUP_EXAM, LINEUP_BUGS, LINEUP_STORY, LINEUP_COUNT
} Lineup;
enum { LINEUP_IDEAS = 3 };

/* What the button says. */
const char *lineup_name(Lineup which);
/* Finds a ready-made team by its name in one of the two languages, or returns -1. */
int lineup_find(const char *name);
/* Something to ask this team for. "several" is whether the team has more than one character. */
const char *lineup_idea(Lineup which, size_t index, bool several);
/* The ready-made team that has the most jobs in common with this one, in either language.
   LINEUP_CODE when there is none, and the first one when two are equal. */
Lineup lineup_of(const Team *team);
/* Builds this ready-made team, like lineup_make. */
bool lineup_make_ready(Team *team, Lineup which);

/* Fills in defaults for a new character: unused name, job and personality, preferring an AI
   that is not on the team yet, with CAN_RUN and an automatic backup. Without any AI, the human
   has to write the command of a program. */
void lineup_member(Member *member, const Team *team);

/* Picks a backup that is installed, or NULL. It checks commands if it may run them, when there
   is such an AI. */
const Ai *lineup_backup(const Ai *ai, Can can);

/* The human's name: remembered name, then system account name, then "使用者"/"User".
   Always passes team_name_problem. The caller frees it. */
char *lineup_me(void);

/* The AI of this character, or else its backup, that may do more than the human wants. Or NULL. */
const Ai *lineup_risk(const Member *member);
/* Explains that, if there is one. */
void lineup_warning(Buffer *out, const Member *member);

#endif
