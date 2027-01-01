#ifndef CROSSPLAY_TERMINAL_H
#define CROSSPLAY_TERMINAL_H

#include "buffer.h"

enum { TO_OUTPUT = 1, TO_ERROR = 2 };

/* How many colors the window can have. */
typedef enum { COLORS_NONE, COLORS_256, COLORS_RGB } Colors;

/* Prints UTF-8 text, also on Windows consoles that use another encoding. */
void terminal_write(int stream, const char *text, size_t length);
void terminal_print(int stream, const char *format, ...) PRINTF_LIKE(2, 3);

/* Whether a human sits at both ends: stdin and stdout are a terminal. */
bool terminal_interactive(void);
/* Whether this stream shows colors. Turns them on in Windows consoles. */
bool terminal_colors(int stream);
/* How many colors stdout can show. Turns them on in Windows consoles. */
Colors terminal_palette(void);
void terminal_size(int *width, int *height);

/* Prints a question and reads one line. Returns false when there is no answer. */
bool terminal_ask(const char *question, Buffer *answer);

/* Enters the other screen, turns off line wrap, turns on mouse and bracketed paste,
   and delivers every key at once without echo. Restores everything on exit or crash. */
bool terminal_start(void);
/* Restores the terminal. Safe to call more than once or without terminal_start. */
void terminal_stop(void);
/* Waits for typed bytes, or forever when milliseconds < 0. Returns how many arrived,
   0 on timeout, resize or terminal_wake, and -1 when the terminal is gone. */
int terminal_read(char *bytes, size_t capacity, int milliseconds);
/* Makes terminal_read return at once. Safe to call from a signal handler. */
void terminal_wake(void);
/* Copies UTF-8 text to the clipboard. */
void terminal_copy(const char *text, size_t length);
/* Appends base64 for OSC 52 clipboard output. */
void terminal_base64(Buffer *out, const char *data, size_t length);

#endif
