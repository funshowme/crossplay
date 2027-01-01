#ifndef CROSSPLAY_TURN_H
#define CROSSPLAY_TURN_H

#include "acp.h"
#include "ai.h"
#include "process.h"

/* One AI program working on one reply. */
typedef struct {
    const Ai *ai;
    Reply reply;
    Acp acp;                /* used when ai->acp != NULL */
    Process process;
    bool working;
    bool ended[2];
    bool too_long;          /* the current line of output is being skipped */
    bool input_closed;      /* stdin was closed for an ACP program */
    bool cancel_sent;       /* session/cancel was queued; waiting briefly before killing */
    bool had_json;          /* saw at least one JSON object from an ACP program */
    bool had_garbage;       /* saw non-empty stdout lines that were not JSON objects */
    bool init_timed_out;    /* ACP initialize did not answer before init_limit */
    Buffer line;            /* output that is not a whole line yet */
    Buffer problems;        /* the end of what it wrote to stderr */
    uint64_t started;
    uint64_t limit;
    uint64_t init_limit;    /* how long to wait for ACP initialize before failing */
    uint64_t quiet_since;
    uint64_t exited;        /* when we saw that the program is gone, or 0 */
    uint64_t done_at;       /* when an ACP reply or failure completed, or 0 */
    uint64_t cancel_at;     /* when session/cancel was sent, or 0 */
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
