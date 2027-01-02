#ifndef CROSSPLAY_WATCH_H
#define CROSSPLAY_WATCH_H

#include "buffer.h"

#include <stdint.h>

/* What was in the project before the answer, and the walk in progress, if any. */
typedef struct {
    struct Walk *walk;
    size_t entries;
    uint64_t elapsed;       /* milliseconds spent walking in this pass */
} Watch;

void watch_start(Watch *watch, const char *folder);
/* Begin the second walk. It only adds to changed if it makes it to the end. */
void watch_compare(Watch *watch, List *changed);
bool watch_busy(const Watch *watch);
/* True when this pass is over. Even with a budget of zero it takes one step. */
bool watch_step(Watch *watch, unsigned milliseconds);
void watch_free(Watch *watch);

#endif
