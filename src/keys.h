#ifndef CROSSPLAY_KEYS_H
#define CROSSPLAY_KEYS_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    KEY_NONE,           /* something without a meaning here */
    KEY_TEXT,
    KEY_ENTER,
    KEY_NEW_LINE,       /* Alt+Enter or Ctrl+J: a line break inside the message */
    KEY_TAB,
    KEY_ESCAPE,
    KEY_INTERRUPT,      /* Ctrl+C */
    KEY_CLOSE,          /* Ctrl+D */
    KEY_REDRAW,         /* Ctrl+L */
    KEY_BACKSPACE,
    KEY_DELETE,
    KEY_DELETE_WORD,    /* Ctrl+W */
    KEY_DELETE_BEFORE,  /* Ctrl+U */
    KEY_DELETE_AFTER,   /* Ctrl+K */
    KEY_LEFT,
    KEY_RIGHT,
    KEY_UP,
    KEY_DOWN,
    KEY_HOME,
    KEY_END,
    KEY_PASTE,          /* pasted text starts or ends here */
    KEY_PASTE_END
} KeyKind;

typedef struct {
    KeyKind kind;
    const char *text;   /* only for KEY_TEXT: one character */
    size_t length;
} Key;

/* Reads one key from what the terminal sent and returns how many bytes it took. Returns 0
   when the rest of the key has not arrived. "last" says that nothing more is coming, which
   tells the Esc key from the start of a longer code. */
size_t key_read(const char *bytes, size_t count, bool last, Key *key);

#endif
