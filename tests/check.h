#ifndef CROSSPLAY_CHECK_H
#define CROSSPLAY_CHECK_H

#include <stdio.h>
#include <string.h>

/* Reports what is wrong and goes on, so that one run shows all problems. */
static int check_failures;

#define CHECK(condition) \
    ((condition) ? (void)0 : (void)(check_failures++, \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition)))

#define CHECK_TEXT(actual, expected) \
    check_text(__FILE__, __LINE__, actual, expected)

static void check_text(const char *file, int line, const char *actual, const char *expected)
{
    if (actual == NULL || strcmp(actual, expected) != 0) {
        check_failures++;
        fprintf(stderr, "%s:%d:\n  expected: %s\n  but was:  %s\n", file, line, expected,
                actual == NULL ? "(NULL)" : actual);
    }
}

#endif
