/* Checks the table that makes or changes a character, through a fake terminal. */

#include "check.h"
#include "fake_terminal.h"
#include "form.h"
#include "lang.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static const char *mock;        /* a program that can stand for every AI */
static Team team;
static Form form;
static Screen screen;
static FakeTerminal window;

/* Draws the table, and then "window" has what a human would see. */
static void look(void)
{
    Buffer out = {0};
    screen_clear(&screen, window.width, window.height);
    form_draw(&form, &screen, "/project");
    screen_send(&screen, &out);
    fake_write(&window, out.data, out.size);
    buffer_free(&out);
    CHECK_TEXT(window.problem, "");
}

/* Only these AIs are installed, for example "claude codex". */
static void install(const char *ids)
{
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ais[i].variable != NULL) {
            process_setenv(ais[i].variable, strstr(ids, ais[i].id) != NULL
                           ? mock : "crossplay-no-such-program");
        }
    }
}

/* Opens the table in a window of this size. For a new character it starts with these values.
   FORM_CHANGE changes the second one of the team. */
static void begin(FormKind kind, int width, int height)
{
    static const Member fresh = {.name = "小明", .role = "設計師", .persona = "把畫面整理清楚"};
    team = (Team){.me = "Sam", .count = 2, .members = {
        {.name = "小艾", .role = "產品經理", .ai = ai_find("claude"), .can = CAN_READ},
        {.name = "阿德", .role = "工程師", .persona = "動手派", .ai = ai_find("codex"),
         .model = "gpt-9", .backup = ai_find("agy"), .can = CAN_EDIT}
    }};
    Member member = kind == FORM_CHANGE ? team.members[1] : fresh;
    if (kind == FORM_NEW) {
        member.ai = ai_find("claude");
        member.backup = ai_find("agy");
        member.can = CAN_RUN;
    }
    install("claude codex agy opencode");
    fake_start(&window, width, height);
    screen_start(&screen, COLORS_RGB);
    form_open(&form, kind, &team, 1, kind == FORM_ME ? NULL : &member);
    look();
}

static void end(void)
{
    form_free(&form);
    screen_free(&screen);
    fake_free(&window);
}

static bool visible(const char *text)
{
    return fake_find(&window, text, NULL, NULL);
}

static FormChoice press(KeyKind kind)
{
    FormChoice choice = form_key(&form, &(Key){.kind = kind}, false);
    look();
    return choice;
}

/* Types a text, one character after the other. */
static void type(const char *text)
{
    while (*text != '\0') {
        size_t length = (size_t)text_glyph(text).bytes;
        form_key(&form, &(Key){.kind = KEY_TEXT, .text = text, .length = length}, false);
        text += length;
    }
    look();
}

/* Goes to a line of the table with the arrow keys. */
static void go_to(Line line)
{
    for (int i = 0; i < 12 && form.line != line; i++) {
        press(KEY_DOWN);
    }
    CHECK(form.line == line);
}

/* Clicks on the first place with this text. */
static FormChoice click(const char *text)
{
    int x = 0;
    int y = 0;
    CHECK(fake_find(&window, text, &x, &y));
    FormChoice choice = form_click(&form, screen_touched(&screen, x, y));
    look();
    return choice;
}

static void test_new(void)
{
    begin(FORM_NEW, 100, 30);
    CHECK(visible("新角色") && visible("名字    小明") && visible("存檔後，這個角色在"));
    CHECK(visible("可以改檔案和執行指令") && !visible("移除"));
    CHECK(press(KEY_ENTER) == FORM_SAVE);
    Member member;
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.name, "小明");
    CHECK_TEXT(member.role, "設計師");
    CHECK(member.ai == ai_find("claude") && member.can == CAN_RUN && member.model == NULL);
    member_free(&member);
    CHECK(press(KEY_ESCAPE) == FORM_CANCEL);
    end();
}

static void test_typing(void)
{
    begin(FORM_NEW, 100, 30);
    press(KEY_DELETE_BEFORE);
    type("小 華");
    CHECK(visible("名字    小 華"));
    Member member;
    CHECK(!form_finish(&form, &member));
    look();
    CHECK(visible("名字裡不能有空格") && form.line == LINE_NAME);
    go_to(LINE_AI);
    press(KEY_RIGHT);
    CHECK(visible("Codex 自己的預設"));
    CHECK(click("取消") == FORM_CANCEL);
    end();
}

/* test_form MOCK */
int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    mock = argv[1];
    lang_english = false;
    test_new();
    test_typing();
    return check_failures != 0;
}
