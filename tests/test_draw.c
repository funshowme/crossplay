/* Checks the small drawing helpers, through a fake terminal. */

#include "check.h"
#include "draw.h"
#include "fake_terminal.h"
#include "lang.h"
#include "process.h"
#include "text.h"

#include <stdint.h>
#include <string.h>

static Screen screen;
static FakeTerminal window;

/* Starts an empty screen of this size. */
static void begin(int width, int height)
{
    fake_start(&window, width, height);
    screen_start(&screen, COLORS_RGB);
    screen_clear(&screen, width, height);
}

static void end(void)
{
    screen_free(&screen);
    fake_free(&window);
}

/* Sends the picture to the terminal. */
static void look(void)
{
    Buffer out = {0};
    screen_send(&screen, &out);
    fake_write(&window, out.data, out.size);
    buffer_free(&out);
    CHECK_TEXT(window.problem, "");
}

static bool visible(const char *text)
{
    return fake_find(&window, text, NULL, NULL);
}

static void check_row(int y, const char *expected)
{
    Buffer row = {0};
    fake_row(&window, y, &row);
    CHECK_TEXT(buffer_string(&row), expected);
    buffer_free(&row);
}

/* The home folder becomes ~, and long paths keep the end. */
static void test_path(void)
{
#ifdef _WIN32
    const char *home = "C:\\Users\\Sam";
    const char *inside = "C:\\Users\\Sam\\work";
    const char *similar = "C:\\Users\\Sam-other";
    const char *short_inside = "~\\work";
    process_setenv("USERPROFILE", home);
#else
    const char *home = "/home/sam";
    const char *inside = "/home/sam/work";
    const char *similar = "/home/sam-other";
    const char *short_inside = "~/work";
    process_setenv("HOME", home);
#endif
    Buffer out = {0};
    draw_path(&out, inside, 40);
    CHECK_TEXT(buffer_string(&out), short_inside);
    buffer_clear(&out);
    draw_path(&out, home, 40);
    CHECK_TEXT(buffer_string(&out), "~");
    buffer_clear(&out);
    draw_path(&out, similar, 40);
    CHECK_TEXT(buffer_string(&out), similar);

    static const char long_path[] = "/first/second/third/fourth/fifth/project";
    buffer_clear(&out);
    draw_path(&out, long_path, 18);
    CHECK(out.size >= strlen("…") && strncmp(out.data, "…", strlen("…")) == 0);
    CHECK(text_width(out.data, out.size) <= 18);
    size_t tail = strlen("project");
    CHECK(out.size >= tail && strcmp(out.data + out.size - tail, "project") == 0);

    buffer_clear(&out);
    draw_path(&out, "/資料夾/很長的專案名稱", 10);
    CHECK(text_width(out.data, out.size) <= 10);
    CHECK(out.size >= strlen("名稱")
          && strcmp(out.data + out.size - strlen("名稱"), "名稱") == 0);
    for (size_t i = 0; i < out.size;) {
        Glyph glyph = text_glyph(out.data + i);
        CHECK(glyph.code != 0xfffd);
        i += (size_t)glyph.bytes;
    }

    buffer_clear(&out);
    draw_path(&out, inside, 0);
    CHECK(out.size == 0);
    buffer_clear(&out);
    draw_path(&out, long_path, 1);
    CHECK_TEXT(buffer_string(&out), "…");
    buffer_free(&out);
}

/* Durations show seconds below a minute, and minutes with seconds above it. */
static void test_duration(void)
{
    static const struct {
        uint64_t milliseconds;
        const char *chinese;
        const char *english;
    } cases[] = {
        {0, "0 秒", "0 s"},
        {999, "0 秒", "0 s"},
        {59999, "59 秒", "59 s"},
        {60000, "1 分 00 秒", "1 min 00 s"},
        {61000, "1 分 01 秒", "1 min 01 s"},
        {3599000, "59 分 59 秒", "59 min 59 s"}
    };
    for (int language = 0; language < 2; language++) {
        lang_english = language != 0;
        for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
            Buffer out = {0};
            draw_duration(&out, cases[i].milliseconds);
            CHECK_TEXT(buffer_string(&out),
                       language == 0 ? cases[i].chinese : cases[i].english);
            buffer_free(&out);
        }
    }
    lang_english = false;
}

/* Text that fits is whole; text that does not ends with an ellipsis. */
static void test_fit(void)
{
    begin(20, 3);
    int after = draw_fit(&screen, 2, 1, 10, "中文abc", COLOR_TEXT);
    look();
    CHECK(after == 9);
    CHECK(visible("中文abc"));
    end();

    begin(20, 3);
    after = draw_fit(&screen, 1, 0, 6, "中文abc", COLOR_TEXT);
    look();
    CHECK(after == 7);
    CHECK(visible("中文a…"));
    end();

    begin(20, 3);
    for (int columns = 0; columns >= -2; columns--) {
        CHECK(draw_fit(&screen, 4, 1, columns, "abc", COLOR_TEXT) == 4);
    }
    look();
    check_row(1, "");
    CHECK(!visible("abc"));
    end();
}

/* Returns what was drawn at the first place with this text. */
static int touched(const char *text)
{
    int x = 0;
    int y = 0;
    CHECK(fake_find(&window, text, &x, &y));
    return screen_touched(&screen, x, y);
}

/* Choices fit side by side, or show one between arrows, and may be clicked. */
static void test_choices(void)
{
    static const char *const labels[] = {"Red", "Green", "Blue", "Mixed"};
    begin(30, 3);
    draw_choices(&screen, 1, 1, 25, labels, 3, 1, 20);
    look();
    CHECK(visible("Red") && visible("Green") && visible("Blue"));
    CHECK(touched("Red") == 20 && touched("Green") == 21 && touched("Blue") == 22);
    end();

    begin(20, 3);
    draw_choices(&screen, 0, 1, 15, labels, 3, 1, 30);
    look();
    CHECK(visible("Green") && visible("<") && visible(">"));
    CHECK(!visible("Red") && !visible("Blue"));
    CHECK(touched("<") == 30 && touched(">") == 32);
    end();

    begin(20, 3);
    draw_choices(&screen, 0, 1, 15, labels, 3, 0, 30);
    look();
    CHECK(visible("Red") && !visible("<") && visible(">"));
    CHECK(touched(">") == 31);
    end();

    begin(20, 3);
    draw_choices(&screen, 0, 1, 15, labels, 3, 2, 30);
    look();
    CHECK(visible("Blue") && visible("<") && !visible(">"));
    CHECK(touched("<") == 31);
    end();

    begin(20, 3);
    draw_choices(&screen, 0, 1, 15, labels, 3, 3, 40);
    look();
    CHECK(visible("Mixed") && !visible("Red"));
    end();
}

/* Key hints that fit are shown whole, and only ones with a what can be clicked. */
static void test_keys(void)
{
    static const KeyHint hints[] = {
        {"A", "one", 7},
        {"B", "two", -1},
        {"Third", "cut", 9}
    };
    begin(30, 3);
    draw_keys(&screen, 0, 1, 22, hints, 3);
    look();
    check_row(1, "A one   B two");
    CHECK(touched("A") == 7);
    CHECK(touched("B") == -1);
    CHECK(screen_touched(&screen, 16, 1) == -1);
    end();
}

/* A button shows its label, and brackets mark it when there are no colors. */
static void test_button(void)
{
    fake_start(&window, 20, 3);
    screen_start(&screen, COLORS_NONE);
    screen_clear(&screen, 20, 3);
    int after = draw_button(&screen, 1, 1, "Save", COLOR_SOFT, false, 9);
    look();
    check_row(1, " [ Save ]");
    CHECK(after == 9 && visible("Save"));
    end();

    fake_start(&window, 20, 3);
    screen_start(&screen, COLORS_NONE);
    screen_clear(&screen, 20, 3);
    draw_button(&screen, 0, 1, "Save", COLOR_SOFT, true, 9);
    look();
    CHECK(visible("Save") && !visible("[") && !visible("]"));
    end();

    begin(20, 3);
    draw_button(&screen, 0, 1, "Save", COLOR_SOFT, false, 9);
    look();
    CHECK(visible("Save") && !visible("[") && !visible("]"));
    end();
}

/* A popup has a frame and title, and a long title is cut inside the frame. */
static void test_popup(void)
{
    begin(30, 10);
    draw_popup(&screen, (Area){2, 2, 16, 5}, "Title");
    look();
    int x = 0;
    int y = 0;
    CHECK(fake_find(&window, "╭", &x, &y) && x == 2 && y == 2);
    CHECK(fake_find(&window, "╮", &x, &y) && x == 17 && y == 2);
    CHECK(fake_find(&window, "╰", &x, &y) && x == 2 && y == 6);
    CHECK(fake_find(&window, "╯", &x, &y) && x == 17 && y == 6);
    CHECK(visible("Title"));
    end();

    begin(30, 5);
    Area area = {3, 1, 14, 4};
    draw_popup(&screen, area, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    look();
    CHECK(visible("ABCDEFG…") && !visible("H"));
    Buffer row = {0};
    fake_row(&window, area.y, &row);
    CHECK(text_width(buffer_string(&row), row.size) <= area.x + area.width);
    buffer_free(&row);
    end();
}

/* Only whole paragraphs, but always the first one. */
static void test_paragraphs(void)
{
    static const Paragraph texts[] = {
        {"", COLOR_TEXT}, {"one two", COLOR_TEXT}, {"three four five", COLOR_DIM}, {"six", COLOR_BAD}
    };
    CHECK(draw_paragraphs(NULL, 0, 0, 7, 99, texts, 4) == 5);
    begin(20, 5);
    CHECK(draw_paragraphs(&screen, 1, 0, 7, 3, texts, 4) == 2);
    look();
    check_row(0, " one two");
    check_row(1, " six");
    check_row(2, "");
    end();
    begin(20, 5);
    CHECK(draw_paragraphs(&screen, 0, 1, 7, 1, texts + 2, 2) == 3);
    look();
    check_row(1, "three");
    check_row(3, "five");
    CHECK(!visible("six"));
    end();
}

int main(void)
{
    lang_english = false;
    test_path();
    test_duration();
    test_fit();
    test_choices();
    test_keys();
    test_button();
    test_popup();
    test_paragraphs();
    return check_failures != 0;
}
