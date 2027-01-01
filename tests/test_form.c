/* Checks the table that makes or changes a character, through a fake terminal. */

#include "check.h"
#include "fake_path.h"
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
    const Member fresh = {.name = T("小明", "Ming"), .role = T("設計師", "Designer"),
                          .persona = T("把畫面整理清楚", "Keep it clear")};
    team = (Team){.me = "Sam", .count = 2, .members = {
        {.name = T("小艾", "Kay"), .role = T("產品經理", "Product manager"),
         .ai = ai_find("claude"), .can = CAN_READ},
        {.name = T("阿德", "Ade"), .role = T("工程師", "Engineer"),
         .persona = T("動手派", "Hands on"), .ai = ai_find("codex"),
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

/* Opens the table for somebody of the team that the test made. */
static void open_member(size_t index, const char *installed)
{
    install(installed);
    fake_start(&window, 100, 30);
    screen_start(&screen, COLORS_RGB);
    form_open(&form, FORM_CHANGE, &team, index, &team.members[index]);
    look();
}

static void set_three(void)
{
    team = (Team){.me = "Sam", .count = 3, .members = {
        {.name = "甲", .role = "一", .ai = ai_find("claude"), .can = CAN_READ},
        {.name = "乙", .role = "二", .ai = ai_find("agy"), .can = CAN_EDIT},
        {.name = "丙", .role = "三", .ai = ai_find("codex"), .can = CAN_RUN}
    }};
}

/* Starts a new custom character and leaves the form on its command line. */
static void begin_custom(void)
{
    begin(FORM_NEW, 100, 30);
    go_to(LINE_AI);
    while (form.member.ai != ai_find("custom")) {
        CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    }
    Member member;
    CHECK(!form_finish(&form, &member));
    look();
    CHECK(form.line == LINE_COMMAND);
}

/* A backup that is not installed here stays, and it is still in the list. */
static void test_missing_backup(void)
{
    team = (Team){.me = "Sam", .count = 1, .members = {
        {.name = "阿德", .role = "工程師", .ai = ai_find("claude"),
         .backup = ai_find("codex"), .can = CAN_READ}
    }};
    open_member(0, "claude agy opencode");
    go_to(LINE_BACKUP);
    CHECK(visible("Codex"));
    type(" ");
    CHECK(form.listing);
    CHECK(visible("Codex"));
    CHECK(press(KEY_ESCAPE) == FORM_NOTHING && !form.listing);
    Member member;
    CHECK(form_finish(&form, &member));
    CHECK(member.backup == ai_find("codex"));
    member_free(&member);
    end();
}

/* Somebody else is gone while the table is open. */
static void test_left(void)
{
    set_three();
    open_member(2, "claude codex agy opencode");
    CHECK(form.index == 2);
    team.members[0] = team.members[1];
    team.members[1] = team.members[2];
    team.count = 2;
    form_left(&form, 0);
    CHECK(form.index == 1);
    end();

    begin(FORM_CHANGE, 100, 30);
    go_to(LINE_BUTTONS);
    CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    CHECK(form.button == 2);
    team.members[0] = team.members[1];
    team.count = 1;
    form_left(&form, 0);
    look();
    CHECK(form.button == 1);
    CHECK(!visible("移除"));
    CHECK(press(KEY_ENTER) == FORM_CANCEL);
    end();

    set_three();
    open_member(2, "claude codex agy opencode");
    go_to(LINE_BUTTONS);
    CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    CHECK(press(KEY_ENTER) == FORM_NOTHING && form.sure);
    CHECK(visible("確定移除"));
    team.members[0] = team.members[1];
    team.members[1] = team.members[2];
    team.count = 2;
    form_left(&form, 0);
    look();
    CHECK(!form.sure && !visible("確定移除") && visible("移除"));
    end();
}

/* A command keeps its spaces. Letters that nobody can see are only kept where emoji need them. */
static void test_clean(void)
{
    Member member;
    begin_custom();
    type("  ./bot  --say  'a  b'  ");
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.command, "./bot  --say  'a  b'");
    CHECK(member.backup == NULL);
    member_free(&member);
    end();

    begin_custom();
    type("echo\xe2\x80\x8b hi");
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.command, "echo hi");
    member_free(&member);
    end();

    begin(FORM_NEW, 100, 30);
    press(KEY_DELETE_BEFORE);
    type("小\xe2\x80\x8b" "華");
    go_to(LINE_PERSONA);
    press(KEY_DELETE_BEFORE);
    type("a\xe2\x80\x8d" "b");
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.name, "小華");
    CHECK_TEXT(member.persona, "a\xe2\x80\x8d" "b");
    member_free(&member);
    end();
}

/* A pasted line break must not choose something from the list. */
static void test_pasted_list(void)
{
    begin(FORM_NEW, 100, 30);
    go_to(LINE_AI);
    type(" ");
    press(KEY_DOWN);
    CHECK(form.listing);
    CHECK(form_key(&form, &(Key){.kind = KEY_ENTER}, true) == FORM_NOTHING);
    CHECK(form.member.ai == ai_find("claude"));
    look();
    CHECK(form.listing && visible("打字可以找一家"));
    CHECK(press(KEY_ENTER) == FORM_NOTHING);
    CHECK(!form.listing && !visible("打字可以找一家"));
    CHECK(visible("Codex"));
    Member member;
    CHECK(form_finish(&form, &member));
    CHECK(member.ai == ai_find("codex"));
    member_free(&member);
    end();
}

static bool button(const char *text)
{
    return fake_button(&window, &screen, text) >= 0;
}

/* The smallest window, with an AI that needs a warning. */
static void check_small(FormKind kind)
{
    static const char *const zh[] = {"名字", "職務", "AI", "模型", "個性", "權限", "代打"};
    static const char *const en[] = {
        "Name", "Job", "AI", "Model", "Style", "Rights", "Backup"
    };
    begin(kind, 40, 12);
    go_to(LINE_AI);
    while (form.member.ai != ai_find("opencode")) {
        CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    }
    go_to(LINE_CAN);
    while (form.member.can != CAN_RUN) {
        CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    }
    int left = 0, top = 0, right = 0, bottom = 0;
    CHECK(fake_box(&window, &left, &top, &right, &bottom));
    CHECK(button(T("存檔", "Save")) && button(T("取消", "Cancel")));
    CHECK(kind == FORM_NEW || button(T("移除", "Remove")));
    int fields = 0;
    for (int i = 0; i < 7; i++) {
        int x = 0;
        fields += fake_find(&window, T(zh[i], en[i]), &x, NULL) && x == left + 3;
    }
    CHECK(fields >= 3);
    CHECK(!lang_english || !fake_has_chinese(&window));
    if (kind == FORM_CHANGE) {
        CHECK(click(T("移除", "Remove")) == FORM_NOTHING && form.sure);
        CHECK(fake_box(&window, &left, &top, &right, &bottom));
        CHECK(button(T("存檔", "Save")) && button(T("取消", "Cancel")));
        CHECK(button(T("確定", "Yes")) && !visible(T("確定移除", "Yes, remove")));
    }
    /* Not everything fits below the lines, so the warning comes first. */
    go_to(LINE_AI);
    while (form.member.ai != ai_find("gemini")) {
        CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    }
    go_to(LINE_CAN);
    while (form.member.can != CAN_READ) {
        CHECK(press(KEY_LEFT) == FORM_NOTHING);
    }
    CHECK(visible(T("提醒：Gemini CLI 這一家", "Careful: nobody can guarantee")));
    CHECK(visible(T("先問。", "may not ask first.")) && !visible(T("存檔後", "Once you save")));
    end();
}

static void test_small(void)
{
    CHECK(fake_install("gemini", mock));
    for (int language = 0; language < 2; language++) {
        lang_english = language != 0;
        check_small(FORM_NEW);
        check_small(FORM_CHANGE);
    }
    lang_english = false;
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

/* Wrong names are refused on the name line, and an unchanged one is kept. */
static void test_names(void)
{
    begin(FORM_NEW, 100, 30);
    static const char *const names[] = {"", "Sam", "小艾"};
    static const char *const reasons[] = {
        "名字不能是空的", "這是你自己的名字", "這個名字已經有人用了"
    };
    for (int i = 0; i < 3; i++) {
        press(KEY_DELETE_BEFORE);
        type(names[i]);
        Member member;
        CHECK(!form_finish(&form, &member));
        look();
        CHECK(form.line == LINE_NAME && visible(reasons[i]));
    }
    end();
    begin(FORM_CHANGE, 100, 30);
    Member member;
    CHECK(form_finish(&form, &member));
    const Member *old = &team.members[1];
    CHECK_TEXT(member.name, old->name);
    CHECK_TEXT(member.role, old->role);
    CHECK_TEXT(member.model, old->model);
    CHECK_TEXT(member.persona, old->persona);
    CHECK(member.backup == old->backup && member.can == old->can);
    member_free(&member);
    end();
}

/* Another AI does not know the model of the first one, and cannot be its own backup. */
static void test_ai(void)
{
    begin(FORM_CHANGE, 100, 30);
    go_to(LINE_AI);
    CHECK(press(KEY_RIGHT) == FORM_NOTHING && form.member.ai == ai_find("agy"));
    Member member;
    CHECK(form_finish(&form, &member));
    CHECK(member.ai == ai_find("agy") && member.model == NULL);
    CHECK(member.backup != NULL && member.backup != member.ai);
    member_free(&member);
    CHECK(press(KEY_LEFT) == FORM_NOTHING && form.member.ai == ai_find("codex"));
    end();
}

/* A backup chosen by the human stays empty when the AI changes. */
static void test_backup(void)
{
    begin(FORM_NEW, 100, 30);
    go_to(LINE_BACKUP);
    for (int i = 0; i < 6 && form.member.backup != NULL; i++) {
        CHECK(press(KEY_LEFT) == FORM_NOTHING);
    }
    CHECK(form.member.backup == NULL);
    Member member;
    CHECK(form_finish(&form, &member) && member.backup == NULL);
    member_free(&member);
    go_to(LINE_AI);
    CHECK(press(KEY_RIGHT) == FORM_NOTHING && form.member.ai == ai_find("codex"));
    CHECK(form.member.backup == NULL);
    end();
}

/* Any other program needs a command. Nothing can limit it, so there are no rights to choose. */
static void test_other(void)
{
    begin(FORM_NEW, 100, 30);
    go_to(LINE_AI);
    while (form.member.ai != ai_find("custom")) {
        CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    }
    CHECK(visible("指令") && !visible("權限"));
    CHECK(visible("「其他」是只能聊天的程式。") && visible("例如 ollama run"));
    CHECK(press(KEY_LEFT) == FORM_NOTHING && form.member.ai == ai_find("acp"));
    CHECK(visible("「其他 AI」是會說 ACP 的程式，可以改檔案。") && visible("例如 mybot --acp"));
    CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    Member member;
    CHECK(!form_finish(&form, &member));
    look();
    /* The help stays, because now it is needed most. */
    CHECK(form.line == LINE_COMMAND && visible("請寫要執行的指令") && visible("從標準輸入傳給"));
    type("echo hi");
    CHECK(!visible("例如"));
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.command, "echo hi");
    CHECK(member.can == CAN_READ && member.model == NULL);
    member_free(&member);
    end();
}

/* The list opens with space, filters as text is typed, and closes with Enter or escape. */
static void test_list(void)
{
    begin(FORM_NEW, 100, 30);
    go_to(LINE_AI);
    type(" ");
    CHECK(visible("Claude") && visible("Codex") && visible("Antigravity"));
    CHECK(visible("OpenCode") && visible("其他"));
    type("co");
    CHECK(visible("Codex") && visible("OpenCode") && !visible("Antigravity"));
    CHECK(visible("其他"));         /* always there, for programs that are not in the list */
    CHECK(press(KEY_ENTER) == FORM_NOTHING && !form.listing);
    Member member;
    CHECK(form_finish(&form, &member) && member.ai == ai_find("codex"));
    member_free(&member);
    type(" ");
    CHECK(press(KEY_DOWN) == FORM_NOTHING);
    CHECK(press(KEY_ESCAPE) == FORM_NOTHING && !form.listing);
    CHECK(form.member.ai == ai_find("codex"));
    end();
}

/* Remove needs two presses, and is gone when only one character is left. */
static void test_remove(void)
{
    begin(FORM_CHANGE, 100, 30);
    go_to(LINE_BUTTONS);
    CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    CHECK(press(KEY_ENTER) == FORM_NOTHING && visible("確定移除"));
    CHECK(press(KEY_ENTER) == FORM_REMOVE);
    end();
    begin(FORM_CHANGE, 100, 30);
    go_to(LINE_BUTTONS);
    CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    CHECK(press(KEY_ENTER) == FORM_NOTHING && visible("確定移除"));
    CHECK(press(KEY_LEFT) == FORM_NOTHING && !form.sure && !visible("確定移除"));
    team.count = 1;
    look();
    CHECK(!visible("移除"));
    end();
}

/* OpenCode does not check commands, so the table warns about it while it may run them. */
static void test_warning(void)
{
    begin(FORM_NEW, 100, 30);
    go_to(LINE_AI);
    for (int i = 0; i < 6 && form.member.ai != ai_find("opencode"); i++) {
        CHECK(press(KEY_RIGHT) == FORM_NOTHING);
    }
    CHECK(form.member.ai == ai_find("opencode") && form.member.can == CAN_RUN);
    CHECK(visible("提醒：OpenCode"));
    go_to(LINE_CAN);
    for (int i = 0; i < 6 && form.member.can != CAN_READ; i++) {
        CHECK(press(KEY_LEFT) == FORM_NOTHING);
    }
    CHECK(form.member.can == CAN_READ && !visible("提醒"));
    CHECK(visible("裡只能看檔案"));
    end();
}

/* The form for the human only changes the name, if nobody else has it. */
static void test_me(void)
{
    begin(FORM_ME, 100, 30);
    CHECK(visible("你的名字") && visible("Sam"));
    CHECK(!visible("職務") && !visible("AI"));
    press(KEY_DELETE_BEFORE);
    type("小艾");
    Member member;
    CHECK(!form_finish(&form, &member));
    press(KEY_DELETE_BEFORE);
    type("Kim");
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.name, "Kim");
    member_free(&member);
    end();
}

/* Clicks on labels, choices, buttons and list entries work. */
static void test_mouse(void)
{
    begin(FORM_NEW, 100, 30);
    CHECK(click("職務") == FORM_NOTHING && form.line == LINE_ROLE);
    CHECK(click("AI") == FORM_NOTHING && form.line == LINE_AI);
    CHECK(click("Codex") == FORM_NOTHING && form.member.ai == ai_find("codex"));
    CHECK(click("存檔  ") == FORM_SAVE);        /* the button, not the word in the text */
    CHECK(click("取消") == FORM_CANCEL);
    go_to(LINE_AI);
    type(" ");
    CHECK(click("OpenCode") == FORM_NOTHING && !form.listing);
    CHECK(form.member.ai == ai_find("opencode"));
    end();
}

/* A long persona scrolls so the caret stays in the window. */
static void test_long(void)
{
    static const char first[] = "甲乙丙丁戊己庚辛壬癸";
    static const char middle[] = "一二三四五六七八九十";
    static const char last[] = "春夏秋冬東南西北上下";
    begin(FORM_NEW, 100, 30);
    go_to(LINE_PERSONA);
    press(KEY_DELETE_BEFORE);
    Buffer expected = {0};
    for (int i = 0; i < 20; i++) {
        const char *piece = i == 0 ? first : i == 19 ? last : middle;
        type(piece);
        buffer_text(&expected, piece);
        int x = 0;
        int y = 0;
        CHECK(fake_find(&window, "個性", &x, &y));
        CHECK(screen.caret_x >= 0 && screen.caret_x < window.width && screen.caret_y == y);
    }
    press(KEY_HOME);
    CHECK(visible("甲乙丙丁戊"));
    press(KEY_END);
    CHECK(visible("春夏秋冬東"));
    Member member;
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.persona, buffer_string(&expected));
    member_free(&member);
    buffer_free(&expected);
    end();
}

/* A pasted line break becomes a space, so that it cannot add a line to team.ini. */
static void test_paste(void)
{
    begin(FORM_NEW, 100, 30);
    press(KEY_DELETE_BEFORE);
    CHECK(form_key(&form, &(Key){.kind = KEY_ENTER}, true) != FORM_SAVE);
    look();
    type("小華");
    CHECK(form_key(&form, &(Key){.kind = KEY_ENTER}, true) != FORM_SAVE);
    look();
    type("大華");
    Member member;
    CHECK(!form_finish(&form, &member));
    look();
    CHECK(form.line == LINE_NAME && visible("名字裡不能有空格"));
    press(KEY_DELETE_BEFORE);
    type("小華");
    go_to(LINE_ROLE);
    press(KEY_DELETE_BEFORE);
    type("設計");
    CHECK(form_key(&form, &(Key){.kind = KEY_ENTER}, true) != FORM_SAVE);
    type("can = run");
    CHECK(form_finish(&form, &member));
    CHECK_TEXT(member.role, "設計 can = run");
    member_free(&member);
    end();
}

/* Every window shows each field title and Save, in both languages and kinds. */
static void test_sizes(void)
{
    static const struct { int width; int height; } sizes[] = {
        {40, 12}, {50, 14}, {78, 24}, {120, 34}
    };
    static const char *const zh[] = {
        "名字", "職務", "AI", "模型", "個性", "權限", "代打"
    };
    static const char *const en[] = {
        "Name", "Job", "AI", "Model", "Style", "Rights", "Backup"
    };
    static const char *const choices_zh[] = {
        "Claude", "Codex", "Antigravity", "OpenCode", "其他 AI", "只能聊天的程式"
    };
    static const char *const choices_en[] = {
        "Claude", "Codex", "Antigravity", "OpenCode", "other AI", "only chats"
    };
    static const Line lines[] = {
        LINE_NAME, LINE_ROLE, LINE_AI, LINE_MODEL, LINE_PERSONA, LINE_CAN, LINE_BACKUP
    };
    for (int kind = 0; kind < 2; kind++) {
        for (int language = 0; language < 2; language++) {
            lang_english = language != 0;
            const char *const *titles = language == 0 ? zh : en;
            const char *const *choices = language == 0 ? choices_zh : choices_en;
            const char *save = language == 0 ? "存檔" : "Save";
            for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
                begin(kind == 0 ? FORM_NEW : FORM_CHANGE, sizes[i].width, sizes[i].height);
                for (int line = 0; line < 7; line++) {
                    CHECK(form.line == lines[line]);
                    CHECK(visible(titles[line]) && visible(save));
                    if (language != 0) {
                        CHECK(!fake_has_chinese(&window));
                    }
                    CHECK(press(KEY_DOWN) == FORM_NOTHING);
                }
                CHECK(form.line == LINE_BUTTONS && visible(save));
                go_to(LINE_AI);
                type(" ");
                for (int step = 0; step < 6; step++) {
                    CHECK(form.listing && form.found < 6 && visible(choices[form.found]));
                    if (language != 0) {
                        CHECK(!fake_has_chinese(&window));
                    }
                    CHECK(press(KEY_DOWN) == FORM_NOTHING);
                }
                CHECK(press(KEY_ESCAPE) == FORM_NOTHING && !form.listing);
                end();
            }
        }
    }
    lang_english = false;
}

/* test_form MOCK */
int main(int argc, char **argv)
{
    if (argc != 3) {
        return 2;
    }
    mock = argv[1];
    fake_path(argv[2]);
    lang_english = false;
    test_new();
    test_typing();
    test_names();
    test_ai();
    test_backup();
    test_other();
    test_list();
    test_remove();
    test_warning();
    test_me();
    test_mouse();
    test_long();
    test_paste();
    test_sizes();
    test_missing_backup();
    test_left();
    test_clean();
    test_pasted_list();
    test_small();
    return check_failures != 0;
}
