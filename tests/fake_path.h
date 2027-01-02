#ifndef CROSSPLAY_FAKE_PATH_H
#define CROSSPLAY_FAKE_PATH_H

#include <stdbool.h>

/* From now on programs are only found in this folder, which is made when it is missing. So no
   test depends on what this computer has. */
void fake_path(const char *folder);
/* Puts a program into that folder under another name, the way somebody installs it. */
bool fake_install(const char *name, const char *program);

#endif
