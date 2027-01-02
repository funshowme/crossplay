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
    int warning = 0;
    int words = 0;
    CHECK(fake_find(&window, "提醒", NULL, &warning)
          && fake_find(&window, "從下一次回答", NULL, &words) && words < warning);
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
                    CHECK(!fake_has_chinese(&window));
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

/* Whoever is answering already has the new name here, although it counts only later. */
static void test_speaker_name(void)
{
    begin(100, 30);
    room.speaker = 0;
    room.pending = room.team.members[0];
    room.pending.name = "名字很長很長的小愛";
    look();
    CHECK(visible("名字很長很長的小愛"));
    end();
}

/* Crossplay cannot limit programs of the user's own, so there is nothing to choose. */
static void test_custom_only(void)
{
    begin(100, 30);
    for (int i = 0; i < 4; i++) {
        room.team.members[i].ai = ai_find("custom");
        room.team.members[i].command = "echo hi";
        room.team.members[i].can = CAN_READ;
    }
    allow_open(&allow, &room);
    look();
    for (int line = 0; line <= 4; line++) {
        CHECK(visible("由各自的指令決定") && visible("由它的指令決定"));
        CHECK(press(KEY_RIGHT) == ALLOW_NOTHING && press(KEY_LEFT) == ALLOW_NOTHING);
        CHECK(press(KEY_RIGHT) == ALLOW_NOTHING);
        for (int i = 0; i < 4; i++) {
            CHECK(allow.can[i] == CAN_READ);
        }
        CHECK(press(KEY_DOWN) == ALLOW_NOTHING);
    }
    CHECK(!visible("提醒"));
    /* But the backup of such a program may be an AI that can do more than chat. */
    room.team.members[1].backup = ai_find("gemini");
    look();
    CHECK(visible("提醒：沒辦法保證會照這個權限做：阿德。"));
    end();
}

static bool button(const char *text)
{
    return fake_button(&window, &screen, text) >= 0;
}

static bool find_member(const char *name, int *x, int *y)
{
    Buffer text = {0};
    buffer_format(&text, "● %s", name);
    bool found = fake_find(&window, text.data, x, y);
    buffer_free(&text);
    return found;
}

/* Everything that always has to be there, also when the window is too small for all of it. */
static void check_eight(void)
{
    int left = 0, top = 0, right = 0, bottom = 0;
    CHECK(fake_box(&window, &left, &top, &right, &bottom));
    CHECK(visible(T("每個角色的權限", "What everybody may do")));
    CHECK(button(T("存檔", "Save")) && button(T("取消", "Cancel")));
    CHECK(!lang_english || !fake_has_chinese(&window));
    int lines = visible(T("全部的人", "Everybody"));
    for (size_t i = 0; i < room.team.count; i++) {
        lines += find_member(room.team.members[i].name, NULL, NULL);
    }
    CHECK(lines >= 3);
}

/* The largest team in the smallest window. */
static void test_eight(void)
{
    static char *const zh[] = {
        "小艾", "阿德", "小吉", "阿碼", "小明", "小華", "小美", "小強"
    };
    static char *const en[] = {"Kay", "Ade", "Gigi", "Ama", "Ming", "Hua", "May", "Jon"};
    static char *const long_names[] = {
        "AlphaOne01", "BravoTwo02", "CharlieT03", "DeltaFou04", "EchoFive05", "FoxtrotS06",
        "GolfSeve07", "HotelEig08"
    };
    for (int language = 0; language < 2; language++) {
        lang_english = language != 0;
        begin(40, 12);
        room.team.count = 8;
        for (int i = 0; i < 8; i++) {
            room.team.members[i] = (Member){.name = lang_english ? en[i] : zh[i],
                                            .ai = ai_find("claude"), .can = CAN_RUN};
        }
        allow_open(&allow, &room);
        look();
        check_eight();
        for (int i = 0; i < 8; i++) {
            CHECK(press(KEY_DOWN) == ALLOW_NOTHING);
            check_eight();
            int x = 0;
            int y = 0;
            CHECK(find_member(room.team.members[i].name, &x, &y));
            CHECK(fake_look(&window, x + 2, y).bg != fake_look(&window, x + 2, 0).bg);
        }
        for (int i = 0; i < 8; i++) {
            room.team.members[i].ai = ai_find("opencode");
        }
        allow_open(&allow, &room);
        look();
        check_eight();
        CHECK(visible(T("提醒", "Careful")));
        end();

        /* Both warnings fit, also with the names of two characters. */
        begin(40, 12);
        room.team.members[2].name = lang_english ? "Gigi" : "小吉";
        room.team.members[3] = (Member){.name = lang_english ? "Ama" : "阿碼",
                                        .ai = ai_find("gemini"), .can = CAN_READ};
        allow_open(&allow, &room);
        look();
        CHECK(visible(T("提醒：執行指令前", "Careful: commands may run")));
        CHECK(visible(T("小吉。", "Gigi.")));
        CHECK(visible(T("提醒：沒辦法保證", "Careful: nobody can guarantee")));
        CHECK(visible(T("阿碼。", "Ama.")));
        CHECK(!visible(T("從下一次", "This counts")));      /* there is no room for all of it */
        end();

        /* There may be no room for eight long names, but what matters is before them. */
        begin(40, 12);
        room.team.count = 8;
        for (int i = 0; i < 8; i++) {
            room.team.members[i] = (Member){.name = long_names[i], .ai = ai_find("gemini")};
        }
        allow_open(&allow, &room);
        look();
        CHECK(visible(T("提醒：沒辦法保證", "Careful: nobody can guarantee")));
        CHECK(button(T("存檔", "Save")) && button(T("取消", "Cancel")));
        end();
    }
    lang_english = false;
}

/* Even in the smallest window nobody misses one of the two warnings. When there is no room for
   all the names, it says how many there are. */
static void test_both_warnings(void)
{
    static const struct {
        bool english;
        size_t count;           /* half of them may run commands */
        char *name;
        const char *who;
    } cases[] = {
        {false, 8, "小艾", "小艾、小艾、小艾、小艾。"},
        {false, 8, "一個名字很長很長的角色", "4 位。"},
        {true, 8, "Kay", "Kay and 3 more."},
        {true, 8, "Somebody Long", "4 characters."},
        {true, 2, "A Very Long Name Indeed", "1 character."},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        lang_english = cases[i].english;
        begin(40, 12);
        allow_free(&allow);
        room.team.count = cases[i].count;
        for (size_t k = 0; k < cases[i].count; k++) {
            room.team.members[k] = (Member){
                .name = cases[i].name, .ai = ai_find("gemini"),
                .can = k < cases[i].count / 2 ? CAN_RUN : CAN_READ
            };
        }
        allow_open(&allow, &room);
        look();
        CHECK(visible(lang_english ? "without a check" : "執行指令前可能不會檢查")
              && visible(lang_english ? "nobody can guarantee" : "沒辦法保證"));
        CHECK(visible(cases[i].who));
        CHECK(visible(lang_english ? "Everybody" : "全部的人")
              && visible(lang_english ? "Save" : "存檔"));
        end();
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
    test_speaker_name();
    test_custom_only();
    test_eight();
    test_both_warnings();
    return check_failures != 0;
}
