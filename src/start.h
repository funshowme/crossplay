#ifndef CROSSPLAY_START_H
#define CROSSPLAY_START_H

#include "keys.h"
#include "lineup.h"
#include "screen.h"
#include "team.h"

typedef enum {
    START_NOTHING,
    START_BEGIN,
    START_CHANGE,
    START_OWN,
    START_LEAVE,
    START_TEAM
} StartChoice;

/* First-run screen, and the /team screen when switching is true. */
typedef struct {
    Lineup which;       /* the ready-made team on the page */
    bool switching;     /* changing teams in an open chat room */
    bool on_cards;
    int button;         /* 0: begin, 1: change (or cancel when switching), 2: own */
    size_t member;      /* chosen card when on_cards is true */
    int top;            /* scroll offset when the window is short */
    /* Layout facts from the last draw so keys know how to move and scroll. */
    size_t count;
    bool cards_wide;
    int page;
    int content;
    int card_y[MAX_MEMBERS];
    int card_h[MAX_MEMBERS];
} Start;

void start_draw(Start *start, Screen *screen, const Team *team, const char *folder,
                const char *problem);
StartChoice start_key(Start *start, const Key *key);
StartChoice start_click(Start *start, int what);

typedef enum {
    AGREE_NOTHING,
    AGREE_YES,
    AGREE_NO
} AgreeChoice;

/* Consent screen for an unapproved team.ini. Zero-initialized starts on "Leave". */
typedef struct {
    int top;
    bool yes;
    bool seen;
    bool need_more;
    int page;
    int content;
    int last_width;
    int last_height;
} Agree;

void agree_draw(Agree *agree, Screen *screen, const Team *team, const char *folder);
AgreeChoice agree_key(Agree *agree, const Key *key);
AgreeChoice agree_click(Agree *agree, int what);

#endif
