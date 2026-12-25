#ifndef CROSSPLAY_HOME_H
#define CROSSPLAY_HOME_H

#include <stdbool.h>

/* A small file in the home folder of the human. It remembers their name and, for every
   project, what they allowed its members to do. A project cannot change this file. */

/* The home folder, or NULL. The caller frees it. */
char *home_folder(void);
/* Returns NULL when no name was saved. The caller frees it. */
char *home_name(void);
void home_save_name(const char *name);
/* Whether the human agreed to exactly these rights for this project the last time. */
bool home_allows(const char *folder, const char *rights);
void home_allow(const char *folder, const char *rights);

#endif
