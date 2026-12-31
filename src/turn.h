#ifndef CROSSPLAY_TURN_H
#define CROSSPLAY_TURN_H

#include "ai.h"
#include "process.h"

/* One AI program working on one reply. */
typedef struct {
    const Ai *ai;
    Reply reply;
    Process process;
    bool working;
    bool ended[2];
    bool too_long;          /* the current line of output is being skipped */
    Buffer line;            /* output that is not a whole line yet */
    Buffer problems;        /* the end of what it wrote to stderr */
    uint64_t started;
    uint64_t limit;
    uint64_t quiet_since;
    uint64_t exited;        /* when we saw that the program is gone, or 0 */
    Failure stopped;        /* why we stopped it, or FAIL_NONE */
    char *input_file;       /* removed when the program is gone */
    bool input_failed;      /* that file could not be written, so nothing was started */
} Turn;

/* The folder needs a .crossplay folder in it. A program that cannot start gives a turn that
   already is over, with a failure in it. */
void turn_start(Turn *turn, const Ai *ai, const Ask *ask, const char *folder, uint64_t limit_ms);
/* Reads what is there without waiting. Returns whether anything new arrived. */
bool turn_poll(Turn *turn);
void turn_stop(Turn *turn);
void turn_free(Turn *turn);

#endif
