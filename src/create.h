#ifndef CROSSPLAY_CREATE_H
#define CROSSPLAY_CREATE_H

#include "team.h"

/* The questions that make a new character, in the order they are asked. */
typedef enum {
    ASK_ME,         /* only when nobody knows yet what the human is called */
    ASK_NAME,
    ASK_AI,
    ASK_ROLE,
    ASK_PERSONA,
    ASK_CAN,
    ASK_DONE
} Question;

/* A character that is being made. Nothing here reads or writes a file, so the human can
   stop at any time without leaving something behind. */
typedef struct {
    Question first;
    Question question;          /* the one that waits for an answer */
    bool can_change_me;         /* whether ASK_NAME can go back to ASK_ME */
    bool new_me;                /* the human typed a name that was not known before */
    Team *team;                 /* the team that the character is for */
    const Ai *ais[AI_COUNT];    /* the ones on this computer */
    size_t count;
    Member member;
} Create;

/* Begins with the first question. "can_change_me" is true when no team.ini exists yet.
   Returns false when no AI is installed. */
bool create_start(Create *create, Team *team, bool can_change_me);
void create_free(Create *create);
/* Goes back from ASK_NAME to ASK_ME when allowed. Returns false otherwise. */
bool create_back(Create *create);

/* Adds the current question, and separately the choices and what happens without an answer. */
void create_ask(Buffer *title, Buffer *details, const Create *create);
/* Goes on to the next question. Returns false when the same question has to be answered
   again, after it added the reason. */
bool create_answer(Create *create, const char *text, Buffer *problem);

/* Adds what was answered to one question, such as "  名字  小艾". */
void create_line(Buffer *out, const Create *create, Question question);
/* Adds what the human should know about the finished character. Often that is nothing. */
void create_warning(Buffer *out, const Create *create);

#endif
