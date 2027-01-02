#ifndef CROSSPLAY_SETUP_H
#define CROSSPLAY_SETUP_H

#include "team.h"

typedef enum {
    SETUP_READY,
    SETUP_EMPTY,        /* the human still has to choose the first characters */
    SETUP_UNKNOWN,      /* the human has to agree to the programs and rights first */
    SETUP_REFUSED       /* the project cannot be used, and the human was told why */
} Setup;

/* Looks who is in the team.ini of a project, and whether the human agreed to what they may do.
   Without "chat" there is nobody who can answer, so a project is refused when it has no
   characters, or some that the human does not know. The caller frees the team. */
Setup setup_project(const char *folder, bool chat, Team *team);

/* The functions below also remember that the human agreed to this team. It has to be the one
   that they have seen, because somebody else may have changed the file in the meantime. */

/* Only remembers it. */
void setup_agree(const char *folder, const Team *team);
/* Starts a project with these characters. A file with settings but without characters can be
   there already. On failure it adds an explanation. */
bool setup_begin(const char *folder, const Team *team, Buffer *problem);
/* Saves what the human changed. "before" is what they agreed to the last time. */
bool setup_save(const char *folder, const Team *before, const Team *after, Buffer *problem);
/* Replaces all characters after putting a copy of team.ini into .crossplay/old. "before" is what
   the file says now. The human has seen the rights of the new team. When "copy" is not NULL,
   it receives the path of the saved copy on success. */
bool setup_change(const char *folder, const Team *before, const Team *after, Buffer *copy,
                  Buffer *problem);
/* Restores team.ini from the saved copy after a follow-up step failed. */
void setup_change_back(const char *folder, const Team *before, const char *copy);

#endif
