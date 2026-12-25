#include "editor.h"
#include "text.h"

#include <string.h>

void editor_replace(Editor *editor, size_t from, size_t to, const char *text)
{
    Buffer result = {0};
    const char *old = buffer_string(&editor->text);
    buffer_add(&result, old, from);
    buffer_text(&result, text);
    editor->caret = result.size;
    buffer_text(&result, old + to);
    buffer_free(&editor->text);
    editor->text = result;
}

void editor_insert(Editor *editor, const char *text, size_t length)
{
    Buffer clean = {0};
    text_clean(&clean, text, length);
    editor_replace(editor, editor->caret, editor->caret, buffer_string(&clean));
    buffer_free(&clean);
}

void editor_set(Editor *editor, const char *text)
{
    editor_replace(editor, 0, editor->text.size, text);
}

void editor_free(Editor *editor)
{
    buffer_free(&editor->text);
    *editor = (Editor){0};
}

/* Steps over one visible character together with the marks that join it. */
static size_t next_place(const Editor *editor, size_t position)
{
    const char *text = buffer_string(&editor->text);
    if (position < editor->text.size) {
        position += (size_t)text_glyph(text + position).bytes;
        while (position < editor->text.size && text_glyph(text + position).width == 0) {
            position += (size_t)text_glyph(text + position).bytes;
        }
    }
    return position;
}

static size_t previous_place(const Editor *editor, size_t position)
{
    size_t place = 0;
    for (size_t next = 0; next < position; next = next_place(editor, next)) {
        place = next;
    }
    return place;
}

static size_t line_start(const Editor *editor)
{
    size_t start = editor->caret;
    while (start > 0 && editor->text.data[start - 1] != '\n') {
        start--;
    }
    return start;
}

static size_t line_end(const Editor *editor)
{
    return editor->caret + strcspn(buffer_string(&editor->text) + editor->caret, "\n");
}

static size_t word_start(const Editor *editor)
{
    size_t start = editor->caret;
    while (start > 0 && strchr(" \n", editor->text.data[start - 1]) != NULL) {
        start--;
    }
    while (start > 0 && strchr(" \n", editor->text.data[start - 1]) == NULL) {
        start--;
    }
    return start;
}

/* Moves over one character. Everything here breaks lines with this, so the caret always fits. */
static Place step(Place place, Glyph glyph, int width)
{
    if (glyph.code == '\n') {
        return (Place){place.row + 1, 0};
    }
    int cells = glyph.code == '\t' ? 1 : glyph.width;
    if (place.column + cells > width) {
        place = (Place){place.row + 1, 0};
    }
    return (Place){place.row, place.column + cells};
}

Place editor_place(const Editor *editor, size_t position, int width)
{
    const char *text = buffer_string(&editor->text);
    Place place = {0, 0};
    for (size_t i = 0; i < position;) {
        Glyph glyph = text_glyph(text + i);
        place = step(place, glyph, width);
        i += (size_t)glyph.bytes;
    }
    /* The next character does not fit here any more. */
    if (place.column >= width) {
        place = (Place){place.row + 1, 0};
    }
    return place;
}

void editor_row(const Editor *editor, int row, int width, Buffer *out)
{
    const char *text = buffer_string(&editor->text);
    Place place = {0, 0};
    for (size_t i = 0; i < editor->text.size && place.row <= row;) {
        Glyph glyph = text_glyph(text + i);
        place = step(place, glyph, width);
        if (place.row == row && glyph.code != '\n') {
            buffer_add(out, glyph.code == '\t' ? " " : text + i, (size_t)glyph.bytes);
        }
        i += (size_t)glyph.bytes;
    }
}

/* Moves the caret to about the same column in the row above or below. */
static bool move_row(Editor *editor, int rows, int width)
{
    const char *text = buffer_string(&editor->text);
    Place from = editor_place(editor, editor->caret, width);
    int target = from.row + rows;
    Place place = {0, 0};
    bool found = false;
    for (size_t i = 0;;) {
        Place here = place.column >= width ? (Place){place.row + 1, 0} : place;
        if (here.row == target && (!found || here.column <= from.column)) {
            editor->caret = i;
            found = true;
        }
        if (i >= editor->text.size || here.row > target) {
            return found;
        }
        for (size_t next = next_place(editor, i); i < next;) {
            Glyph glyph = text_glyph(text + i);
            place = step(place, glyph, width);
            i += (size_t)glyph.bytes;
        }
    }
}

bool editor_key(Editor *editor, KeyKind key, int width)
{
    size_t caret = editor->caret;
    size_t size = editor->text.size;
    switch (key) {
    case KEY_LEFT:
        editor->caret = previous_place(editor, caret);
        break;
    case KEY_RIGHT:
        editor->caret = next_place(editor, caret);
        break;
    case KEY_HOME:
        editor->caret = line_start(editor);
        break;
    case KEY_END:
        editor->caret = line_end(editor);
        break;
    case KEY_UP:
        return move_row(editor, -1, width);
    case KEY_DOWN:
        return move_row(editor, 1, width);
    case KEY_BACKSPACE:
        editor_replace(editor, previous_place(editor, caret), caret, "");
        break;
    case KEY_DELETE:
        editor_replace(editor, caret, next_place(editor, caret), "");
        editor->caret = caret;
        break;
    case KEY_DELETE_WORD:
        editor_replace(editor, word_start(editor), caret, "");
        break;
    case KEY_DELETE_BEFORE:
        editor_replace(editor, line_start(editor), caret, "");
        break;
    case KEY_DELETE_AFTER:
        editor_replace(editor, caret, line_end(editor), "");
        editor->caret = caret;
        break;
    default:
        return false;
    }
    return editor->caret != caret || editor->text.size != size;
}
