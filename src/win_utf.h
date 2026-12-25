#ifndef CROSSPLAY_WIN_UTF_H
#define CROSSPLAY_WIN_UTF_H

#include <wchar.h>

/* Both return NULL for text that is not valid Unicode. The caller frees the result. */
wchar_t *win_to_wide(const char *text);
char *win_to_utf8(const wchar_t *text);
/* Turns the arguments of wmain into UTF-8. Returns NULL when one of them is not valid. */
char **win_arguments(int count, wchar_t **wide);

#endif
