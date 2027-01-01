#ifndef CROSSPLAY_FORM_H
#define CROSSPLAY_FORM_H

#include "editor.h"
#include "screen.h"
#include "team.h"

/* The table in the middle of the window that makes or changes one character. Nothing here reads
   or writes a file. What the character may do is always on it, because saving it means that the
   human agrees to that. */

typedef enum {
    FORM_NEW,
    FORM_CHANGE,
    FORM_ME             /* only the name of the human */
} FormKind;

typedef enum { FORM_NOTHING, FORM_SAVE, FORM_REMOVE, FORM_CANCEL } FormChoice;

/* The lines of the table. Some of them are only there for some AIs. */
typedef enum {
    LINE_NAME,
    LINE_ROLE,
    LINE_COMMAND,
    LINE_MODEL,
    LINE_PERSONA,
    TEXT_LINES,         /* something can be typed into the lines above, but not below */
    LINE_AI = TEXT_LINES,
    LINE_CAN,
    LINE_BACKUP,
    LINE_BUTTONS
} Line;

typedef struct {
    FormKind kind;
    const Team *team;           /* everybody who is there already */
    size_t index;               /* who of them is changed */
    Editor texts[TEXT_LINES];
    Member member;              /* what was chosen in the other lines. Its texts are still those
                                   from the time when the table was opened */
    bool own_backup;            /* the human chose the backup, so it does not follow the AI */
    const Ai *ais[AI_COUNT];    /* what can be chosen. The last two are for any other program */
    size_t ai_count;
    Line line;
    size_t button;
    bool sure;                  /* "remove" was chosen, and the next time it happens */
    bool listing;               /* all choices of this line are open. Typing finds one */
    Editor wanted;
    size_t found;               /* the chosen one of those that fit */
    Buffer problem;             /* what has to be corrected */
} Form;

/* "member" is where the table begins. The form keeps its own copy, but not one of the team.
   It looks again which AIs this computer has. */
void form_open(Form *form, FormKind kind, const Team *team, size_t index, const Member *member);
void form_free(Form *form);
/* Somebody else has left the room, so the others have new numbers. */
void form_left(Form *form, size_t index);

/* "pasted" says that this key is a part of a longer text. */
FormChoice form_key(Form *form, const Key *key, bool pasted);
/* "what" is the zone that was clicked, or -1. */
FormChoice form_click(Form *form, int what);
/* Makes the character that is on the table now. Returns false when the human has to correct
   something first. The caller frees the member. For FORM_ME only the name is set. */
bool form_finish(Form *form, Member *member);

void form_draw(const Form *form, Screen *screen, const char *folder);

#endif
