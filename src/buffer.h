#ifndef CROSSPLAY_BUFFER_H
#define CROSSPLAY_BUFFER_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>

/* Text that grows as more is added. data ends with NUL, or is NULL while nothing was added. */
typedef struct {
    char *data;
    size_t size;
    size_t capacity;
} Buffer;

#ifdef __GNUC__
#define PRINTF_LIKE(text, values) __attribute__((format(printf, text, values)))
#else
#define PRINTF_LIKE(text, values)
#endif

void buffer_add(Buffer *buffer, const char *data, size_t length);
void buffer_text(Buffer *buffer, const char *text);
void buffer_format(Buffer *buffer, const char *format, ...) PRINTF_LIKE(2, 3);
void buffer_arguments(Buffer *buffer, const char *format, va_list arguments) PRINTF_LIKE(2, 0);
/* Forgets the text but keeps the memory for the next use. */
void buffer_clear(Buffer *buffer);
void buffer_free(Buffer *buffer);
/* Returns "" instead of NULL for an empty buffer. */
const char *buffer_string(const Buffer *buffer);

/* A growing list of strings. It keeps its own copy of each one. */
typedef struct {
    char **items;
    size_t count;
} List;

void list_add(List *list, const char *text);
bool list_has(const List *list, const char *text);
/* Removes one matching item (the newest one), keeping the order of the rest. */
bool list_remove(List *list, const char *text);
void list_free(List *list);

/* The program stops when memory runs out, so these never return NULL. */
void *must_realloc(void *block, size_t size);
char *copy_bytes(const char *data, size_t length);
/* A copy of NULL is NULL. */
char *copy_text(const char *text);

#endif
