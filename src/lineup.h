#ifndef CROSSPLAY_LINEUP_H
#define CROSSPLAY_LINEUP_H

#include "team.h"

/* Builds a default team from the installed AIs: up to three AIs get one character each, two AIs
   get two characters, and one AI plays two characters. An AI that is only known from the public
   list joins when there would be less than two. Returns false when no AI is installed.
   team->me should be set first. */
bool lineup_make(Team *team);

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
