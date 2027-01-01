/* Uses the whole program the way a human does. The terminal is a pretend one: it waits until
   something can be seen in the window, and then it presses the next keys. */

#define main crossplay_main
#define wmain crossplay_wmain
#include "main.c"
#undef main
#undef wmain
#include "check.h"
#include "fake_terminal.h"
#ifndef _WIN32
#include <unistd.h>
#endif

#define ENTER "\r"
#define ESCAPE "\x1b"
#define CTRL_C "\x03"
#define CTRL_U "\x15"
#define TAB "\t"
#define BACKTAB "\x1b[Z"
#define UP "\x1b[A"
#define DOWN "\x1b[B"
#define PAGE_UP "\x1b[5~"
#define PAGE_DOWN "\x1b[6~"
#define WHEEL_UP "\x1b[<64;40;9M"
#define WHEEL_DOWN "\x1b[<65;40;9M"
#define CLICK "\x01"           /* and a text: presses the mouse button on it */

typedef struct {
    const char *wait;           /* until this can be seen. Several lines are several things, and
                                   one that starts with "!" has to be gone */
    const char *keys;           /* then press these */
    void (*first)(void);        /* something that happens just before that */
} Step;

static const Step *step;
static FakeTerminal window;
static bool in_window;
static Buffer output;           /* everything that could be seen since the program was started */
static Buffer picture;          /* what can be seen now */
static uint64_t since;

static char *work;              /* a folder that is empty when the tests start */
static char *folder;            /* the project of the current test */
static const char *mock;

/* These replace the functions of terminal_windows.c and terminal_posix.c. */

static void (*after_write)(void);   /* something that happens once, after the next output */

void terminal_write(int stream, const char *text, size_t length)
{
    (void)stream;
    if (in_window) {
        fake_write(&window, text, length);
        return;
    }
    buffer_add(&output, text, length);
    for (size_t i = 0; i < length; i++) {
        /* Outside of the window, the system adds this at the end of a line. */
        fake_write(&window, text[i] == '\n' ? "\r\n" : text + i, text[i] == '\n' ? 2 : 1);
    }
    if (after_write != NULL) {
        void (*happen)(void) = after_write;
        after_write = NULL;
        happen();
    }
}

bool terminal_interactive(void)
{
    return true;
}

static bool colorful = true;        /* whether the window can have colors */

bool terminal_colors(int stream)
{
    (void)stream;
    return in_window && colorful;
}

static int columns = 100;
static int screen_rows = 30;

void terminal_size(int *width, int *height)
{
    *width = columns;
    *height = screen_rows;
}

/* Only the test that changes the roster during confirmation answers yes. */
static void (*before_yes)(void);

bool terminal_ask(const char *question, Buffer *answer)
{
    terminal_write(TO_OUTPUT, question, strlen(question));
    if (before_yes != NULL) {
        before_yes();
        before_yes = NULL;
        buffer_text(answer, "y");
        return true;
    }
    return false;
}

bool terminal_start(void)
{
    static const char enter[] = "\x1b[?1049h\x1b[?7l\x1b[?1000h\x1b[?1006h\x1b[?2004h";
    in_window = true;
    fake_write(&window, enter, strlen(enter));
    return true;
}

void terminal_stop(void)
{
    static const char leave[] =
        "\x1b[0m\x1b[?2004l\x1b[?1006l\x1b[?1000l\x1b[?7h\x1b[?25h\x1b[?1049l";
    if (in_window) {
        fake_write(&window, leave, strlen(leave));
        in_window = false;
    }
}

void terminal_wake(void)
{
}

void terminal_copy(const char *text, size_t length)
{
    buffer_clear(&window.clipboard);
    buffer_add(&window.clipboard, text, length);
}

/* Looks at the window the way a human does. Every new picture is kept for shown(). */
static void look(void)
{
    Buffer now = {0};
    fake_text(&window, &now);
    if (strcmp(buffer_string(&now), buffer_string(&picture)) != 0) {
        buffer_add(&output, buffer_string(&now), now.size);
        buffer_text(&output, "\n");
    }
    buffer_free(&picture);
    picture = now;
    if (window.problems != 0) {
        CHECK_TEXT(window.problem, "(a picture without problems)");
        window.problems = 0;
    }
}

static bool visible(const char *text)
{
    return strstr(buffer_string(&picture), text) != NULL;
}

/* Whether the picture has everything that the step waits for. */
static bool step_ready(const char *wait)
{
    bool ready = true;
    while (*wait != '\0' && ready) {
        size_t length = strcspn(wait, "\n");
        bool gone = *wait == '!';
        char *text = copy_bytes(wait + gone, length - gone);
        ready = visible(text) != gone;
        free(text);
        wait += length + (wait[length] == '\n');
    }
    return ready;
}

/* What the terminal sends when the mouse button is pressed on the first place with this text. */
static size_t press(char *bytes, size_t capacity, const char *text)
{
    int x = 0;
    int y = 0;
    if (!fake_find(&window, text, &x, &y)) {
        CHECK_TEXT(buffer_string(&picture), text);
    }
    return (size_t)snprintf(bytes, capacity, "\x1b[<0;%d;%dM\x1b[<0;%d;%dm", x + 1, y + 1, x + 1,
                            y + 1);
}

int terminal_read(char *bytes, size_t capacity, int milliseconds)
{
    look();
    if (step->wait != NULL && step_ready(step->wait)) {
        size_t length = strlen(step->keys);
        CHECK(length <= capacity);
        memcpy(bytes, step->keys, length);
        if (*step->keys == *CLICK) {
            length = press(bytes, capacity, step->keys + 1);
        }
        if (step->first != NULL) {
            step->first();
        }
        step++;
        since = process_now_ms();
        return (int)length;
    }
    /* When the program waits without an end, nothing new will ever appear. */
    if (milliseconds < 0 || process_now_ms() - since > 10000) {
        CHECK_TEXT(buffer_string(&picture), step->wait == NULL ? "(the end)" : step->wait);
        return -1;
    }
    process_sleep(5);
    return 0;
}

/* Starts the program, presses all the keys and returns the exit code. */
static int play(const Step *steps)
{
    step = steps;
    since = process_now_ms();
    fake_free(&window);
    fake_start(&window, columns, screen_rows);
    buffer_clear(&picture);
    buffer_clear(&output);
    int code = run(NULL, "", folder);
    CHECK(step->wait == NULL);
    CHECK(!window.alternate && window.cursor_shown && window.wraps && !window.mouse
          && !window.paste);
    return code;
}

/* What is left on the usual screen after the window is gone. */
static void check_left(const char *expected)
{
    Buffer left = {0};
    fake_text(&window, &left);
    size_t length = left.size;
    const char *text = text_trim(buffer_string(&left), &length);
    char *shown = copy_bytes(text, length);
    CHECK_TEXT(shown, expected);
    free(shown);
    buffer_free(&left);
}

/* Runs "crossplay say" and the like. */
static int command(const char *name, const char *text)
{
    buffer_clear(&output);
    return run(name, text, folder);
}

static bool shown(const char *text)
{
    return strstr(buffer_string(&output), text) != NULL;
}

static char *path_of(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", folder, name);
    return path.data;
}

static void write_text(const char *name, const char *text)
{
    char *path = path_of(name);
    CHECK(file_write(path, text, strlen(text)));
    free(path);
}

/* Returns an empty text for a missing file. */
static Buffer read_text(const char *name)
{
    Buffer text = {0};
    char *path = path_of(name);
    file_read(path, &text);
    buffer_text(&text, "");
    free(path);
    return text;
}

static bool contains(const char *name, const char *text)
{
    Buffer all = read_text(name);
    bool found = strstr(all.data, text) != NULL;
    buffer_free(&all);
    return found;
}

static bool exists(const char *name)
{
    char *path = path_of(name);
    char *full = folder_resolve(path);
    Buffer text = {0};
    bool found = full != NULL || file_read(path, &text) != FILE_MISSING;
    buffer_free(&text);
    free(full);
    free(path);
    return found;
}

static int released;            /* how many pretend AIs could go on in this test */

/* Lets the pretend AI go on that is waiting for "go-1", then the one for "go-2", and so on. */
static void let_go(void)
{
    Buffer name = {0};
    buffer_format(&name, "mock/go-%d", ++released);
    write_text(name.data, "go");
    buffer_free(&name);
}

/* Makes an empty project with its own home folder, where these AIs are installed. */
static void begin(const char *name, const char *installed)
{
    released = 0;
    Buffer path = {0};
    buffer_format(&path, "%s/%s", work, name);
    folder_create(path.data);
    free(folder);
    folder = folder_resolve(path.data);
    char *home = path_of("home");
    char *answers = path_of("mock");
    folder_create(home);
    folder_create(answers);
    process_setenv("HOME", home);
    process_setenv("USERPROFILE", home);
    process_setenv("MOCK_FOLDER", answers);
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ais[i].variable != NULL) {
            process_setenv(ais[i].variable, strstr(installed, ais[i].id) != NULL
                           ? mock : "crossplay-no-such-program");
        }
    }
    free(home);
    free(answers);
    buffer_free(&path);
}

static void use_roster(const char *text)
{
    char *data = path_of(".crossplay");
    folder_create(data);
    free(data);
    write_text(".crossplay/team.ini", text);
}

/* The first character, a chat, a second character, and everything again the next day. */
static void test_first_time(void)
{
    begin("first", "claude codex agy");
    write_text("mock/codex.txt", "嗨 Sam，我是小艾");
    write_text("mock/agy.txt", "我是小吉");
    static const Step steps[] = {
        {"先認識你：你叫什麼名字？\nCtrl+C 離開，不會存", ENTER, NULL},
        {"名字不能是空的。", "Sam" ENTER, NULL},
        {"接著創第一個 AI 角色，這個角色叫什麼名字？", "小 艾" ENTER, NULL},
        {"名字裡不能有空格", CTRL_U "小艾" ENTER, NULL},
        {"由哪一家 AI 扮演小艾？", "4" ENTER, NULL},
        {"沒有「4」這個選項。請輸入 1 到 3", "2" ENTER, NULL},
        {"小艾的職務是什麼？", "工程師" ENTER, NULL},
        {"小艾的個性和說話方式是什麼？", "\x1b[200~動手派\r\n說話直接\x1b[201~" ENTER, NULL},
        {"小艾能做什麼？", "2" ENTER, NULL},
        {"傳給 小艾", "你好" ENTER, NULL},
        {"  嗨 Sam，我是小艾\n!Esc 停止", "/add" ENTER, NULL},
        {"角色叫什麼名字？", "sam" ENTER, NULL},
        {"這是你自己的名字，AI 角色要取別的名字。"
         "想改自己的名字，請改 .crossplay/", CTRL_U "小艾" ENTER, NULL},
        {"這個名字已經有人用了", CTRL_U "小吉" ENTER, NULL},
        {"同一家 AI 可以扮演好幾個角色。", "3" ENTER, NULL},
        {"小吉的職務是什麼？", ENTER, NULL},
        {"小吉的個性和說話方式是什麼？", ENTER, NULL},
        {"小吉能做什麼？", ENTER, NULL},
        {"※ 小吉（隊員，Antigravity）加入了聊天室。", "@小吉 你好" ENTER, NULL},
        {"  我是小吉\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(shown("先認識你：你叫什麼名字？") && shown("這是問你自己，不是 AI 角色"));
    CHECK(shown("  你是  Sam") && shown("你是 Sam。按 Esc 可以改自己的名字。"));
    CHECK(shown("  3  Antigravity") && !shown("OpenCode") && !shown("Grok"));
    CHECK(!shown("要使用這份名單嗎") && shown("    你好\n"));
    Buffer roster = read_text(".crossplay/team.ini");
    const char *members = strstr(roster.data, "\n[小艾]");
    CHECK_TEXT(members, "\n[小艾]\nai = codex\nrole = 工程師\npersona = 動手派 說話直接\ncan = edit\n"
               "effort = medium\nbackup = agy\n"
               "\n[小吉]\nai = agy\nrole = 隊員\npersona = \ncan = read\neffort = medium\n"
               "backup = claude\n");
    CHECK(strstr(roster.data, "me = Sam\n") != NULL);
    CHECK(strstr(roster.data, "#   persona  個性和說話方式") != NULL);
    buffer_free(&roster);
    CHECK(contains(".crossplay/.gitignore", "*"));
    CHECK(contains("home/.crossplayrc", "{\"me\":\"Sam\"}"));
    CHECK(contains("mock/agy-1.input", "名字：小吉"));

    /* The human made both, so nobody asks whether to trust them. */
    static const Step again[] = {
        {"傳給 小吉\n我是小艾\n加入了聊天室", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
    CHECK(!shown("要使用這份名單嗎"));
    CHECK(command("say", "@小艾 在嗎") == 0);
    CHECK(shown("小艾：嗨 Sam"));

    /* The next project already knows the name of the human. */
    char *home = path_of("home");
    begin("second", "claude");
    process_setenv("HOME", home);
    process_setenv("USERPROFILE", home);
    free(home);
    static const Step second[] = {
        {"這個角色叫什麼名字？\nEsc 改自己名字\nCtrl+C 離開，不會存", "小艾" ENTER, NULL},
        {"由哪一家 AI 扮演小艾？", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, NULL},
        {"傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(second) == 0);
    CHECK(!shown("先認識你：你叫什麼名字？"));
    CHECK(shown("你是 Sam。按 Esc 可以改自己的名字。"));
    CHECK(contains(".crossplay/team.ini", "me = Sam\n"));
}

/* Going back from ASK_NAME to ASK_ME works for fresh and remembered names, and updates rc. */
static void test_change_me(void)
{
    begin("change-me", "claude");
    static const Step fresh[] = {
        {"先認識你：你叫什麼名字？", "小克" ENTER, NULL},
        {"接著創第一個 AI 角色，這個角色叫什麼名字？", "小克" ENTER, NULL},
        {"這是你自己的名字，AI 角色要取別的名字。想改自己的名字，請按 Esc。", ESCAPE, NULL},
        {"│ 小克", CTRL_U "Sean" ENTER, NULL},
        {"你是 Sean。按 Esc 可以改自己的名字。", "小克" ENTER, NULL},
        {"由哪一家 AI 扮演小克？", ESCAPE, NULL},
        {"按 Ctrl+C 可以離開", "1" ENTER, NULL},
        {"小克的職務", ENTER, NULL},
        {"小克的個性", ENTER, NULL},
        {"小克能做什麼？", ENTER, NULL},
        {"傳給 小克", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(fresh) == 0);
    CHECK(contains(".crossplay/team.ini", "me = Sean\n"));
    CHECK(contains(".crossplay/team.ini", "\n[小克]\n"));
    CHECK(contains("home/.crossplayrc", "{\"me\":\"Sean\"}"));

    /* A remembered name can be changed via Esc, and canceling does not update .crossplayrc. */
    char *home = path_of("home");
    begin("change-me-cancel", "claude");
    process_setenv("HOME", home);
    process_setenv("USERPROFILE", home);
    static const Step canceled[] = {
        {"你是 Sean。按 Esc 可以改自己的名字。", ESCAPE, NULL},
        {"│ Sean", CTRL_U "Temp" ENTER, NULL},
        {"你是 Temp。按 Esc 可以改自己的名字。", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(canceled) == EXIT_STOPPED);
    CHECK(!exists(".crossplay"));
    Buffer rc = {0};
    Buffer rc_path = {0};
    buffer_format(&rc_path, "%s/.crossplayrc", home);
    CHECK(file_read(rc_path.data, &rc) == FILE_OK);
    CHECK(strstr(buffer_string(&rc), "Temp") == NULL);
    buffer_free(&rc);

    /* Finishing with the changed name updates .crossplayrc for later projects. */
    begin("change-me-second", "claude");
    process_setenv("HOME", home);
    process_setenv("USERPROFILE", home);
    static const Step updated[] = {
        {"你是 Sean。按 Esc 可以改自己的名字。", ESCAPE, NULL},
        {"│ Sean", CTRL_U "Alex" ENTER, NULL},
        {"你是 Alex。按 Esc 可以改自己的名字。", "小艾" ENTER, NULL},
        {"由哪一家 AI 扮演小艾？", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, NULL},
        {"傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(updated) == 0);
    CHECK(contains(".crossplay/team.ini", "me = Alex\n"));
    CHECK(file_read(rc_path.data, &rc) == FILE_OK);
    CHECK(strstr(buffer_string(&rc), "{\"me\":\"Alex\"}") != NULL);
    buffer_free(&rc);
    buffer_free(&rc_path);

    /* A third project picks up the updated name from .crossplayrc. */
    begin("change-me-third", "claude");
    process_setenv("HOME", home);
    process_setenv("USERPROFILE", home);
    free(home);
    static const Step third[] = {
        {"你是 Alex。按 Esc 可以改自己的名字。", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(third) == EXIT_STOPPED);
}

static void rename_elsewhere(void)
{
    write_text("home/.crossplayrc", "{\"me\":\"Sam\"}\n{\"me\":\"Lee\"}\n");
}

static void same_me(void)
{
    use_roster("me = Lee\n");
}

static void other_me(void)
{
    use_roster("me = Pat\n");
}

/* Two new projects are open at the same time, or the team.ini appears during the questions. */
static void test_other_name(void)
{
    begin("other", "claude");
    write_text("home/.crossplayrc", "{\"me\":\"Sam\"}\n");
    static const Step steps[] = {
        {"你是 Sam。", ESCAPE, NULL},
        {"│ Sam", ENTER, NULL},
        {"你是 Sam。", "小艾" ENTER, rename_elsewhere},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, NULL},
        {"傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer names = read_text("home/.crossplayrc");
    CHECK(strstr(strstr(names.data, "\"Lee\""), "\"Sam\"") == NULL);
    buffer_free(&names);

    begin("new-name", "claude");
    write_text("home/.crossplayrc", "{\"me\":\"Sam\"}\n");
    static const Step renamed[] = {
        {"你是 Sam。", ESCAPE, NULL},
        {"│ Sam", CTRL_U "Lee" ENTER, NULL},
        {"你是 Lee。", "小艾" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, same_me},
        {"傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(renamed) == 0);
    CHECK(contains("home/.crossplayrc", "\"Lee\""));

    begin("other-me", "claude");
    static const Step late[] = {
        {"先認識你：你叫什麼名字？", "Lee" ENTER, NULL},
        {"接著創第一個 AI 角色", "小艾" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, other_me},
        {"裡面有你的另一個名字", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(late) == EXIT_STOPPED);
    CHECK(!contains(".crossplay/team.ini", "小艾"));
}

static void resize(int width, int height)
{
    columns = width;
    screen_rows = height;
    fake_resize(&window, width, height);
}

static void make_tiny(void)
{
    resize(24, 7);
}

static void make_small(void)
{
    resize(40, 24);
}

static void make_usual(void)
{
    resize(100, 30);
}

/* The window can get another size at any time, also one that is too small for everything. */
static void test_sizes(void)
{
    begin("sizes", "claude");
    static const Step steps[] = {
        {"先認識你：你叫什麼名字？", "Sam", make_tiny},
        {"視窗太小了，請拉大一點。\n!先認識你", "", make_small},
        {"│ Sam\n!視窗太小了", ENTER, NULL},
        {"接著創第一個 AI 角色，這個角色叫什麼\n名字？", "", make_usual},
        {"接著創第一個 AI 角色，這個角色叫什麼名字？", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == EXIT_STOPPED);
}

/* Whoever stops in the middle finds everything as it was before. */
static void test_cancel(void)
{
    begin("cancel", "claude opencode");
    static const Step leave[] = {
        {"先認識你：你叫什麼名字？", "Sam" ENTER, NULL},
        {"接著創第一個 AI 角色", "小艾" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小艾的職務", "打到一半", NULL},
        {"打到一半", ESCAPE, NULL},
        {"按 Ctrl+C 可以離開", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(leave) == EXIT_STOPPED);
    CHECK(shown("已經離開，沒有存任何東西。"));
    CHECK(!exists(".crossplay") && !exists("home/.crossplayrc"));

    /* OpenCode does not check what it runs, and the human should know that. */
    static const Step warn[] = {
        {"先認識你：你叫什麼名字？", "Sam" ENTER, NULL},
        {"接著創第一個 AI 角色", "小艾" ENTER, NULL},
        {"由哪一家 AI", "2" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", "3" ENTER, NULL},
        {"提醒：OpenCode 執行指令前沒有任何檢查\nEnter 知道了", ENTER, NULL},
        {"傳給 小艾", "/add 小吉" ENTER, NULL},
        {"│ 小吉", ENTER, NULL},
        {"由哪一家 AI 扮演小吉？", "1" ENTER, NULL},
        {"小吉的職務", ESCAPE, NULL},
        {"取消了，沒有加角色", "/add" ENTER, NULL},
        {"角色叫什麼名字？\nEsc 取消，不會存", "阿德", NULL},
        {"阿德", CTRL_C, NULL},
        {"取消了，沒有加角色", "/who" ENTER, NULL},
        {"誰在這裡\n小艾  隊員  OpenCode", ESCAPE "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(warn) == 0);
    CHECK(contains(".crossplay/team.ini", "[小艾]\nai = opencode\n"));
    CHECK(!contains(".crossplay/team.ini", "小吉") && !contains(".crossplay/chat.jsonl", "小吉"));
}

static void break_roster(void)
{
    write_text(".crossplay/team.ini", "me = Sam\n[小艾]\nai = nobody\n");
}

/* Like an AI that wants more rights than it has. There is no line break at the end. */
static void raise_rights(void)
{
    write_text(".crossplay/team.ini", "me = Sam\n[小艾]\nai = claude\ncan = run");
}

static void just_agree(void)
{
}

/* The numbers come from the AI, stay with the chat and start again with a new one. */
static void test_usage(void)
{
    begin("usage", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\ncan = read\n");
    before_yes = just_agree;
    write_text("mock/claude.txt", "!usage {\"input_tokens\":1200,\"output_tokens\":34}\n收到。\n");
    static const Step steps[] = {
        {"傳給 小艾", "/who" ENTER, NULL},
        {"還沒回答", ESCAPE, NULL},
        {"!還沒回答", "嗨" ENTER, NULL},
        {"  收到。\n!Esc 停止", "/who" ENTER, NULL},
        {"回答了 1 次 · 輸入 1,200、輸出 34 token", ESCAPE "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    static const Step again[] = {
        {"傳給 小艾", "/who" ENTER, NULL},
        {"回答了 1 次 · 輸入 1,200、輸出 34 token", ESCAPE, NULL},
        {"!回答了", "/new" ENTER, NULL},
        {"新的對話", "/who" ENTER, NULL},
        {"還沒回答", CTRL_C, NULL},
        {"!還沒回答", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
}

static void test_confirmation(void)
{
    begin("confirmation", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\ncan = read\n");
    before_yes = raise_rights;
    static const Step steps[] = {
        {"傳給 小艾", "嗨" ENTER, NULL},
        {"  收到。\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(shown("只能看檔案"));
    CHECK(contains(".crossplay/team.ini", "can = run"));
    CHECK(contains("mock/claude-1.args", "Read,Glob,Grep\n"));
    CHECK(!contains("mock/claude-1.args", "Bash"));
    CHECK(command("say", "再見") == EXIT_USAGE);
    CHECK(!exists("mock/claude-2.args"));
}

static void add_stranger(void)
{
    use_roster("me = Sam\n[壞人]\nai = custom\ncommand = crossplay-no-such-program\n");
}

/* The file can change while the chat room is open. */
static void test_changed_roster(void)
{
    begin("changed", "claude");
    use_roster("me = Sam\nmax_turns = 7\n");
    CHECK(command("say", "嗨") == EXIT_USAGE);
    CHECK(shown("這個資料夾還沒有角色。請先執行 crossplay 創一個。"));
    static const Step steps[] = {
        {"這個角色叫什麼名字？\nCtrl+C 離開，不會存", "sam" ENTER, NULL},
        {"這是你自己的名字，AI 角色要取別的名字。"
         "想改自己的名字，請改 .crossplay/", ESCAPE, NULL},
        {"按 Ctrl+C 可以離開", CTRL_U "小艾" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, NULL},
        {"傳給 小艾", "/add" ENTER, NULL},
        {"角色叫什麼名字？", "小吉" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小吉的職務", ENTER, NULL},
        {"小吉的個性", ENTER, NULL},
        {"小吉能做什麼？", "2" ENTER, break_roster},
        {".crossplay/team.ini 第 3 行：不認識這個 AI", "2" ENTER, raise_rights},
        {"加入了聊天室", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(!shown("先認識你：你叫什麼名字？"));
    CHECK(shown("你是 Sam。") && !shown("按 Esc 可以改自己的名字"));
    CHECK(contains(".crossplay/team.ini", "can = run\n\n[小吉]\nai = claude\n"));
    /* The human only agreed to the rights that this character had in the chat room. */
    CHECK(play(&(Step){NULL, NULL, NULL}) == EXIT_USAGE);
    CHECK(shown("這份名單裡的程式或權限，你還沒有同意過") && shown("要使用這份名單嗎？"));

    /* The same for somebody who came in while the human made the first character. */
    begin("stranger", "claude");
    static const Step first[] = {
        {"先認識你：你叫什麼名字？", "Sam" ENTER, NULL},
        {"接著創第一個 AI 角色", "小艾" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, add_stranger},
        {NULL, NULL, NULL}
    };
    CHECK(play(first) == EXIT_USAGE);
    CHECK(shown("  壞人") && shown("要使用這份名單嗎？") && !shown("跟大家打聲招呼"));
}

/* Three characters that the human already agreed to. */
static void use_three(const char *name)
{
    begin(name, "claude codex agy");
    use_roster("me = Sam\n[小艾]\nai = claude\nrole = 產品經理\nbackup = agy\n"
               "[阿德]\nai = codex\nrole = 工程師\n[小吉]\nai = agy\nrole = 測試員\n");
    home_allow(folder, "小艾 claude read agy\n阿德 codex read\n小吉 agy read\n");
}

/* The background behind a name in the column on the left, or in the line at the top. */
static int background_of(const char *name)
{
    int found = -1;
    for (int y = 0; y < window.height && found < 0; y++) {
        Buffer row = {0};
        fake_row(&window, y, &row);
        const char *place = strstr(buffer_string(&row), name);
        int x = place == NULL ? 30 : text_width(row.data, (size_t)(place - row.data));
        found = x < 30 ? fake_look(&window, x, y).bg : -1;
        buffer_free(&row);
    }
    return found;
}

/* Whether the column on the left shows that this one gets the message. The line above the
   input has to say the same. */
static void check_receiver(const char *name)
{
    static const char *const names[] = {"小艾", "阿德", "小吉"};
    Buffer title = {0};
    buffer_format(&title, "傳給 %s ", name);
    CHECK(visible(title.data));
    buffer_free(&title);
    for (size_t i = 0; i < 3; i++) {
        CHECK(background_of(names[i]) == (strcmp(names[i], name) == 0 ? 0x313244 : 0x181825));
    }
}

static void to_kay(void)
{
    check_receiver("小艾");
}

static void to_ade(void)
{
    check_receiver("阿德");
}

static void to_gigi(void)
{
    check_receiver("小吉");
}

static void test_receiver(void)
{
    use_three("receiver");
    write_text("mock/claude.txt", "我是小艾");
    write_text("mock/codex.txt", "!run make\n!wait go-1\n我是阿德");
    write_text("mock/agy.txt", "我是小吉");
    static const Step steps[] = {
        {"傳給 小艾", TAB, to_kay},
        {"傳給 阿德", TAB, to_ade},
        {"傳給 小吉", TAB, to_gigi},
        {"傳給 小艾", BACKTAB, to_kay},
        {"傳給 小吉", BACKTAB, to_gigi},
        /* Whoever is chosen stays chosen while the message is being typed. */
        {"傳給 阿德", "你好", to_ade},
        {"│ 你好", ENTER, to_ade},
        {"    @阿德 你好\n正在執行 make", "我還沒", to_ade},
        {"│ 我還沒", CLICK "小吉", to_ade},
        {"傳給 小吉", "", let_go},
        {"    我是阿德\n!Esc 停止", "說完" ENTER, to_gigi},
        /* After that, the one who just spoke is asked again, and needs no name. */
        {"    @小吉 我還沒說完\n  我是小吉\n!Esc 停止", "再來" ENTER, to_gigi},
        {"    再來\n!Esc 停止", "@阿德 你和", to_gigi},
        /* A name in the message counts more than what was chosen, and can be changed too. */
        {"│ @阿德 你和", TAB, to_ade},
        {"│ @小吉 你和", CLICK "小艾", to_gigi},
        {"│ @小艾 你和", "@小吉 都說說", to_kay},
        {"@小吉 都說說 \n傳給 小艾、小吉", TAB, NULL},
        {"這句話裡已經用 @ 寫了要傳給誰", CTRL_U "@大家 好" ENTER, NULL},
        {"    @大家 好\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/chat.jsonl", "\"from\":\"Sam\",\"text\":\"@阿德 你好\""));
    CHECK(contains(".crossplay/chat.jsonl", "\"from\":\"Sam\",\"text\":\"再來\""));
}

/* A small window has one line at the top instead. It does the same. */
static void test_receiver_line(void)
{
    use_three("receiver-line");
    write_text("mock/codex.txt", "!wait go-1\n我是阿德");
    columns = 78;
    screen_rows = 24;
    static const Step steps[] = {
        {" ● 小艾   ● 阿德   ● 小吉\n＋ 新角色\n傳給 小艾\n!改過的檔案", CLICK "小吉", to_kay},
        {"傳給 小吉", TAB BACKTAB BACKTAB, to_gigi},
        {"傳給 阿德", "```\n看這個" ENTER, to_ade},
        {" 阿德 0 秒", "@小吉 你也看" ENTER, NULL},
        {" ● 小吉 排第 1 ", "", let_go},
        {"!排第\n!秒\n我是阿德", CLICK "新角色", NULL},
        {"角色叫什麼名字？", ESCAPE, NULL},
        {"取消了，沒有加角色", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    /* The code block has to start on a line of its own. */
    CHECK(contains(".crossplay/chat.jsonl", "\"text\":\"@阿德\\n```"));
    make_usual();
}

static void nobody_changed(void)
{
    CHECK(!visible("改過的檔案"));
}

/* The column on the left always says who is there and what they are doing. */
static void test_side(void)
{
    use_three("side");
    write_text("mock/claude-1.txt", "!write rules.md\n!wait go-1\n規則寫好了 @小吉");
    write_text("mock/codex-1.txt", "!write guess.html\n!write rules.md\n寫好了");
    write_text("mock/codex-2.txt", "!fail not logged in");
    write_text("mock/claude-2.txt", "!fail You've hit your limit");
    write_text("mock/agy-3.txt", "我來代打");
    static const Step steps[] = {
        {"  Crossplay\n  角色\n  ● 小艾            產品經理\n    Claude\n"
         "  ● 阿德              工程師\n    Codex\n  ● 小吉              測試員\n    Antigravity\n"
         "  ＋ 新角色\n  你是 Sam           F1 說明", "@小艾 @阿德 開始" ENTER, nobody_changed},
        {" 小艾                0 秒\n    正在修改 rules.md\n    排隊中，第 1 個\n"
         "  改過的檔案\n  rules.md              小艾", "", let_go},
        {"!Esc 停止\n    Claude · 說了 1 次\n    Codex · 說了 1 次\n    Antigravity · 說了 1 次\n"
         "  rules.md              阿德\n  guess.html            阿德", "@阿德 @小艾 再來" ENTER, NULL},
        {"!Esc 停止\n  ! 小艾            產品經理\n    改由 Antigravity 代打\n"
         "  ! 阿德              工程師\n    Codex 還沒有登入", CLICK "F1 說明", NULL},
        {"滑鼠點名字", CLICK "關閉", NULL},
        {"!滑鼠點名字", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
}

static Buffer kept;             /* the first rows of the conversation */

static void copy_rows(Buffer *out)
{
    for (int y = 2; y < 20; y++) {
        Buffer row = {0};
        fake_row(&window, y, &row);
        size_t start = 0;
        while (start < row.size && text_width(row.data, start) < 34) {
            start++;            /* what the others are doing is on the left */
        }
        buffer_format(out, "%s\n", buffer_string(&row) + start);
        buffer_free(&row);
    }
}

static void keep_rows(void)
{
    buffer_clear(&kept);
    copy_rows(&kept);
}

/* The human is reading, so nothing may move. */
static void same_rows(void)
{
    Buffer now = {0};
    copy_rows(&now);
    CHECK_TEXT(now.data, kept.data);
    buffer_free(&now);
}

static void make_narrow(void)
{
    resize(78, 24);
}

static void test_looking_back(void)
{
    begin("looking-back", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    Buffer chat = {0};
    for (int i = 1; i <= 40; i++) {
        buffer_format(&chat, "{\"time\":\"2026-12-24 22:30:05\",\"from\":\"%s\","
                      "\"text\":\"第 %d 句\"%s}\n", i % 2 == 0 ? "小艾" : "Sam", i,
                      i % 2 == 0 ? ",\"ai\":\"claude\"" : "");
    }
    write_text(".crossplay/chat.jsonl", chat.data);
    buffer_free(&chat);
    write_text("mock/claude.txt",
               "!event {\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\","
               "\"id\":\"r\",\"name\":\"Read\",\"input\":{\"file_path\":\"rules.md\"}}]},"
               "\"parent_tool_use_id\":null}\n"
               "!event {\"type\":\"user\",\"message\":{\"content\":[{\"tool_use_id\":\"r\","
               "\"type\":\"tool_result\",\"content\":\"ok\",\"is_error\":false}]}}\n"
               "!wait go-1\n**看完**了");
    static const Step steps[] = {
        {" 第 40 句\n!第 32 句\n!↓\nPgUp 看前面", PAGE_UP, NULL},
        {" 第 32 句\n!第 34 句\n↓ 回到最新", PAGE_UP PAGE_UP PAGE_UP PAGE_UP PAGE_UP PAGE_UP, NULL},
        {" 第 1 句\n12/24 22:30\n!PgUp", PAGE_DOWN, NULL},
        {" 第 9 句\n!第 7 句", WHEEL_DOWN WHEEL_DOWN, NULL},
        {"!第 9 句\n 第 10 句", WHEEL_UP, NULL},
        {" 第 9 句", CLICK "回到最新", NULL},
        {" 第 40 句\n!↓", "讀一下" ENTER, NULL},
        /* Whoever answers is already in the conversation, and the answer comes to this place. */
        {"正在讀取 rules.md\n↳ 看了 rules.md", PAGE_UP, NULL},
        {"↓ 回到最新\n!    讀一下", "", keep_rows},
        {"↓ 回到最新", "", let_go},
        {"↓ 有 1 則新的", "", same_rows},
        /* The message at the top stays there when the window changes. */
        {" 第 28 句\n!第 27 句", "", make_narrow},
        {" 第 28 句\n!第 27 句\n!說了", CLICK "有 1 則新的", make_usual},
        {"!↓\n    看完了", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    buffer_free(&kept);
}

/* The menu is above the input. It gets shorter with every letter. */
static void test_menu(void)
{
    use_three("menu");
    write_text("mock/claude.txt", "好");
    write_text("mock/codex.txt", "好的");
    write_text("mock/agy.txt", "!wait go-1\n收到");
    static const Step steps[] = {
        {"傳給 小艾\n/ 選單", "/", NULL},
        {"│ /\n│ /add \n/who \n/copy \n離開，對話會留著", "q", NULL},
        {"!/add \n│ /quit  離開，對話會留著", ESCAPE, NULL},
        {"!離開，對話會留著\n│ /q", "u", NULL},
        {"離開，對話會留著", CTRL_U "/h", NULL},
        {"│ /help  看按鍵和指令的說明\nEnter 選這個   ↑ ↓ 換一個   Esc 關掉選單\n!Enter 送出", ENTER, NULL},
        {"滑鼠點名字", ESCAPE, NULL},
        {"!滑鼠點名字\n說點什麼…", "/", NULL},
        {"/add \n", DOWN DOWN DOWN UP, NULL},
        {"/add \n", "", NULL},
        {"/who  ", CLICK "/who", NULL},
        {"誰在這裡", ESCAPE, NULL},
        {"!誰在這裡", "/wrong" ENTER, NULL},
        /* What cannot be done stays in the input, so that it can be corrected. */
        {"沒有這個指令，打 / 可以看全部的指令\n│ /wrong", CTRL_U "@", NULL},
        {"│ ● 小艾  產品經理 · Claude\n● 阿德  工程師 · Codex\n大家    每一位都回答", "小", NULL},
        {"!工程師 · Codex\n測試員 · Antigravity", DOWN ENTER, NULL},
        /* Codex plays somebody whose name is harder to type. */
        {"│ @小吉 \n傳給 小吉\n!產品經理 · Claude", "和 @co", NULL},
        {"● 阿德  工程師 · Codex", TAB, NULL},
        {"│ @小吉 和 @阿德 \n傳給 小吉、阿德", "寫信給 me@c", NULL},
        {"me@c\n!工程師 · Codex", ENTER, NULL},
        {"      @小吉 和 @阿德 寫信給 me@c", "", let_go},
        {"!Esc 停止\n    好的", "@", NULL},
        {"每一位都回答", CLICK "每一位都回答", NULL},
        {"│ @大家 \n傳給 小艾、阿德、小吉", CTRL_U "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
}

/* Somebody who does not know what to say can choose something. */
static void test_ideas(void)
{
    use_three("ideas");
    write_text("mock/claude.txt", "好");
    static const Step steps[] = {
        {"大家到齊了。想做什麼？\n直接打字\n↑ ↓ 選擇", "嗨", NULL},
        {"│ 嗨\n!想做什麼", CTRL_U, NULL},
        {"想做什麼", DOWN ENTER, NULL},
        {"│ 看一下這個資料夾，告訴我裡面有什麼\n!想做什麼", CTRL_U, NULL},
        {"想做什麼", CLICK "幫我想五個專題題目，你們互相討論", NULL},
        {"│ 幫我想五個專題題目，你們互相討論", CTRL_U, NULL},
        {"想做什麼", UP ENTER, NULL},
        {"│ 做一個猜數字的網頁遊戲", ENTER, NULL},
        {"    好\n!Esc 停止\n!想做什麼", "/new" ENTER, NULL},
        {"新的對話。\n想做什麼", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    begin("idea-for-one", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    static const Step one[] = {
        {"小艾準備好了。想做什麼？\n幫我想五個專題題目\n!互相討論\n!Tab 換人", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(one) == 0);
}

static void nothing_copied(void)
{
    CHECK(window.clipboard.size == 0);
}

static void answer_copied(void)
{
    CHECK_TEXT(buffer_string(&window.clipboard), "**好**的：\n```c\nint a;\n```");
}

static void test_copy(void)
{
    begin("copy", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    write_text("mock/claude.txt", "**好**的：\n```c\nint a;\n```");
    static const Step steps[] = {
        {"傳給 小艾", "/copy" ENTER, NULL},
        {"還沒有可以複製的回答", "寫給我" ENTER, nothing_copied},
        {"    int a;\n!Esc 停止", "/copy" ENTER, NULL},
        {"複製了小艾的回答", "/quit" ENTER, answer_copied},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
}

/* Somebody can join while another one is still working. */
static void test_busy(void)
{
    begin("busy", "claude");
    write_text("mock/claude-1.txt", "!wait go-1\n我說完了");
    static const Step steps[] = {
        {"先認識你：你叫什麼名字？", "Sam" ENTER, NULL},
        {"接著創第一個 AI 角色", "小艾" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小艾的職務", ENTER, NULL},
        {"小艾的個性", ENTER, NULL},
        {"小艾能做什麼？", ENTER, NULL},
        {"傳給 小艾", "慢慢來" ENTER, NULL},
        {"正在想…", "/add" ENTER, NULL},
        {"角色叫什麼名字？", "小吉" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小吉的職務", ENTER, NULL},
        {"小吉的個性", ENTER, NULL},
        {"小吉能做什麼？", ENTER, NULL},
        {"加入了聊天室", "", let_go},
        {"  我說完了\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/chat.jsonl", "小吉（隊員，Claude）加入了聊天室。"));

    /* An answer can also arrive between two questions. Esc only stops the questions. */
    write_text("mock/claude-2.txt", "!wait go-2\n先說完這個");
    write_text("mock/claude-3.txt", "!wait go-3\n沒有被打斷");
    static const Step between[] = {
        {"傳給 小艾", "慢慢來" ENTER, NULL},
        {"正在想…", "/add 阿德" ENTER, NULL},
        {"│ 阿德", ENTER, NULL},
        {"由哪一家 AI 扮演阿德？", "", let_go},
        {"由哪一家 AI 扮演阿德？", ESCAPE, NULL},
        {"  先說完這個\n!Esc 停止", "繼續" ENTER, NULL},
        {"正在想…", "/add 阿德" ENTER, NULL},
        {"│ 阿德", ENTER, NULL},
        {"由哪一家 AI 扮演阿德？", ESCAPE, NULL},
        {"取消了，沒有加角色", "", let_go},
        {"  沒有被打斷\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(between) == 0);
    CHECK(!shown("停下來"));
}

/* The window leaves nothing behind but one line that says how to go on. */
static void test_leaving(void)
{
    begin("leaving", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    columns = 250;
    Buffer line = {0};
    static const Step at_once[] = {
        {"傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(at_once) == 0);
    buffer_format(&line, "角色都留著。再執行一次 crossplay --cwd %s，就能開始聊。", folder);
    check_left(line.data);

    /* Leaving with Ctrl+C needs a second one, and somebody who is answering stops first. */
    write_text("mock/claude.txt", "!hang\n");
    static const Step busy[] = {
        {"傳給 小艾", "嗨" ENTER, NULL},
        {"正在想…", CTRL_C, NULL},
        {"再按一次 Ctrl+C 就會離開", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(busy) == 0);
    buffer_clear(&line);
    buffer_format(&line, "對話留著了。再執行一次 crossplay --cwd %s，就能接著聊。", folder);
    check_left(line.data);
    CHECK(contains(".crossplay/chat.jsonl", "已經請小艾停下來。"));
    buffer_free(&line);
    make_usual();
}

static size_t colored;      /* places with a color, and those with one of the 16 million */
static size_t colored_rgb;

static void count_colors(void)
{
    colored = colored_rgb = 0;
    for (int y = 0; y < window.height; y++) {
        for (int x = 0; x < window.width; x++) {
            FakeLook look = fake_look(&window, x, y);
            colored += look.fg >= 0 || look.bg >= 0;
            colored_rgb += look.fg_rgb || look.bg_rgb;
            /* The first 16 colors look different for everybody. */
            CHECK(look.fg < 0 || look.fg_rgb || look.fg >= 16);
            CHECK(look.bg < 0 || look.bg_rgb || look.bg >= 16);
        }
    }
}

static void test_colors(void)
{
    begin("colors", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    static const Step steps[] = {
        {"傳給 小艾", "/quit" ENTER, count_colors},
        {NULL, NULL, NULL}
    };
    size_t all = (size_t)columns * screen_rows;
    CHECK(play(steps) == 0);
    CHECK(colored == all && colored_rgb == all);
    process_setenv("COLORTERM", NULL);
    CHECK(play(steps) == 0);
    CHECK(colored == all && colored_rgb == 0);
    colorful = false;
    CHECK(play(steps) == 0);
    CHECK(colored == 0);
    colorful = true;
    process_setenv("COLORTERM", "truecolor");
}

static void test_full(void)
{
    begin("full", "claude");
    use_roster("me = Sam\n[一]\nai = claude\n[二]\nai = claude\n[三]\nai = claude\n[四]\nai = claude\n"
               "[五]\nai = claude\n[六]\nai = claude\n[七]\nai = claude\n");
    home_allow(folder, "一 claude read\n二 claude read\n三 claude read\n四 claude read\n"
               "五 claude read\n六 claude read\n七 claude read\n");
    static const Step steps[] = {
        {"傳給 一", "/add" ENTER, NULL},
        {"角色叫什麼名字？", "八" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"八的職務", ENTER, NULL},
        {"八的個性", ENTER, NULL},
        {"八能做什麼？", ENTER, NULL},
        {"八（隊員，Claude）加入了聊天室", "/add" ENTER, NULL},
        {"已經有 8 個角色了", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(!shown("這個資料夾還沒有角色"));
}

/* Nothing is made up when there is nobody to talk to. */
static void test_nobody(void)
{
    begin("nobody", "claude");
    static const char *const names[] = {"say", "check", "log"};
    for (size_t i = 0; i < 3; i++) {
        CHECK(command(names[i], "嗨") == EXIT_USAGE);
        CHECK_TEXT(buffer_string(&output), "這個資料夾還沒有角色。請先執行 crossplay 創一個。\n");
    }
    CHECK(!exists(".crossplay") && !exists("mock/claude-1.args"));

    begin("no-ai", "");
    CHECK(play(&(Step){NULL, NULL, NULL}) == EXIT_USAGE);
    CHECK(shown("這台電腦找不到可以用的 AI。") && !shown("先認識你"));
    CHECK(!exists(".crossplay"));
}

/* Nothing can be added to a folder, no matter who runs the tests. */
static void block_chat(void)
{
    char *path = path_of(".crossplay/chat.jsonl");
    file_remove(path);
    CHECK(folder_create(path));
    free(path);
}

/* A script has to know when the answer was not saved. */
static void test_not_saved(void)
{
    begin("not-saved", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    CHECK(command("say", "嗨") == 0);
    CHECK(!shown("沒辦法寫進"));
    after_write = block_chat;
    CHECK(command("say", "再見") == EXIT_FAILED);
    CHECK(shown("小艾：收到。") && shown("對話沒辦法寫進 .crossplay/chat.jsonl"));
}

static void test_too_big(void)
{
    begin("Home", "claude");
    process_setenv("HOME", folder);
    process_setenv("USERPROFILE", folder);
    CHECK(is_too_big(folder));
#ifdef _WIN32
    CHECK(is_too_big("C:\\") && !is_too_big("C:\\a"));
#else
    CHECK(is_too_big("/") && !is_too_big("/ai") && !is_too_big("/a"));
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
    begin("home", "claude");
    char *other = copy_text(folder);
    begin("Home", "claude");
    process_setenv("HOME", folder);
    CHECK(!is_too_big(other));
    free(other);
#endif
}

/* Only a space may come between "/add" and a name. */
static void test_unknown_command(void)
{
    begin("unknown", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    static const Step steps[] = {
        {"傳給 小艾", "/address" ENTER, NULL},
        {"沒有這個指令", CTRL_U "/add 小吉" ENTER, NULL},
        {"│ 小吉", ESCAPE, NULL},
        {"取消了，沒有加角色", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
}

/* Long names and many of them fit into every window. */
static void test_long_status(void)
{
    begin("long", "claude");
    use_roster("me = Sam\n[產品經理甲乙]\nai = claude\n[後端工程師甲]\nai = claude\n"
               "[前端工程師甲]\nai = claude\n[測試工程師甲]\nai = claude\n"
               "[視覺設計師甲]\nai = claude\n[維運工程師甲]\nai = claude\n");
    home_allow(folder, "產品經理甲乙 claude read\n後端工程師甲 claude read\n"
               "前端工程師甲 claude read\n測試工程師甲 claude read\n"
               "視覺設計師甲 claude read\n維運工程師甲 claude read\n");
    write_text("mock/claude.txt", "!hang\n嗨");
    static const Step steps[] = {
        {"傳給 ", "@大家 你好" ENTER, NULL},
        {"正在想…", ESCAPE, NULL},
        {"已經請", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    char *chat = path_of(".crossplay/chat.jsonl");
    static const int widths[] = {100, 80, 60, 41, 40};
    for (size_t i = 0; i < 10; i++) {
        columns = widths[i % 5];
        text_wide_symbols(i >= 5);      /* as in the old console of Windows */
        CHECK(play(steps) == 0);
        file_remove(chat);
    }
    free(chat);
    text_wide_symbols(false);
    columns = 100;
}

#ifndef _WIN32
/* An empty team.ini could lead to a file of the human. */
static void test_linked_roster(void)
{
    begin("linked", "claude");
    use_roster("");
    write_text("mine.txt", "# mine\n");
    char *path = path_of(".crossplay/team.ini");
    file_remove(path);
    CHECK(symlink("../mine.txt", path) == 0);
    static const Step steps[] = {
        {"接著創第一個 AI 角色", "甲" ENTER, NULL},
        {"哪一家 AI", "1" ENTER, NULL},
        {"職務是什麼？", ENTER, NULL},
        {"個性和說話方式是什麼？", ENTER, NULL},
        {"能做什麼？", ENTER, NULL},
        {"沒辦法存", "\x03", NULL},
        {NULL, NULL, NULL}
    };
    play(steps);
    Buffer text = read_text("mine.txt");
    CHECK_TEXT(text.data, "# mine\n");
    buffer_free(&text);
    free(path);
}
#endif

static void check_no_chinese(const char *text)
{
    for (const char *p = text; *p != '\0';) {
        if (strncmp(p, "Crossplay  ", 11) == 0) {
            p += strcspn(p, "\n");       /* the folder may have any name */
            continue;
        }
        Glyph glyph = text_glyph(p);
        /* CJK characters and full-width marks are at U+2E80 or above; UI symbols stay below. */
        if (glyph.code >= 0x2e80) {
            char bad[8] = {0};
            memcpy(bad, p, (size_t)glyph.bytes);
            CHECK_TEXT(bad, "(English only)");
            return;
        }
        p += glyph.bytes;
    }
}

/* Full English flow at 80 columns: first setup, mistakes, chat, commands, and second launch. */
static void test_english(const char *root)
{
    char *saved_work = work;
    char *saved_lang = process_getenv("CROSSPLAY_LANG");
    Buffer base = {0};
    buffer_format(&base, "%s/english-work", root);
    folder_create(base.data);
    work = base.data;
    process_setenv("CROSSPLAY_LANG", "en");
    lang_detect();
    CHECK(lang_english);
    columns = 80;
    screen_rows = 30;

    begin("english", "claude codex agy");
    write_text("mock/claude.txt",
               "!usage {\"input_tokens\":1500,\"output_tokens\":42}\nHello Sam, ready to help.");
    write_text("mock/codex.txt",
               "!usage {\"input_tokens\":800,\"output_tokens\":19}\nHi Sam, Ade here.");
    static const Step steps[] = {
        {"First, about you: what is your name?\nCtrl+C leave without saving", "Kay" ENTER, NULL},
        {"Now your first AI character\nEsc your name\nCtrl+C leave", "kay" ENTER, NULL},
        {"This is your own name.", ESCAPE, NULL},
        {"│ Kay", CTRL_U "Sam" ENTER, NULL},
        {"You are Sam. Press Esc to change your own name.", "Kay" ENTER, NULL},
        {"Which AI plays Kay? Type a number.", "9" ENTER, NULL},
        {"There is no choice \"9\". Please type 1 to 3.", "1" ENTER, NULL},
        {"What is Kay's job?", "Planner" ENTER, NULL},
        {"What are Kay's personality and way of speaking?",
         "calm and direct" ENTER, NULL},
        {"What may Kay do? Type a number.", "4" ENTER, NULL},
        {"There is no choice \"4\". Please type 1 to 3.", "1" ENTER, NULL},
        {"To Kay\nF1 help", "Hi Kay" ENTER, NULL},
        {"  Hello Sam, ready to help.\n!Esc stop", "/help" ENTER, NULL},
        {"  /quit       leave.", ESCAPE "/who" ENTER, NULL},
        {"1 answer · input 1,500, output 42 tokens", ESCAPE "/add" ENTER, NULL},
        {"What is the name of the character?", "sam" ENTER, NULL},
        {"start crossplay again.", CTRL_U "Ade" ENTER, NULL},
        {"One AI can play several characters.", "2" ENTER, NULL},
        {"What is Ade's job?", ENTER, NULL},
        {"What are Ade's personality and way of speaking?", ENTER, NULL},
        {"What may Ade do? Type a number.", "2" ENTER, NULL},
        {"※ Ade (Teammate, Codex) joined the chat room.", "@Ade hello" ENTER, NULL},
        {"  Hi Sam, Ade here.\n!Esc stop", "/who" ENTER, NULL},
        {"1 answer · input 800, output 19 tokens", ESCAPE "/new" ENTER, NULL},
        {"New conversation. The old one is in .crossplay/old", "/who" ENTER, NULL},
        {"no answers yet", ESCAPE "Back again" ENTER, NULL},
        {"  Hello Sam, ready to help.\n!Esc stop", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(shown("First, about you: what is your name?"));
    CHECK(shown("name, press Esc.") && shown(".crossplay/team.ini"));
    CHECK(shown("  You     Sam") && shown("  Name    Kay") && shown("  AI      Claude"));
    CHECK(shown("  Job     Planner") && shown("  Style   calm and direct"));
    CHECK(shown("Talking") && shown("Stopping") && shown("Commands"));
    CHECK(contains(".crossplay/team.ini", "# This is the team of the chat room."));
    CHECK(contains(".crossplay/team.ini", "me = Sam\n")
          && contains(".crossplay/team.ini", "role = Teammate\n"));
    CHECK(contains("mock/claude-1.input", "# Rules of the chat"));
    check_no_chinese(buffer_string(&output));

    /* Reopen the same project: saved chat and usage return, still all English at 80 columns. */
    static const Step again[] = {
        {"To Kay\n  Back again\n  Hello Sam, ready to help.", "/who" ENTER, NULL},
        {"1 answer · input 1,500, output 42 tokens", ESCAPE "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
    CHECK(!shown("Use this team?"));
    check_no_chinese(buffer_string(&output));

    columns = 100;
    process_setenv("CROSSPLAY_LANG", saved_lang);
    free(saved_lang);
    lang_english = false;
    work = saved_work;
    buffer_free(&base);
}

/* test_tui MOCK FOLDER */
int main(int argc, char **argv)
{
    if (argc != 3) {
        return 2;
    }
    mock = argv[1];
    folder_create(argv[2]);
    process_setenv("TERM", "xterm-256color");
    process_setenv("WT_SESSION", NULL);
    process_setenv("COLORTERM", "truecolor");
    /* A name with a space and Chinese characters, because real folders have them. */
    Buffer path = {0};
    buffer_format(&path, "%s/專案 資料夾", argv[2]);
    folder_create(path.data);
    work = path.data;
    test_first_time();
    test_change_me();
    test_other_name();
    test_sizes();
    test_cancel();
    test_usage();
    test_confirmation();
    test_changed_roster();
    test_busy();
    test_receiver();
    test_receiver_line();
    test_side();
    test_menu();
    test_ideas();
    test_looking_back();
    test_copy();
    test_leaving();
    test_colors();
    test_full();
    test_nobody();
    test_not_saved();
    test_too_big();
    test_unknown_command();
    test_long_status();
#ifndef _WIN32
    test_linked_roster();
#endif
    test_english(argv[2]);
    buffer_free(&output);
    free(folder);
    free(work);
    return check_failures != 0;
}
