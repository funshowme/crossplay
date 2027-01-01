#ifndef CROSSPLAY_LANG_H
#define CROSSPLAY_LANG_H

#include <stdbool.h>

/* The language of everything that crossplay itself says, also to the AIs. */
extern bool lang_english;

/* Both texts stand next to each other, so that nobody changes one and forgets the other. The
   compiler checks the formats of both, which need the same arguments in the same order. */
#define T(chinese, english) (lang_english ? (english) : (chinese))

/* Understands "zh" and "en", also with more behind it, as in "zh_TW.UTF-8". Returns false and
   changes nothing for other words. */
bool lang_set(const char *word);
/* Uses CROSSPLAY_LANG, or else the language of the computer. Chinese when nothing says more. */
void lang_detect(void);

#endif
