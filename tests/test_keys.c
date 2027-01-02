/* Tests every key and mouse sequence, split at every possible byte boundary, plus fuzzing. */

#include "check.h"
#include "keys.h"

#include <stdint.h>
#include <string.h>

typedef struct {
    const char *bytes;
    size_t length;
    KeyKind kind;
    int x;
    int y;
} Case;

#define SEQ(s, k) {s, sizeof(s) - 1, k, 0, 0}
#define MOUSE(s, k, mx, my) {s, sizeof(s) - 1, k, mx, my}

static void check_one(const char *bytes, size_t length, KeyKind kind, int x, int y)
{
    Key key;
    size_t took = key_read(bytes, length, true, &key);
    CHECK(took == length);
    CHECK(key.kind == kind);
    if (kind == KEY_TEXT) {
        CHECK(key.length == length && memcmp(key.text, bytes, length) == 0);
    } else if (kind == KEY_CLICK || kind == KEY_WHEEL_UP || kind == KEY_WHEEL_DOWN) {
        CHECK(key.x == x && key.y == y);
    } else {
        CHECK(key.x == 0 && key.y == 0);
    }

    /* Every strict prefix must wait (return 0) while last is false. */
    for (size_t cut = 1; cut < length; cut++) {
        Key partial;
        size_t waiting = key_read(bytes, cut, false, &partial);
        CHECK(waiting == 0);
    }

    /* When complete, it must decode the same even with last = false (except lone Esc). */
    if (!(length == 1 && bytes[0] == 27)) {
        Key full;
        size_t used = key_read(bytes, length, false, &full);
        CHECK(used == length && full.kind == kind && full.x == x && full.y == y);
    }
}

static void test_sequences(void)
{
    static const Case cases[] = {
        /* Plain text and UTF-8 */
        SEQ("a", KEY_TEXT),
        SEQ(" ", KEY_TEXT),
        SEQ("\xc3\xa9", KEY_TEXT),              /* e-acute */
        SEQ("\xe4\xb8\xad", KEY_TEXT),          /* Chinese character */
        SEQ("\xf0\x9f\x98\x80", KEY_TEXT),      /* 4-byte emoji */
        SEQ("\xc2\x85", KEY_NONE),              /* C1 control */

        /* Control keys: Ctrl+B must be ignored */
        SEQ("\x01", KEY_HOME),
        SEQ("\x02", KEY_NONE),
        SEQ("\x03", KEY_INTERRUPT),
        SEQ("\x04", KEY_CLOSE),
        SEQ("\x05", KEY_END),
        SEQ("\x06", KEY_RIGHT),
        SEQ("\x08", KEY_BACKSPACE),
        SEQ("\x09", KEY_TAB),
        SEQ("\x0a", KEY_NEW_LINE),
        SEQ("\x0b", KEY_DELETE_AFTER),
        SEQ("\x0c", KEY_REDRAW),
        SEQ("\x0d", KEY_ENTER),
        SEQ("\x0e", KEY_DOWN),
        SEQ("\x10", KEY_UP),
        SEQ("\x15", KEY_DELETE_BEFORE),
        SEQ("\x17", KEY_DELETE_WORD),
        SEQ("\x7f", KEY_BACKSPACE),

        /* Escape, Alt+Enter, Shift+Tab, Paste */
        SEQ("\x1b", KEY_ESCAPE),
        SEQ("\x1b\r", KEY_NEW_LINE),
        SEQ("\x1b\n", KEY_NEW_LINE),
        SEQ("\x1b[Z", KEY_BACKTAB),
        SEQ("\x1b[200~", KEY_PASTE),
        SEQ("\x1b[201~", KEY_PASTE_END),
        SEQ("\x1b[13;2u", KEY_NEW_LINE),
        SEQ("\x1b[13;5u", KEY_NEW_LINE),
        SEQ("\x1b[27;2;13~", KEY_NEW_LINE),

        /* Arrows, Home, End, Delete, PgUp, PgDn */
        SEQ("\x1b[A", KEY_UP),
        SEQ("\x1b[B", KEY_DOWN),
        SEQ("\x1b[C", KEY_RIGHT),
        SEQ("\x1b[D", KEY_LEFT),
        SEQ("\x1b[H", KEY_HOME),
        SEQ("\x1b[F", KEY_END),
        SEQ("\x1bOA", KEY_UP),
        SEQ("\x1bOB", KEY_DOWN),
        SEQ("\x1bOC", KEY_RIGHT),
        SEQ("\x1bOD", KEY_LEFT),
        SEQ("\x1bOH", KEY_HOME),
        SEQ("\x1bOF", KEY_END),
        SEQ("\x1b[1~", KEY_HOME),
        SEQ("\x1b[4~", KEY_END),
        SEQ("\x1b[7~", KEY_HOME),
        SEQ("\x1b[8~", KEY_END),
        SEQ("\x1b[3~", KEY_DELETE),
        SEQ("\x1b[5~", KEY_PAGE_UP),
        SEQ("\x1b[6~", KEY_PAGE_DOWN),

        /* Modified navigation keys count as unmodified */
        SEQ("\x1b[1;5A", KEY_UP),
        SEQ("\x1b[1;2B", KEY_DOWN),
        SEQ("\x1b[1;5C", KEY_RIGHT),
        SEQ("\x1b[1;3D", KEY_LEFT),
        SEQ("\x1b[1;5H", KEY_HOME),
        SEQ("\x1b[1;6F", KEY_END),
        SEQ("\x1bO1;5C", KEY_RIGHT),
        SEQ("\x1b[1;5~", KEY_HOME),
        SEQ("\x1b[4;2~", KEY_END),
        SEQ("\x1b[7;3~", KEY_HOME),
        SEQ("\x1b[8;5~", KEY_END),
        SEQ("\x1b[5;5~", KEY_PAGE_UP),
        SEQ("\x1b[6;2~", KEY_PAGE_DOWN),
        SEQ("\x1b[3;5~", KEY_NONE),
        SEQ("\x1b[1;0C", KEY_NONE),

        /* F1 in all four terminal forms, plus Linux F2 consumed cleanly */
        SEQ("\x1bOP", KEY_HELP),
        SEQ("\x1b[11~", KEY_HELP),
        SEQ("\x1b[P", KEY_HELP),
        SEQ("\x1b[[A", KEY_HELP),
        SEQ("\x1b[[B", KEY_NONE),

        /* SGR mouse */
        MOUSE("\x1b[<0;1;1M", KEY_CLICK, 0, 0),
        MOUSE("\x1b[<0;120;34M", KEY_CLICK, 119, 33),
        MOUSE("\x1b[<16;5;8M", KEY_CLICK, 4, 7),
        SEQ("\x1b[<0;1;1m", KEY_NONE),          /* release */
        SEQ("\x1b[<1;5;6M", KEY_NONE),          /* middle */
        SEQ("\x1b[<2;5;6M", KEY_NONE),          /* right */
        SEQ("\x1b[<32;5;6M", KEY_NONE),         /* left drag */
        SEQ("\x1b[<35;5;6M", KEY_NONE),         /* move */
        MOUSE("\x1b[<64;10;20M", KEY_WHEEL_UP, 9, 19),
        MOUSE("\x1b[<65;1;24M", KEY_WHEEL_DOWN, 0, 23),
        SEQ("\x1b[<64;10;20m", KEY_NONE),       /* wheel release */
        SEQ("\x1b[<66;10;20M", KEY_NONE),       /* horizontal wheel */
        SEQ("\x1b[<128;1;1M", KEY_NONE),

        /* Malformed and overflowing SGR mouse: must be consumed as KEY_NONE */
        SEQ("\x1b[<0;0;1M", KEY_NONE),
        SEQ("\x1b[<0;1;0M", KEY_NONE),
        SEQ("\x1b[<;1;1M", KEY_NONE),
        SEQ("\x1b[<0;;1M", KEY_NONE),
        SEQ("\x1b[<0;1;M", KEY_NONE),
        SEQ("\x1b[<0;1;1;2M", KEY_NONE),
        SEQ("\x1b[<-1;1;1M", KEY_NONE),
        SEQ("\x1b[<99999999999999999999;1;1M", KEY_NONE),
        SEQ("\x1b[<0;99999999999999999999;1M", KEY_NONE),
        SEQ("\x1b[<0;1;99999999999999999999M", KEY_NONE),
        SEQ("\x1b[<0;2147483648;1M", KEY_NONE),

        /* Legacy X10 mouse, including coordinates > 0x7f and NUL bytes */
        MOUSE("\x1b[M !!", KEY_CLICK, 0, 0),
        MOUSE("\x1b[M \x84\xb6", KEY_CLICK, 99, 149),
        MOUSE("\x1b[M`!!", KEY_WHEEL_UP, 0, 0),
        MOUSE("\x1b[Ma\x84!", KEY_WHEEL_DOWN, 99, 0),
        SEQ("\x1b[M#!!", KEY_NONE),             /* release */
        SEQ("\x1b[M!!!", KEY_NONE),             /* middle */
        SEQ("\x1b[M\"!!", KEY_NONE),            /* right */
        SEQ("\x1b[M@!!", KEY_NONE),             /* drag */
        SEQ("\x1b[M\xff!!", KEY_NONE),          /* unknown button */
        SEQ("\x1b[M \x20!", KEY_NONE),          /* x < 33 */
        SEQ("\x1b[M \x00!", KEY_NONE),          /* embedded NUL */
        SEQ("\x1b[M\x10!!", KEY_NONE)           /* cb < 32 */
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        check_one(cases[i].bytes, cases[i].length, cases[i].kind, cases[i].x, cases[i].y);
    }

    /* Lone Esc followed by a normal character must not swallow the character. */
    Key key;
    CHECK(key_read("\x1b" "x", 2, false, &key) == 1 && key.kind == KEY_ESCAPE);
    /* Linux F1 must not leave 'A' behind when followed by text. */
    CHECK(key_read("\x1b[[Ax", 5, false, &key) == 4 && key.kind == KEY_HELP);
    CHECK(key_read("x", 1, false, &key) == 1 && key.kind == KEY_TEXT);
    char one[2] = {key.text[0], '\0'};
    CHECK_TEXT(one, "x");
    /* Very long broken SGR must still be swallowed whole without leaking text. */
    char huge[128];
    huge[0] = '\x1b';
    huge[1] = '[';
    huge[2] = '<';
    memset(huge + 3, '9', 90);
    memcpy(huge + 93, ";1;1M", 5);
    CHECK(key_read(huge, 98, false, &key) == 98 && key.kind == KEY_NONE);
}

/* Feeds one byte at a time across a stream of mixed keys and checks every result. */
static void test_stream(void)
{
    static const Case stream[] = {
        SEQ("h", KEY_TEXT),
        SEQ("\x1b[Z", KEY_BACKTAB),
        SEQ("\x1b[[A", KEY_HELP),
        MOUSE("\x1b[<0;12;3M", KEY_CLICK, 11, 2),
        MOUSE("\x1b[M \x90\xa0", KEY_CLICK, 111, 127),
        SEQ("\x1b[1;5C", KEY_RIGHT),
        SEQ("\x1b[5;2~", KEY_PAGE_UP),
        SEQ("\x1b[6~", KEY_PAGE_DOWN),
        SEQ("\x02", KEY_NONE),
        SEQ("\xe4\xb8\xad", KEY_TEXT),
        MOUSE("\x1b[<65;4;5M", KEY_WHEEL_DOWN, 3, 4),
        SEQ("\x1b", KEY_ESCAPE)
    };
    char buf[256];
    size_t buffered = 0;
    size_t index = 0;
    for (size_t i = 0; i < sizeof(stream) / sizeof(*stream); i++) {
        for (size_t j = 0; j < stream[i].length; j++) {
            buf[buffered++] = stream[i].bytes[j];
            for (;;) {
                Key key;
                size_t used = key_read(buf, buffered, false, &key);
                if (used == 0) {
                    break;
                }
                CHECK(index < sizeof(stream) / sizeof(*stream));
                if (index < sizeof(stream) / sizeof(*stream)) {
                    CHECK(key.kind == stream[index].kind);
                    CHECK(key.x == stream[index].x && key.y == stream[index].y);
                    index++;
                }
                memmove(buf, buf + used, buffered - used);
                buffered -= used;
            }
        }
    }
    while (buffered != 0) {
        Key key;
        size_t used = key_read(buf, buffered, true, &key);
        CHECK(used > 0 && used <= buffered);
        CHECK(index < sizeof(stream) / sizeof(*stream));
        if (index < sizeof(stream) / sizeof(*stream)) {
            CHECK(key.kind == stream[index].kind);
            index++;
        }
        memmove(buf, buf + used, buffered - used);
        buffered -= used;
    }
    CHECK(index == sizeof(stream) / sizeof(*stream));
}

static uint32_t next_random(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void test_fuzz(void)
{
    static const unsigned char interesting[] = {
        0x1b, '[', 'O', '<', 'M', 'm', ';', '~', 'A', 'P', 'Z', '0', '1', '5', '9',
        0x00, 0x02, 0x03, 0x7f, 0x80, 0xc2, 0xe4, 0xf0, 0xff
    };
    uint32_t seed = 0x12345678u;
    for (int round = 0; round < 4000; round++) {
        char data[80];
        size_t total = 1 + (size_t)(next_random(&seed) % sizeof(data));
        for (size_t i = 0; i < total; i++) {
            uint32_t r = next_random(&seed);
            if ((r & 3u) == 0) {
                data[i] = (char)interesting[(r >> 2) % sizeof(interesting)];
            } else {
                data[i] = (char)(r & 0xffu);
            }
        }
        /* Stream in random chunk sizes and make sure every byte is consumed safely. */
        char buf[128];
        size_t buffered = 0;
        size_t sent = 0;
        while (sent < total) {
            size_t chunk = 1 + (size_t)(next_random(&seed) % 7);
            if (chunk > total - sent) {
                chunk = total - sent;
            }
            if (buffered + chunk > sizeof(buf)) {
                chunk = sizeof(buf) - buffered;
            }
            memcpy(buf + buffered, data + sent, chunk);
            buffered += chunk;
            sent += chunk;
            for (;;) {
                Key key;
                size_t used = key_read(buf, buffered, false, &key);
                CHECK(used <= buffered);
                if (used == 0) {
                    break;
                }
                memmove(buf, buf + used, buffered - used);
                buffered -= used;
            }
        }
        size_t steps = 0;
        while (buffered != 0) {
            Key key;
            size_t used = key_read(buf, buffered, true, &key);
            CHECK(used > 0 && used <= buffered);
            if (used == 0) {
                break;
            }
            memmove(buf, buf + used, buffered - used);
            buffered -= used;
            steps++;
            CHECK(steps <= total + 1);
        }
    }
}

int main(void)
{
    test_sequences();
    test_stream();
    test_fuzz();
    return check_failures != 0;
}
