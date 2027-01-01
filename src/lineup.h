#ifndef CROSSPLAY_LINEUP_H
#define CROSSPLAY_LINEUP_H

#include "team.h"

/* Builds a default team from the installed AIs: up to three AIs get one character each, two AIs
   get two characters, and one AI plays two characters. Returns false when no AI is installed.
   team->me should be set first. */
bool lineup_make(Team *team);

/* Fills in defaults for a new character: unused name, job and personality, preferring an AI
   that is not on the team yet, with CAN_RUN and an automatic backup. Returns false when no AI
   is installed. */
bool lineup_member(Member *member, const Team *team);

/* Picks a backup AI using the same order and safety preference as create.c, or NULL. */
const Ai *lineup_backup(const Ai *ai, Can can);

/* The human's name: remembered name, then system account name, then "使用者"/"User".
   Always passes team_name_problem. The caller frees it. */
char *lineup_me(void);

/* Adds a warning when the character or its backup runs commands without checks. */
void lineup_warning(Buffer *out, const Member *member);

#endif
