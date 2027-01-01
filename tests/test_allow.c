/* Checks the table for what everybody may do, through a fake terminal. */

#include "allow.h"
#include "check.h"
#include "fake_terminal.h"
#include "lang.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static Room room;
static Allow allow;
static Screen screen;
static FakeTerminal window;

/* Draws the table, and then "window" has what a human would see. */
static void look(void)
{
    Buffer out = {0};
    screen_clear(&screen, window.width, window.height);
    allow_draw(&allow, &screen, &room);
    screen_send(&screen, &out);
    fake_write(&window, out.data, out.size);
    buffer_free(&out);
    CHECK_TEXT(window.problem, "");
}

/* Opens the table in a window of this size. The last character is a program of its own. */
static void begin(int width, int height)
{
    room = (Room){.speaker = -1, .team = {.me = "Sam", .count = 4, .members = {
        {.name = "小艾", .role = "產品經理", .ai = ai_find("claude"), .can = CAN_READ},
        {.name = "阿德", .role = "工程師", .ai = ai_find("codex"), .can = CAN_EDIT},
        {.name = "小吉", .role = "測試員", .ai = ai_find("opencode"), .can = CAN_RUN},
        {.name = "阿碼", .role = "設計師", .ai = ai_find("custom"), .command = "echo hi"}
    }}};
    fake_start(&window, width, height);
    screen_start(&screen, COLORS_RGB);
    allow_open(&allow, &room);
    look();
}

static void end(void)
{
    allow_free(&allow);
    screen_free(&screen);
    fake_free(&window);
}

static bool visible(const char *text)
{
    return fake_find(&window, text, NULL, NULL);
}

/* Whether the screen has a Chinese letter or mark. */
static bool has_chinese(void)
{
    Buffer text = {0};
    fake_text(&window, &text);
    bool found = false;
    for (size_t i = 0; i < text.size && !found;) {
        Glyph glyph = text_glyph(text.data + i);
        found = (glyph.code >= 0x3000 && glyph.code <= 0x9fff)
            || (glyph.code >= 0xff00 && glyph.code <= 0xffef);
        i += (size_t)glyph.bytes;
    }
    buffer_free(&text);
    return found;
}

static AllowChoice press(KeyKind key)
{
    AllowChoice choice = allow_key(&allow, &room, key);
    look();
    return choice;
}

/* Clicks on the first place with this text. */
static AllowChoice click(const char *text)
{
    int x = 0;
    int y = 0;
    CHECK(fake_find(&window, text, &x, &y));
    AllowChoice choice = allow_click(&allow, &room, screen_touched(&screen, x, y));
    look();
    return choice;
}

static void test_one(void)
{
    begin(100, 30);
    CHECK(visible("每個角色的權限") && visible("全部的人   只能看檔案   可以改檔案"));
    CHECK(press(KEY_DOWN) == ALLOW_NOTHING && press(KEY_RIGHT) == ALLOW_NOTHING);
    /* Only the first character changed. */
    CHECK(allow.can[0] == CAN_EDIT && allow.can[1] == CAN_EDIT && allow.can[2] == CAN_RUN);
    CHECK(click("取消") == ALLOW_CANCEL);
    end();
}

/* Everybody changes together, but nothing can limit a program of its own. */
static void test_everybody(void)
{
    begin(60, 20);
    CHECK(visible("全部的人") && visible("各自不同"));
    for (int i = 0; i < 3; i++) {
        CHECK(press(KEY_RIGHT) == ALLOW_NOTHING);
        CHECK(allow.can[0] == CAN_RUN && allow.can[1] == CAN_RUN && allow.can[2] == CAN_RUN);
        CHECK(allow.can[3] == CAN_READ && visible("可以改檔案和執行指令"));
    }
    CHECK(press(KEY_LEFT) == ALLOW_NOTHING);
    CHECK(allow.can[0] == CAN_EDIT && allow.can[1] == CAN_EDIT && allow.can[2] == CAN_EDIT);
    CHECK(allow.can[3] == CAN_READ);
    CHECK(visible("可以改檔案") && !visible("可以改檔案和執行指令"));
    end();
}

/* The first and last rights do not go further. */
static void test_ends(void)
{
    begin(100, 30);
    CHECK(press(KEY_DOWN) == ALLOW_NOTHING && allow.line == 1);
    CHECK(allow.can[0] == CAN_READ && press(KEY_LEFT) == ALLOW_NOTHING);
    CHECK(allow.can[0] == CAN_READ && visible("小艾"));
    CHECK(press(KEY_DOWN) == ALLOW_NOTHING && press(KEY_DOWN) == ALLOW_NOTHING);
    CHECK(allow.line == 3 && allow.can[2] == CAN_RUN && press(KEY_RIGHT) == ALLOW_NOTHING);
    CHECK(allow.can[2] == CAN_RUN && visible("小吉"));
    end();
}

/* Enter, escape and the two buttons answer as they should. */
static void test_answers(void)
{
    begin(100, 30);
    CHECK(press(KEY_ENTER) == ALLOW_SAVE);
    CHECK(press(KEY_ESCAPE) == ALLOW_CANCEL && press(KEY_INTERRUPT) == ALLOW_CANCEL);
    for (int i = 0; i < 5; i++) {
        CHECK(press(KEY_DOWN) == ALLOW_NOTHING);
    }
    CHECK(allow.line == 5 && visible("存檔") && visible("取消"));
    CHECK(press(KEY_RIGHT) == ALLOW_NOTHING && press(KEY_ENTER) == ALLOW_CANCEL);
    CHECK(press(KEY_LEFT) == ALLOW_NOTHING && press(KEY_ENTER) == ALLOW_SAVE);
    /* Away from the buttons, Enter always saves. */
    CHECK(press(KEY_RIGHT) == ALLOW_NOTHING && press(KEY_DOWN) == ALLOW_NOTHING);
    CHECK(allow.line == 0 && press(KEY_ENTER) == ALLOW_SAVE);
    end();
}

/* Clicking picks a line, a right and a button. */
static void test_mouse(void)
{
    begin(100, 30);
    CHECK(click("阿德") == ALLOW_NOTHING && allow.line == 2);
    CHECK(press(KEY_DOWN) == ALLOW_NOTHING && allow.line == 3);
    CHECK(press(KEY_LEFT) == ALLOW_NOTHING && allow.can[2] == CAN_EDIT);
    CHECK(click("阿德") == ALLOW_NOTHING && allow.line == 2);
    CHECK(click("可以改檔案和執行指令") == ALLOW_NOTHING);
    CHECK(allow.can[0] == CAN_READ && allow.can[1] == CAN_RUN && allow.can[2] == CAN_EDIT);
    CHECK(allow.can[3] == CAN_READ);
    CHECK(click("存檔") == ALLOW_SAVE);
    end();
}

/* The table warns about OpenCode while it may run commands, because it does not check them. */
static void test_warning(void)
{
    begin(100, 30);
    CHECK(visible("提醒") && visible("小吉"));
    for (int i = 0; i < 3; i++) {
        CHECK(press(KEY_DOWN) == ALLOW_NOTHING);
    }
    CHECK(allow.line == 3 && press(KEY_LEFT) == ALLOW_NOTHING);
    CHECK(allow.can[2] == CAN_EDIT && !visible("提醒"));
    CHECK(visible("由它的指令決定"));
    end();
}

/* Every window shows the picked line and Save, and English has no Chinese. */
static void test_sizes(void)
{
    static const struct { int width; int height; } sizes[] = {
        {40, 12}, {50, 14}, {78, 24}, {120, 34}
    };
    static char *const zh[] = {"全部的人", "小艾", "阿德", "小吉", "阿碼"};
    static char *const en[] = {"Everybody", "Kay", "Ade", "Gigi", "Ama"};
    for (int language = 0; language < 2; language++) {
        lang_english = language != 0;
        char *const *names = language == 0 ? zh : en;
        for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
            begin(sizes[i].width, sizes[i].height);
            if (language != 0) {
                for (int member = 0; member < 4; member++) {
                    room.team.members[member].name = names[member + 1];
                }
                look();
            }
            for (int line = 0; line <= 5; line++) {
                CHECK(allow.line == (size_t)line && visible(language == 0 ? "存檔" : "Save"));
                if (line < 5) {
                    CHECK(visible(names[line]));
                }
                if (language != 0) {
                    CHECK(!has_chinese());
                }
                if (line < 5) {
                    CHECK(press(KEY_DOWN) == ALLOW_NOTHING);
                }
            }
            end();
        }
    }
    lang_english = false;
}

int main(void)
{
    lang_english = false;
    test_one();
    test_everybody();
    test_ends();
    test_answers();
    test_mouse();
    test_warning();
    test_sizes();
    return check_failures != 0;
}
