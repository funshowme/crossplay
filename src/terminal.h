#ifndef CROSSPLAY_TERMINAL_H
#define CROSSPLAY_TERMINAL_H

#include "buffer.h"

enum { TO_OUTPUT = 1, TO_ERROR = 2 };

/* Prints UTF-8 text, also on Windows consoles that use another encoding. */
void terminal_write(int stream, const char *text, size_t length);
void terminal_print(int stream, const char *format, ...) PRINTF_LIKE(2, 3);

/* Whether a human sits at both ends: stdin and stdout are a terminal. */
bool terminal_interactive(void);
/* Whether this stream shows colors. Turns them on in Windows consoles. */
bool terminal_colors(int stream);
void terminal_size(int *width, int *height);

/* Prints a question and reads one line. Returns false when there is no answer. */
bool terminal_ask(const char *question, Buffer *answer);

/* From here on every key is delivered at once and nothing is echoed. */
bool terminal_start(void);
void terminal_stop(void);
/* Waits for typed bytes, at most this long. Returns how many, or -1 when the terminal is gone. */
int terminal_read(char *bytes, size_t capacity, unsigned milliseconds);

#endif
