/* Look at the terminal after a change, including things that did not have to be sent again. */

#include "check.h"
#include "fake_terminal.h"
#include "screen.h"
#include "text.h"

#include <limits.h>

static void write_text(FakeTerminal *t, const char *text)
{
    fake_write(t, text, strlen(text));
}

static void one_byte_at_a_time(FakeTerminal *t, const char *text)
{
    while (*text != '\0') {
        fake_write(t, text++, 1);
    }
}

static void check_row(const FakeTerminal *t, int y, const char *expected)
{
    Buffer row = {0};
    fake_row(t, y, &row);
    CHECK_TEXT(buffer_string(&row), expected);
    buffer_free(&row);
}

static void check_terminal(const FakeTerminal *t)
{
    CHECK_TEXT(t->problem, "");
    CHECK(t->problems == 0 && t->pending.size == 0 && !t->syncing);
}

static void send_picture(Screen *screen, FakeTerminal *t)
{
    Buffer out = {0};
    screen_send(screen, &out);
    fake_write(t, out.data, out.size);
    buffer_free(&out);
}

static void test_terminal(void)
{
    FakeTerminal t;
    fake_start(&t, 6, 2);
    CHECK(t.wraps && t.cursor_shown && !t.alternate && !t.mouse && !t.paste);
    one_byte_at_a_time(&t, "abcdef中a");
    check_row(&t, 0, "abcdef");
    check_row(&t, 1, "中a");
    CHECK(t.cursor_x == 3 && t.cursor_y == 1 && t.scrolls == 0);
    write_text(&t, "\rA\r\n$ ");
    check_row(&t, 0, "A a");
    check_row(&t, 1, "$");
    CHECK(t.cursor_x == 2 && t.cursor_y == 1 && t.scrolls == 1);
    one_byte_at_a_time(&t, "\x1b[?1049h\x1b[?7l\x1b[?25l\x1b[?1000;1006h\x1b[?2004h");
    CHECK(t.alternate && !t.wraps && !t.cursor_shown && t.mouse && t.sgr_mouse && t.paste);
    CHECK(!fake_find(&t, "$", NULL, NULL));
    one_byte_at_a_time(&t, "\x1b[?2026h\x1b[2;1H\x1b[1;2;4;7;38;5;81;48;2;1;2;3m甲e\xcc\x81" "XYZ");
    CHECK(t.syncing);
    int x, y;
    CHECK(fake_find(&t, "XYZ", &x, &y) && x == 3 && y == 1);
    FakeLook look = fake_look(&t, 1, 1);
    CHECK(look.fg == 81 && !look.fg_rgb && look.bg == 0x010203 && look.bg_rgb);
    CHECK(look.bold && look.dim && look.under && look.reverse);
    write_text(&t, "!\x1b[?2026l\x1b[0m\x1b[2;2H*");
    check_row(&t, 1, " *e\xcc\x81" "XY!");
    CHECK(fake_look(&t, 1, 1).fg == -1 && !fake_look(&t, 1, 1).bold);
    one_byte_at_a_time(&t, "\x1b]52;c;5Lit5paH\x1b\\");
    CHECK_TEXT(t.clipboard.data, "中文");
    write_text(&t, "\x1b]52;;aGk=\a");
    CHECK_TEXT(t.clipboard.data, "hi");
    write_text(&t, "\x1b]52;c;QQ==\a");
    CHECK_TEXT(t.clipboard.data, "A");
    one_byte_at_a_time(&t, "\x1b]52;c;+/8A\a");
    CHECK(t.clipboard.size == 3 && memcmp(t.clipboard.data, "\xfb\xff\0", 3) == 0);
    write_text(&t, "\x1b]52;c;\a");
    CHECK(t.clipboard.size == 0);
    fake_resize(&t, 8, 3);
    write_text(&t, "\x1b[?2004l\x1b[?1006l\x1b[?1000l\x1b[?7h\x1b[?25h\x1b[?1049l");
    CHECK(!t.alternate && t.wraps && t.cursor_shown && !t.mouse && !t.sgr_mouse && !t.paste);
    CHECK(t.cursor_x == 2 && t.cursor_y == 1);
    write_text(&t, "go");
    Buffer text = {0};
    fake_text(&t, &text);
    CHECK_TEXT(text.data, "A a\n$ go\n\n");
    buffer_free(&text);
    write_text(&t, "\x1b[?1049h");
    CHECK(!fake_find(&t, "XY", NULL, NULL));
    write_text(&t, "\x1b[?1049l\x1b[H\x1b[2J");
    CHECK(!fake_find(&t, "go", NULL, NULL));

    /* Erase from the right half of a wide letter to the end of its row. */
    write_text(&t, "\x1b[2;1H\x1b[A\x1b[2C\x1b[1;2;32;104m中AB");
    check_row(&t, 0, "  中AB");
    look = fake_look(&t, 2, 0);
    CHECK(look.bold && look.dim && look.fg == 2 && look.bg == 12);
    write_text(&t, "\x1b[3D\x1b[K\x1b[2B\x1b[2G\x1b[22;39;49mx\x1b[m");
    check_row(&t, 0, "");
    check_row(&t, 2, " x");
    look = fake_look(&t, 1, 2);
    CHECK(!look.bold && !look.dim && look.fg == -1 && look.bg == -1);
    check_terminal(&t);
    fake_free(&t);
}

static void test_bad_output(void)
{
    static const char *const bad[] = {
        "\xcc\x81", "\x1b[\x01", "\x1b[?25m", "\x1b[1;2C", "\x1b[1:2m", "\x1b[6n",
        "\x1b[;;;;;;;;;;;;;;;;;;;;;;;;m", "\x1b]52;c;####\a", "\x1b]52;c;QUJD\x1bX",
        "\x1bZ", "\x1b[?3000h", "\x1b[77m", "\x1b[48;5;256m", "\x1b[38;2;42m",
        "\x1b[1;9H", "\x1b[3;1H", "\x1b[999999999999C", "\x1b[1;8H中",
        "\x1b]0;title\a", "\x1b]52;c;xyz\a", "\x1b]52;c;AA=A\a", "\xc2\x9b", "\xff", "\x01",
        "a\xe2\x80\x8b", "a\xf3\xa0\x81\x81",
        "\xe4!", "\xf0!"
    };
    FakeTerminal t;
    fake_start(&t, 8, 2);
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        unsigned before = t.problems;
        one_byte_at_a_time(&t, bad[i]);
        CHECK(t.problems == before + 1 && t.problem[0] != '\0' && t.pending.size == 0);
    }
    fake_free(&t);
}

static void test_send(void)
{
    Screen s;
    FakeTerminal t;
    screen_start(&s, COLORS_RGB);
    fake_start(&t, 8, 3);
    screen_clear(&s, 0, 3);
    send_picture(&s, &t);
    CHECK(t.bytes == 0);
    /* Deliberately leave automatic wrapping on, even in the last column. */
    screen_clear(&s, 8, 3);
    screen_text(&s, 0, 0, "First", COLOR_TEXT);
    screen_text(&s, 6, 2, "末", COLOR_TEXT);
    screen_caret(&s, 3, 1);
    Buffer out = {0};
    buffer_text(&out, "before");
    screen_send(&s, &out);
    static const char start[] = "before\x1b[?2026h\x1b[?25l";
    CHECK(strncmp(out.data, start, strlen(start)) == 0);
    CHECK(strstr(out.data, "\x1b[2;4H\x1b[?25h\x1b[?2026l") != NULL);
    fake_write(&t, out.data + 6, out.size - 6);
    CHECK(t.bytes == out.size - 6 && t.painted == 24 && t.scrolls == 0);
    CHECK(t.cursor_x == 3 && t.cursor_y == 1 && t.cursor_shown);
    check_row(&t, 2, "      末");
    size_t size = out.size;
    screen_send(&s, &out);
    CHECK(out.size == size);
    screen_clear(&s, 8, 3);
    screen_text(&s, 0, 0, "First", COLOR_TEXT);
    screen_text(&s, 6, 2, "末", COLOR_TEXT);
    screen_caret(&s, 3, 1);
    screen_zone(&s, (Area){0, 0, 2, 2}, 42);
    screen_send(&s, &out);
    CHECK(out.size == size);
    buffer_clear(&out);
    screen_caret(&s, 2, 0);
    screen_send(&s, &out);
    CHECK_TEXT(out.data, "\x1b[1;3H");
    fake_write(&t, out.data, out.size);
    CHECK(t.cursor_x == 2 && t.cursor_y == 0 && t.cursor_shown);
    screen_caret(&s, -1, -1);
    send_picture(&s, &t);
    CHECK(!t.cursor_shown && t.painted == 24);
    screen_caret(&s, 0, 1);
    send_picture(&s, &t);
    CHECK(t.cursor_shown && t.cursor_x == 0 && t.cursor_y == 1 && t.painted == 24);
    screen_text(&s, 1, 0, "o", COLOR_TEXT);
    send_picture(&s, &t);
    CHECK(t.painted == 25);
    check_row(&t, 0, "Forst");
    screen_text(&s, 1, 0, "o", COLOR_TEXT | LOOK_UNDER);
    send_picture(&s, &t);
    CHECK(t.painted == 26 && fake_look(&t, 1, 0).under);
    screen_text(&s, 7, 2, "x", COLOR_TEXT);
    send_picture(&s, &t);
    CHECK(t.painted == 28 && t.scrolls == 0);
    check_row(&t, 2, "       x");
    write_text(&t, "\x1b[1;6Hbad");
    screen_forget(&s);
    send_picture(&s, &t);
    CHECK(t.painted == 28 + 3 + 24);
    check_row(&t, 0, "Forst");
    size_t painted = t.painted;
    fake_resize(&t, 8, 4);
    screen_clear(&s, 8, 4);
    send_picture(&s, &t);
    CHECK(!t.cursor_shown && t.painted == painted + 32 && t.scrolls == 0);
    check_row(&t, 0, "");
    check_row(&t, 2, "");
    fake_resize(&t, 1, 1);
    screen_clear(&s, 1, 1);
    screen_text(&s, 0, 0, "A", COLOR_TEXT);
    send_picture(&s, &t);
    check_row(&t, 0, "A");
    screen_text(&s, 0, 0, "中", COLOR_TEXT);
    send_picture(&s, &t);
    check_row(&t, 0, "");
    CHECK(t.scrolls == 0);
    check_terminal(&t);
    buffer_free(&out);
    screen_free(&s);
    fake_free(&t);
}

static void test_colors(Colors colors)
{
    static const int rgb[2][COLOR_COUNT] = {
        {0x1e1e2e, 0x181825, 0x313244, 0x313244, 0x585b70, 0xcdd6f4, 0xa6adc8, 0x8a90aa,
         0xb4befe, 0xf9e2af, 0xf38ba8, 0x89dceb, 0x89b4fa, 0xfab387, 0xa6e3a1, 0xf5c2e7,
         0x94e2d5, 0xf9e2af, 0xcba6f7, 0xeba0ac},
        {0x171724, 0x141420, 0x1f202d, 0x1f202d, 0x313241, 0x666a7d, 0x545769, 0x474a5b,
         0x5a5f81, 0x796f5e, 0x77485a, 0x476c79, 0x475a7f, 0x7a5a4c, 0x547057, 0x786177,
         0x4c6f6f, 0x796f5e, 0x65547e, 0x73515c}
    };
    static const int indexed[2][COLOR_COUNT] = {
        {235, 234, 237, 237, 241, 189, 146, 103, 147, 223, 211, 116, 111, 216, 151, 218,
         116, 223, 183, 181},
        {234, 234, 235, 235, 237, 60, 59, 239, 60, 242, 95, 60, 60, 95, 59, 242, 241, 242, 60, 59}
    };
    Screen s;
    FakeTerminal t;
    screen_start(&s, colors);
    screen_clear(&s, COLOR_COUNT, 3);
    fake_start(&t, COLOR_COUNT, 3);
    for (int y = 1; y >= 0; y--) {
        for (int i = 0; i < COLOR_COUNT; i++) {
            screen_fill(&s, (Area){i, y, 1, 1}, i);
            screen_text(&s, i, y, "x", i);
        }
        if (y == 1) {
            screen_fade(&s);
        }
    }
    screen_fill(&s, (Area){0, 2, COLOR_COUNT, 1}, COLOR_RAISED);
    screen_text(&s, 1, 2, "字", COLOR_CODE | LOOK_BOLD | LOOK_UNDER);
    screen_text(&s, 3, 2, "T", COLOR_COUNT);
    Buffer out = {0};
    screen_send(&s, &out);
    CHECK((strstr(out.data, ";38;2;") != NULL) == (colors == COLORS_RGB));
    CHECK((strstr(out.data, ";48;2;") != NULL) == (colors == COLORS_RGB));
    CHECK((strstr(out.data, ";38;5;") != NULL) == (colors == COLORS_256));
    CHECK((strstr(out.data, ";48;5;") != NULL) == (colors == COLORS_256));
    fake_write(&t, out.data, out.size);
    for (int y = 0; y < 2; y++) {
        for (int i = 0; i < COLOR_COUNT; i++) {
            FakeLook look = fake_look(&t, i, y);
            int value = colors == COLORS_RGB ? rgb[y][i] : colors == COLORS_256 ? indexed[y][i] : -1;
            CHECK(look.fg == value && look.bg == value);
            CHECK(look.fg_rgb == (colors == COLORS_RGB) && look.bg_rgb == (colors == COLORS_RGB));
            bool none = colors == COLORS_NONE;
            CHECK(look.reverse == (none && (i == COLOR_PICKED || i == COLOR_ACCENT)));
            CHECK(look.dim == (none && (y == 1 || i == COLOR_DIM || i == COLOR_LINE)));
            CHECK(look.bold == (none && (i == COLOR_WARN || i == COLOR_BAD || i == COLOR_ACCENT)));
        }
    }
    CHECK(fake_look(&t, 1, 2).bold && fake_look(&t, 2, 2).under);
    CHECK(fake_look(&t, 3, 2).fg == fake_look(&t, COLOR_TEXT, 0).fg);
    size_t before = t.bytes;
    screen_fill(&s, (Area){0, 2, 1, 1}, COLOR_PICKED);
    send_picture(&s, &t);
    CHECK((t.bytes != before) == (colors == COLORS_NONE));
    check_terminal(&t);
    buffer_free(&out);
    fake_free(&t);
    screen_free(&s);
}

static void test_clipping(void)
{
    Screen s;
    FakeTerminal t;
    screen_start(&s, COLORS_RGB);
    fake_start(&t, 10, 6);
    screen_clear(&s, 10, 6);
    screen_fill(&s, (Area){-1, -1, 12, 8}, COLOR_SIDE);
    screen_text(&s, 1, 0, "甲乙丙", COLOR_TEXT);
    screen_text(&s, 2, 0, "Hi", COLOR_MEMBER);
    screen_text(&s, 0, 1, "甲乙丙丁戊", COLOR_TEXT);
    screen_fill(&s, (Area){1, 1, 4, 1}, COLOR_RAISED);
    screen_text(&s, 0, 2, "abcdefghij", COLOR_TEXT);
    Area full = screen_clip(&s, (Area){2, 2, 6, 1});
    CHECK(screen_text(&s, 1, 2, "甲\xcc\x81乙丙丁", COLOR_TEXT) == 9);
    CHECK(screen_text(&s, -3, 1, "outside", COLOR_TEXT) == 4);
    screen_clip(&s, full);
    screen_text(&s, 0, 3, "abcdefghij", COLOR_TEXT);
    screen_text(&s, -1, 3, "甲Z", COLOR_TEXT);
    screen_text(&s, 1, 3, "\xcc\x81", COLOR_TEXT);
    screen_text(&s, 9, 3, "丙", COLOR_TEXT);
    screen_text(&s, 0, 4, "甲乙丙丁戊", COLOR_TEXT);
    screen_clip(&s, (Area){3, 4, 4, 1});
    screen_fill(&s, (Area){0, 0, INT_MAX, INT_MAX}, COLOR_PICKED);
    screen_clip(&s, full);
    screen_right(&s, 9, 5, "字\tA\rB", COLOR_TEXT);
    screen_text(&s, 5, 5, "\xcc\x81", COLOR_TEXT);
    send_picture(&s, &t);
    check_row(&t, 0, "  Hi 丙");
    check_row(&t, 1, "      丁戊");
    check_row(&t, 2, "ab 乙丙 ij");
    check_row(&t, 3, " Zcdefghi");
    check_row(&t, 4, "甲      戊");
    check_row(&t, 5, "    字 AB");
    CHECK(fake_look(&t, 1, 0).bg == 0x181825 && fake_look(&t, 4, 0).bg == 0x181825);
    CHECK(fake_look(&t, 0, 1).bg == 0x181825 && fake_look(&t, 5, 1).bg == 0x181825);
    CHECK(fake_look(&t, 1, 1).bg == 0x313244 && fake_look(&t, 4, 1).bg == 0x313244);
    CHECK(fake_look(&t, 2, 4).bg == 0x181825 && fake_look(&t, 7, 4).bg == 0x181825);
    CHECK(screen_text(&s, INT_MAX - 1, 2, "中a", COLOR_TEXT) == INT_MAX);
    screen_right(&s, INT_MIN, 1, "abc", COLOR_TEXT);
    screen_box(&s, (Area){INT_MAX - 1, INT_MIN, 5, INT_MAX}, COLOR_LINE);
    screen_fill(&s, (Area){-1, -1, -1, -1}, COLOR_BAD);
    size_t before = t.bytes;
    send_picture(&s, &t);
    CHECK(t.bytes == before);
    check_terminal(&t);
    fake_free(&t);
    screen_free(&s);
}

static void test_characters(void)
{
    Screen s;
    FakeTerminal t;
    screen_start(&s, COLORS_RGB);
    fake_start(&t, 28, 8);
    screen_clear(&s, 28, 8);
    CHECK(screen_text(&s, 0, 0, "😀A中文B●C─D", COLOR_TEXT) == 12);
    CHECK(screen_text(&s, 0, 1, "\xcc\x81" "e\xcc\x81" "字", COLOR_TEXT) == 3);
    CHECK(screen_part(&s, 3, 1, "\xcc\x81", 2, COLOR_TEXT) == 3);
    screen_text(&s, 3, 1, "x", COLOR_TEXT);
    /* Neither the tone, the joiner, the variation selectors nor the direction marks may
       change how the terminal counts columns. */
    CHECK(screen_text(&s, 0, 2, "👍🏽\xe2\x80\x8d😀\xef\xb8\x8f\xf3\xa0\x84\x80"
                      "\xe2\x80\xae\xe2\x81\xa6\xd8\x9c\xf3\xa0\x81\x81!", COLOR_TEXT) == 5);
    static const char controls[] = "a\r\x01\x07\x08\x1b\x7f\xc2\x80\xc2\x9f\0b\tc\nd";
    CHECK(screen_part(&s, 0, 3, controls, sizeof(controls) - 1, COLOR_TEXT) == 6);
    /* This part has no terminating NUL and ends with a broken character. */
    const char broken[] = {'a', '\xff', '\xe4', '\xb8'};
    CHECK(screen_part(&s, 0, 4, broken, sizeof(broken), COLOR_TEXT) == 4);
    screen_part(&s, 4, 4, "中end", 3, COLOR_TEXT);
    screen_text(&s, 0, 5, "e\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81!", COLOR_TEXT);
    screen_text(&s, 0, 6, "\x1b[?1049h\x1b]52;c;QQ==\a", COLOR_TEXT);
    screen_text(&s, 26, 7, "語\xcc\x81", COLOR_TEXT);
    Buffer out = {0};
    screen_send(&s, &out);
    CHECK(strstr(out.data, "😀\x1b[1;3HA中文B●\x1b[1;10HC─D") != NULL);
    CHECK(strstr(out.data, "\x1b[?1049h") == NULL && strstr(out.data, "\x1b]52;") == NULL);
    one_byte_at_a_time(&t, out.data);
    CHECK(!t.alternate && t.clipboard.size == 0 && t.scrolls == 0);
    check_row(&t, 0, "😀A中文B●C─D");
    check_row(&t, 1, "e\xcc\x81" "字\xcc\x81" "x");
    check_row(&t, 2, "👍😀!");
    check_row(&t, 3, "ab c d");
    check_row(&t, 4, "a���中");
    check_row(&t, 5, "e\xcc\x81\xcc\x81\xcc\x81\xcc\x81\xcc\x81!");
    check_row(&t, 7, "                          語\xcc\x81");
    check_terminal(&t);
    buffer_free(&out);
    screen_free(&s);
    fake_free(&t);
}

static void test_box_and_zones(void)
{
    Screen s;
    FakeTerminal t;
    screen_start(&s, COLORS_NONE);
    fake_start(&t, 10, 5);
    screen_clear(&s, 10, 5);
    Area box = {1, 1, 8, 3};
    screen_zone(&s, box, 1);
    screen_text(&s, 0, 2, "甲乙丙丁戊", COLOR_TEXT);
    screen_box(&s, box, COLOR_LINE);
    Area full = screen_clip(&s, (Area){3, 0, 4, 3});
    screen_zone(&s, (Area){-2, -2, 20, 20}, 2);
    screen_clip(&s, full);
    CHECK(screen_touched(&s, 1, 2) == 1 && screen_touched(&s, 2, 2) == 1);
    CHECK(screen_touched(&s, 3, 2) == 2 && screen_touched(&s, 6, 2) == 2);
    CHECK(screen_touched(&s, 7, 2) == 1 && screen_touched(&s, 3, 3) == 1);
    CHECK(screen_touched(&s, -1, 2) == -1 && screen_touched(&s, 9, 2) == -1);
    screen_caret(&s, 3, 2);
    send_picture(&s, &t);
    check_row(&t, 1, " ╭──────╮");
    check_row(&t, 2, " │乙丙丁│");
    check_row(&t, 3, " ╰──────╯");
    CHECK(t.cursor_shown && fake_look(&t, 8, 2).dim);
    screen_fade(&s);
    CHECK(screen_touched(&s, 3, 2) == -1);
    send_picture(&s, &t);
    CHECK(!t.cursor_shown && fake_look(&t, 2, 2).dim);
    screen_fill(&s, (Area){3, 2, 1, 1}, COLOR_SIDE);
    send_picture(&s, &t);
    CHECK(fake_look(&t, 2, 2).dim && !fake_look(&t, 3, 2).dim);
    for (int i = 0; i < MAX_ZONES + 1; i++) {
        screen_zone(&s, full, i);
    }
    CHECK(s.zone_count == MAX_ZONES);
    text_wide_symbols(true);
    screen_clear(&s, 10, 5);
    CHECK(screen_touched(&s, 3, 2) == -1);
    screen_box(&s, box, COLOR_LINE);
    screen_caret(&s, 10, 2);
    send_picture(&s, &t);
    check_row(&t, 1, " +------+");
    check_row(&t, 2, " |      |");
    check_row(&t, 3, " +------+");
    CHECK(!t.cursor_shown);
    text_wide_symbols(false);
    check_terminal(&t);
    fake_free(&t);
    screen_free(&s);
}

/* Use the same sequence on all three systems, independent of the C library's rand(). */
static uint32_t seed;

static int pick(int limit)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return (int)(seed % (uint32_t)limit);
}

static void draw_something(Screen *s)
{
    static const char *const words[] = {
        "Hello!", "中文，測試。", "x😺y", "👍🏽", ("A\xcc\x81" "b"), "─╭│", "👩‍💻", " ",
        "字\xcc\x81", "🎲 😀 中文", "→…", "あいう", "a\n\tb", "\xcc\x81", "e\xcc\x88!"
    };
    Area part;
    part.x = pick(s->width + 8) - 4;
    part.y = pick(s->height + 4) - 2;
    part.width = pick(s->width + 6);
    part.height = pick(s->height + 4);
    int look = pick(COLOR_COUNT);
    switch (pick(16)) {
    case 0:
        screen_clip(s, part);
        break;
    case 1:
        screen_clip(s, (Area){0, 0, s->width, s->height});
        break;
    case 2:
    case 3:
        screen_fill(s, part, look);
        break;
    case 4:
    case 5:
        screen_box(s, part, look);
        break;
    case 6:
        screen_fade(s);
        break;
    case 7:
        screen_caret(s, part.x, part.y);
        break;
    default: {
        const char *text = words[pick((int)(sizeof(words) / sizeof(*words)))];
        look |= pick(2) ? LOOK_BOLD : 0;
        look |= pick(2) ? LOOK_UNDER : 0;
        if (pick(3) == 0) {
            screen_right(s, part.x, part.y, text, look);
        } else {
            screen_text(s, part.x, part.y, text, look);
        }
        break;
    }
    }
}

static bool same_picture(const FakeTerminal *a, const FakeTerminal *b)
{
    if (a->width != b->width || a->height != b->height
        || a->cursor_x != b->cursor_x || a->cursor_y != b->cursor_y
        || a->cursor_shown != b->cursor_shown || a->scrolls != 0 || b->scrolls != 0) {
        return false;
    }
    Buffer first = {0};
    Buffer second = {0};
    fake_text(a, &first);
    fake_text(b, &second);
    bool same = strcmp(first.data, second.data) == 0;
    if (!same) {
        CHECK_TEXT(first.data, second.data);
    }
    buffer_free(&first);
    buffer_free(&second);
    for (int y = 0; y < a->height; y++) {
        for (int x = 0; x < a->width; x++) {
            FakeLook p = fake_look(a, x, y);
            FakeLook q = fake_look(b, x, y);
            if (p.fg != q.fg || p.bg != q.bg || p.bold != q.bold || p.dim != q.dim
                || p.reverse != q.reverse || p.under != q.under || p.fg_rgb != q.fg_rgb
                || p.bg_rgb != q.bg_rgb) {
                fprintf(stderr, "Different looks at (%d, %d)\n", x, y);
                return false;
            }
        }
    }
    return same;
}

static void draw_frame(Screen *s, int frame)
{
    if (frame % 17 == 0) {
        int width = 1 + pick(83);
        int height = 1 + pick(25);
        screen_clear(s, width, height);
    } else if (pick(3) == 0) {
        screen_clear(s, s->width, s->height);
    }
    int steps = 1 + pick(30);
    for (int i = 0; i < steps; i++) {
        draw_something(s);
    }
}

static void test_changes(Colors colors)
{
    Screen s, reference;
    FakeTerminal changes, whole;
    screen_start(&s, colors);
    screen_start(&reference, colors);
    fake_start(&changes, 30, 10);
    fake_start(&whole, 30, 10);
    write_text(&changes, "\x1b[?1049h\x1b[?7l");
    write_text(&whole, "\x1b[?1049h");
    seed = 0x576f7264;
    for (int frame = 0; frame < 500; frame++) {
        /* Replay the same changes without disturbing the record of what was sent. */
        uint32_t start = seed;
        draw_frame(&s, frame);
        seed = start;
        draw_frame(&reference, frame);
        fake_resize(&changes, s.width, s.height);
        fake_resize(&whole, reference.width, reference.height);
        send_picture(&s, &changes);
        size_t before = changes.bytes;
        send_picture(&s, &changes);
        CHECK(changes.bytes == before);
        screen_forget(&reference);
        size_t painted = whole.painted;
        send_picture(&reference, &whole);
        CHECK(whole.painted - painted == (size_t)s.width * (size_t)s.height);
        if (changes.problems || whole.problems || !same_picture(&changes, &whole)) {
            fprintf(stderr, "Frame %d with color mode %d (%d x %d)\n", frame, (int)colors,
                    s.width, s.height);
            CHECK(false);
            break;
        }
        check_terminal(&changes);
        check_terminal(&whole);
    }
    CHECK(changes.bytes < whole.bytes);
    check_terminal(&changes);
    check_terminal(&whole);
    fake_free(&changes);
    fake_free(&whole);
    screen_free(&s);
    screen_free(&reference);
}

int main(void)
{
    test_terminal();
    test_bad_output();
    test_send();
    test_clipping();
    test_characters();
    test_box_and_zones();
    static const Colors modes[] = {COLORS_NONE, COLORS_256, COLORS_RGB};
    for (size_t i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
        test_colors(modes[i]);
        test_changes(modes[i]);
    }
    return check_failures != 0;
}
