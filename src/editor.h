#ifndef CROSSPLAY_EDITOR_H
#define CROSSPLAY_EDITOR_H

#include "buffer.h"
#include "keys.h"

/* The message being typed. It may have several lines. */
typedef struct {
    Buffer text;
    size_t caret;       /* a position in the text, counted in bytes */
} Editor;

void editor_insert(Editor *editor, const char *text, size_t length);
/* Replaces the text between two positions and puts the caret after it. */
void editor_replace(Editor *editor, size_t from, size_t to, const char *text);
void editor_set(Editor *editor, const char *text);
void editor_free(Editor *editor);
/* Handles the keys that move the caret or delete. Returns false when nothing changed. */
bool editor_key(Editor *editor, KeyKind key, int width);

/* Where a position in the text is on the screen when lines are "width" columns long. */
typedef struct {
    int row;
    int column;
} Place;

Place editor_place(const Editor *editor, size_t position, int width);
/* Adds the text of one row. */
void editor_row(const Editor *editor, int row, int width, Buffer *out);

#endif
