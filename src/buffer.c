#include "buffer.h"
#include "lang.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *must_realloc(void *block, size_t size)
{
    void *next = realloc(block, size == 0 ? 1 : size);
    if (next == NULL) {
        fputs(T("crossplay: 記憶體不足\n", "crossplay: out of memory\n"), stderr);
        exit(125);
    }
    return next;
}

char *copy_bytes(const char *data, size_t length)
{
    char *copy = must_realloc(NULL, length + 1);
    memcpy(copy, data, length);
    copy[length] = '\0';
    return copy;
}

char *copy_text(const char *text)
{
    return text == NULL ? NULL : copy_bytes(text, strlen(text));
}

static void reserve(Buffer *buffer, size_t extra)
{
    size_t needed = buffer->size + extra + 1;
    if (needed <= buffer->capacity) {
        return;
    }
    size_t capacity = buffer->capacity == 0 ? 256 : buffer->capacity * 2;
    buffer->capacity = capacity < needed ? needed : capacity;
    buffer->data = must_realloc(buffer->data, buffer->capacity);
}

void buffer_add(Buffer *buffer, const char *data, size_t length)
{
    reserve(buffer, length);
    if (length != 0) {
        memcpy(buffer->data + buffer->size, data, length);
    }
    buffer->size += length;
    buffer->data[buffer->size] = '\0';
}

void buffer_text(Buffer *buffer, const char *text)
{
    buffer_add(buffer, text, strlen(text));
}

void buffer_arguments(Buffer *buffer, const char *format, va_list arguments)
{
    va_list copy;
    va_copy(copy, arguments);
    int length = vsnprintf(NULL, 0, format, copy);
    va_end(copy);
    if (length > 0) {
        reserve(buffer, (size_t)length);
        vsnprintf(buffer->data + buffer->size, (size_t)length + 1, format, arguments);
        buffer->size += (size_t)length;
    }
}

void buffer_format(Buffer *buffer, const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
    buffer_arguments(buffer, format, arguments);
    va_end(arguments);
}

void buffer_clear(Buffer *buffer)
{
    buffer->size = 0;
    if (buffer->data != NULL) {
        buffer->data[0] = '\0';
    }
}

void buffer_free(Buffer *buffer)
{
    free(buffer->data);
    *buffer = (Buffer){0};
}

const char *buffer_string(const Buffer *buffer)
{
    return buffer->data == NULL ? "" : buffer->data;
}

void list_add(List *list, const char *text)
{
    list->items = must_realloc(list->items, (list->count + 1) * sizeof(*list->items));
    list->items[list->count++] = copy_text(text);
}

bool list_has(const List *list, const char *text)
{
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i], text) == 0) {
            return true;
        }
    }
    return false;
}

bool list_remove(List *list, const char *text)
{
    for (size_t i = list->count; i-- > 0;) {
        if (strcmp(list->items[i], text) == 0) {
            free(list->items[i]);
            list->count--;
            if (i < list->count) {
                memmove(list->items + i, list->items + i + 1,
                        (list->count - i) * sizeof(*list->items));
            }
            return true;
        }
    }
    return false;
}

void list_free(List *list)
{
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i]);
    }
    free(list->items);
    *list = (List){0};
}
