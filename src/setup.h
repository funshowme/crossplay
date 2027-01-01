#ifndef CROSSPLAY_SETUP_H
#define CROSSPLAY_SETUP_H

#include "team.h"

typedef enum {
    SETUP_READY,
    SETUP_EMPTY,        /* the human still has to make the first character */
    SETUP_REFUSED       /* the project cannot be used, and the human was told why */
} Setup;

/* Looks who is in the team.ini of a project, and makes sure that the human agreed to what
   they may do. Without "ask" there is nobody who can answer, so then a project without
   characters is refused too. The caller frees the team. */
Setup setup_project(const char *folder, bool ask, Team *team);

/* Whether the project already has a team.ini file. */
bool setup_has_roster(const char *folder);

/* The human approved this whole team on the first page. A file with settings but no
   characters yet can be used when the settings still agree. */
bool setup_begin(const char *folder, const Team *team, Buffer *problem);
/* Save only what the human changed since the last approved version. */
bool setup_save(const char *folder, const Team *before, const Team *after, Buffer *problem);

/* Saves a character that the human just made, and everything that is still missing around it.
   Making a character also means agreeing to what it may do. "team" is who was there before.
   "new_name" says that the human just typed their own name, so that it is remembered.
   On failure it adds an explanation. */
bool setup_add(const char *folder, const Team *team, const Member *member, bool new_name,
               Buffer *problem);

#endif
