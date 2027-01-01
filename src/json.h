#ifndef CROSSPLAY_JSON_H
#define CROSSPLAY_JSON_H

#include "buffer.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* One value inside a line of JSON. It points into that line and owns no memory. */
typedef struct {
    const char *begin;
    const char *end;
} Json;

/* A broken line, a missing key or a wrong type gives an empty value, which is safe to pass on. */
Json json_parse(const char *line);
Json json_member(Json object, const char *key);
Json json_items(Json array);
Json json_next(Json *items);

bool json_is(Json value, const char *text);
bool json_true(Json value);
size_t json_number(Json value);
/* Sets number only for a non-negative integer that fits, including zero. */
bool json_uint64(Json value, uint64_t *number);
/* Returns NULL when the value is not a string. The caller frees it. */
char *json_string(Json value);

void json_add_string(Buffer *out, const char *text);

#endif
