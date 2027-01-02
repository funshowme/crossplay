#ifndef CROSSPLAY_TEXT_H
#define CROSSPLAY_TEXT_H

#include "buffer.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One UTF-8 character and the number of terminal columns it fills. Chinese characters
   fill two. A mark that joins the character before it fills none. */
typedef struct {
    uint32_t code;
    int bytes;
    int width;
} Glyph;

/* Broken UTF-8 is returned as the one-byte character U+FFFD. The text must not be empty. */
Glyph text_glyph(const char *text);
int text_width(const char *text, size_t length);
/* Characters that look like nothing, or that change how the ones next to them look. Terminals do
   not agree about them, so they take no room and the screen leaves them out. */
bool text_hidden(uint32_t code);
/* Old Windows consoles with a Chinese font draw symbols such as "─" two columns wide. */
void text_wide_symbols(bool wide);

/* Adds the text without terminal control codes and with broken UTF-8 repaired.
   Nothing that came from an AI or a file reaches the screen without this. */
void text_clean(Buffer *out, const char *text, size_t length);
/* Adds the text on one line, cut with "…" when it needs more columns than allowed. */
void text_fit(Buffer *out, const char *text, int columns);
/* Adds the text with a space wherever a Chinese character touches a Latin letter or a digit. */
void text_space(Buffer *out, const char *text);
/* Returns the part without white space around it. */
const char *text_trim(const char *text, size_t *length);
/* Compares two parts of text. Capital and small ASCII letters are the same. */
bool text_same(const char *a, const char *b, size_t length);
/* Whether this is an ASCII letter, a digit or "_". */
bool text_is_letter(char c);

/* A code block closes with the same mark repeated at least as many times. */
typedef struct {
    char mark;
    size_t length;
} Fence;

/* Updates the fence and returns true for an opening or closing line. */
bool text_fence(Fence *fence, const char *line, const char *end);
/* Length of an inline `code` span at the start of "text", or 0 when it is not closed before "end".
   Sets "ticks" to the number of leading backticks. */
size_t text_code(const char *text, const char *end, size_t *ticks);

/* Whether a line may be broken between these two characters. */
bool text_can_break(Glyph before, Glyph after);

#endif
