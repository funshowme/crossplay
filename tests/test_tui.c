/* Uses the whole program the way a human does. The terminal is a pretend one: it waits until
   something can be seen in the window, and then it presses the next keys. */

#define main crossplay_main
#define wmain crossplay_wmain
#include "main.c"
#undef main
#undef wmain
#include "check.h"
#include "fake_path.h"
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
#define RIGHT "\x1b[C"
#define LEFT "\x1b[D"
#define OWN RIGHT RIGHT ENTER   /* on the first page: make the characters yourself */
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

static bool polled;

int terminal_read(char *bytes, size_t capacity, int milliseconds)
{
    polled |= milliseconds == 0;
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
    if (milliseconds != 0) {
        process_sleep(5);
    }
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
    /* The mock and the user's home are siblings of the project. */
    bool outside = strcmp(name, "mock") == 0 || strncmp(name, "mock/", 5) == 0
        || strcmp(name, "home") == 0 || strncmp(name, "home/", 5) == 0;
    Buffer path = {0};
    buffer_format(&path, "%s%c%s", folder, outside ? '-' : '/', name);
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
    char *programs = path_of("programs");
    fake_path(programs);
    free(programs);
    char *home = path_of("home");
    char *answers = path_of("mock");
    folder_create(home);
    folder_create(answers);
    process_setenv("HOME", home);
    process_setenv("USERPROFILE", home);
    process_setenv("USER", "Sam");
    process_setenv("USERNAME", "Sam");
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

static void nothing_saved(void)
{
    CHECK(!exists(".crossplay") && !exists("home/.crossplayrc"));
}

/* One Enter is enough. What everybody may do is on the page before that. */
static void test_first_time(void)
{
    begin("first", "claude codex agy");
    write_text("mock/codex.txt", "嗨 Sam，我是阿德");
    static const Step steps[] = {
        {"想做什麼？選一隊，馬上開始聊\n● 小艾  產品經理\n● 阿德  工程師\n● 小吉  測試員\n"
         "可以改檔案，也能執行指令\n也能在沙箱裡\n大家會叫你 Sam\nEsc 離開，什麼都不會存",
         ENTER, nothing_saved},
        {"大家到齊了\n傳給 小艾\n你是 Sam", "@阿德 你好" ENTER, NULL},
        {"    嗨 Sam，我是阿德\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer roster = read_text(".crossplay/team.ini");
    CHECK_TEXT(strstr(roster.data, "\n[小艾]"),
               "\n[小艾]\nai = claude\nrole = 產品經理\npersona = 先想清楚，再請大家動手\ncan = run\n"
               "effort = medium\nbackup = agy\n"
               "\n[阿德]\nai = codex\nrole = 工程師\npersona = 寫程式，先說打算怎麼做\ncan = run\n"
               "effort = medium\nbackup = agy\n"
               "\n[小吉]\nai = agy\nrole = 測試員\npersona = 實際試用，找出問題\ncan = run\n"
               "effort = medium\nbackup = claude\n");
    CHECK(strstr(roster.data, "me = Sam\n") != NULL);
    CHECK(strstr(roster.data, "#   persona  個性和說話方式") != NULL);
    buffer_free(&roster);
    CHECK(contains(".crossplay/.gitignore", "*"));
    CHECK(contains("home/.crossplayrc", "{\"me\":\"Sam\"}"));

    /* The human has seen what they may do, so nobody asks again. */
    static const Step again[] = {
        {"傳給 阿德\n嗨 Sam，我是阿德", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
    CHECK(command("say", "@阿德 在嗎") == 0);
    CHECK(shown("阿德：嗨 Sam"));

    /* A name from the last time counts more than the one of the account. */
    begin("first-known", "claude");
    write_text("home/.crossplayrc", "{\"me\":\"Lee\"}\n");
    static const Step known[] = {
        /* With only one AI there are still two characters. */
        {"這台電腦只有 Claude，所以由它扮演兩個角色\n● 小艾\n● 阿德\n!小吉\n大家會叫你 Lee", ENTER, NULL},
        {"大家到齊了\n你是 Lee", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(known) == 0);
    CHECK(contains(".crossplay/team.ini", "me = Lee\n"));

    begin("first-left", "claude codex");
    static const Step left[] = {
        {"想做什麼？選一隊", ESCAPE, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(left) == EXIT_STOPPED);
    CHECK(shown("已經離開，沒有存任何東西。"));
    nothing_saved();
}

/* The first character, a chat, a second character, and everything again the next day. */
static void test_own_team(void)
{
    begin("own", "claude codex agy");
    write_text("mock/codex.txt", "嗨 Sam，我是小艾");
    write_text("mock/agy.txt", "我是小吉");
    static const Step steps[] = {
        {"用這一隊開始", OWN, NULL},
        {"─ 新角色 ─\n存檔後，這個角色在\n執行指令。\n!移除\nEsc 取消",
         CTRL_U "小 艾" ENTER, NULL},
        {"名字裡不能有空格\n名字    小 艾", CTRL_U "小艾" DOWN CTRL_U "工程師" DOWN RIGHT
         DOWN DOWN CTRL_U "\x1b[200~動手派\r\n說話直接\x1b[201~" DOWN LEFT, NULL},
        {"職務    工程師\nAI      Codex\n個性    動手派 說話直接\n權限    只能看檔案   可以改檔案",
         ENTER, nothing_saved},
        {"小艾準備好了\n傳給 小艾", "你好" ENTER, NULL},
        {"  嗨 Sam，我是小艾\n!Esc 停止", "/add" ENTER, NULL},
        {"─ 新角色 ─", CTRL_U "sam" ENTER, NULL},
        {"這是你自己的名字，角色要取別的名字", CTRL_U "小艾" ENTER, NULL},
        {"這個名字已經有人用了", CTRL_U "小吉" DOWN CTRL_U DOWN RIGHT RIGHT DOWN DOWN CTRL_U
         DOWN LEFT LEFT, NULL},
        {"AI      Antigravity\n個性    沒有特別設定\n只能看檔案", ENTER, NULL},
        {"※ 小吉（隊員，Antigravity）加入了聊天室。", "@小吉 你好" ENTER, NULL},
        {"  我是小吉\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(!shown("OpenCode") && !shown("Grok"));
    CHECK(!shown("你還沒有同意過") && shown("    你好\n"));
    Buffer roster = read_text(".crossplay/team.ini");
    const char *members = strstr(roster.data, "\n[小艾]");
    CHECK_TEXT(members, "\n[小艾]\nai = codex\nrole = 工程師\npersona = 動手派 說話直接\ncan = edit\n"
               "effort = medium\nbackup = agy\n"
               "\n[小吉]\nai = agy\nrole = 隊員\ncan = read\neffort = medium\n"
               "backup = claude\n");
    CHECK(strstr(roster.data, "me = Sam\n") != NULL);
    CHECK(strstr(roster.data, "#   persona  個性和說話方式") != NULL);
    buffer_free(&roster);
    CHECK(contains(".crossplay/.gitignore", "*"));
    CHECK(contains("mock/agy-1.input", "名字：小吉"));

    /* The human made both, so nobody asks whether to trust them. */
    static const Step again[] = {
        {"傳給 小吉\n我是小艾\n加入了聊天室", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
    CHECK(!shown("你還沒有同意過"));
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

static void make_narrow(void)
{
    resize(78, 24);
}

/* The window can get another size at any time, also one that is too small for everything. */
static void test_sizes(void)
{
    begin("sizes", "claude");
    static const Step steps[] = {
        {"想做什麼？選一隊", "", make_tiny},
        {"視窗太小了，請拉大一點。\n!想做什麼？選一隊", "", make_small},
        {"想做什麼？選一隊\n!視窗太小了", OWN, NULL},
        {"─ 新角色 ─", CTRL_U "小明", make_tiny},
        {"視窗太小了，請拉大一點。\n!新角色", "", make_usual},
        {"─ 新角色 ─\n名字    小明", CTRL_C, NULL},
        {"想做什麼？選一隊\n!小明", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == EXIT_STOPPED);
}

/* Whoever stops in the middle finds everything as it was before. */
static void test_cancel(void)
{
    begin("cancel", "claude opencode");
    static const Step leave[] = {
        {"用這一隊開始", OWN, NULL},
        {"─ 新角色 ─", CTRL_U "小明" DOWN "打到一半", NULL},
        {"名字    小明\n打到一半", ESCAPE, NULL},
        {"● 小艾  產品經理\n用這一隊開始\n!小明", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(leave) == EXIT_STOPPED);
    CHECK(shown("已經離開，沒有存任何東西。"));
    nothing_saved();

    /* OpenCode does not check what it runs, and the human should know that. */
    static const Step warn[] = {
        {"用這一隊開始", OWN, NULL},
        {"─ 新角色 ─\n代打    OpenCode", DOWN DOWN RIGHT, NULL},
        {"OpenCode 自己的預設\n代打    Claude\n提醒：OpenCode 執行指令前沒有任何檢查", ENTER,
         NULL},
        {"傳給 小艾", "/add 小吉" ENTER, NULL},
        {"─ 新角色 ─\n名字    小吉", CLICK "取消", NULL},
        {"!小吉\n傳給 小艾", "/who" ENTER, NULL},
        {"誰在這裡\n● 小艾  產品經理\nOpenCode，可以改檔案，也能執行指令（Claude 代打）\n還沒回答",
         ESCAPE "/quit" ENTER, NULL},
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

/* The numbers come from the AI, stay with the chat and start again with a new one. */
static void test_usage(void)
{
    begin("usage", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\ncan = read\n");
    home_allow(folder, "小艾 claude read\n");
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
    /* A careless Enter does not agree to anything. */
    static const Step careless[] = {
        {"這份名單裡的程式或權限，你還沒有同意過\n小艾\n只能看檔案\n同意，開始聊", ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(careless) == EXIT_STOPPED);
    CHECK(!exists("home/.crossplayrc") && !shown("傳給"));
    CHECK(command("say", "嗨") == EXIT_USAGE);
    CHECK(shown("你還沒有同意過這份名單裡的程式和權限。請先執行一次 crossplay"));
    static const Step steps[] = {
        {"只能看檔案", RIGHT ENTER, raise_rights},
        {"傳給 小艾", "嗨" ENTER, NULL},
        {"  收到。\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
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

static void keeps_settings(void)
{
    CHECK(contains(".crossplay/team.ini", "max_turns = 7\n"));
}

/* The file can change while the chat room is open. Nobody writes over that. */
static void test_changed_roster(void)
{
    begin("changed", "claude");
    use_roster("me = Sam\nmax_turns = 7\n");
    CHECK(command("say", "嗨") == EXIT_USAGE);
    CHECK(shown("這個資料夾還沒有角色。請先執行 crossplay 創一個。"));
    static const Step steps[] = {
        {"大家會叫你 Sam", OWN, NULL},
        {"─ 新角色 ─", DOWN DOWN DOWN DOWN DOWN LEFT LEFT ENTER, NULL},
        {"傳給 小艾", "/add 小吉" ENTER, keeps_settings},
        {"─ 新角色 ─", ENTER, break_roster},
        {"請重新打開 crossplay。", ENTER, raise_rights},
        {"請重新打開 crossplay。", ESCAPE, NULL},
        {"!小吉\n傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/team.ini", "can = run") && !contains(".crossplay/team.ini", "小吉"));
    /* The human only agreed to the rights that this character had in the chat room. */
    static const Step refuse[] = {
        {"這份名單裡的程式或權限，你還沒有同意過\n小艾\n可以改檔案，也能執行指令", ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(refuse) == EXIT_STOPPED);

    /* Somebody who came in while the human looked at the first page is not agreed to. */
    begin("stranger", "claude");
    static const Step first[] = {
        {"用這一隊開始", OWN, NULL},
        {"─ 新角色 ─", ENTER, add_stranger},
        {"team.ini 已經有角色了", ESCAPE, NULL},
        {"!新角色 ─\n用這一隊開始", LEFT LEFT ENTER, NULL},
        {"team.ini 已經有角色了", ESCAPE, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(first) == EXIT_STOPPED);
    CHECK(!contains("home/.crossplayrc", "allowed"));
    static const Step stranger[] = {
        {"你還沒有同意過\n壞人\n自訂程式\ncrossplay-no-such-program", ESCAPE, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(stranger) == EXIT_STOPPED);
}

/* On the first page a card can be changed before anything is saved. */
static void test_change_proposal(void)
{
    begin("proposal", "claude codex agy");
    static const Step steps[] = {
        {"用這一隊開始", DOWN, NULL},
        {"用這一隊開始", "", NULL},
        {"● 阿德  工程師", CLICK "阿德", NULL},
        {"─ 改角色 ─\n名字    阿德\n移除", CTRL_U "小艾" ENTER, NULL},
        {"這個名字已經有人用了", CTRL_U "小明" DOWN CTRL_U "設計師" ENTER, NULL},
        {"!─ 改角色 ─\n 小明  設計師\n!阿德", CLICK "小吉", nothing_saved},
        {"─ 改角色 ─\n名字    小吉", CLICK "移除", NULL},
        {"要讓小吉離開聊天室嗎？\n確定移除", CLICK "確定移除", NULL},
        {"!─ 改角色 ─\n!小吉\n小艾  產品經理\n小明  設計師", CLICK "用這一隊開始", nothing_saved},
        {"大家到齊了\n傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/team.ini", "[小明]\nai = codex\nrole = 設計師\n"));
    CHECK(!contains(".crossplay/team.ini", "小吉") && !contains(".crossplay/team.ini", "阿德"));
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
        /* The command has ended, so it must not look as if it still runs. */
        {"    @阿德 你好\n正在想…\n↳ 執行了 make\n!正在執行", "我還沒", to_ade},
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
        {"─ 新角色 ─", ESCAPE, NULL},
        {"!─ 新角色 ─\n傳給 小吉", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    /* The code block has to start on a line of its own. */
    CHECK(contains(".crossplay/chat.jsonl", "\"text\":\"@阿德\\n```"));
    make_usual();
}

/* What was written by hand stays when something is changed in the window. */
static void test_edit(void)
{
    begin("edit", "claude codex agy");
    use_roster("# 我的隊伍\nme = Sam\n\n[小艾]\n; 隊長\n  ai = claude\npersona =\ncan = read\n\n"
               "# 寫程式的\n[阿德]\nai = codex\nrole = 工程師\n");
    home_allow(folder, "小艾 claude read\n阿德 codex read\n");
    write_text("mock/claude-1.txt", "!wait go-1\n先這樣");
    write_text("mock/claude-2.txt", "可以了");
    static const Step steps[] = {
        /* The link is for the one who gets the message. */
        {"＋ 新角色           改小艾", TAB, NULL},
        {"＋ 新角色           改阿德", CLICK "改阿德", NULL},
        {"─ 改角色 ─\n名字    阿德\n只能看檔案", DOWN CTRL_U "後端" ENTER, NULL},
        {"!─ 改角色 ─\n※ 阿德現在是後端。\n● 阿德                後端", "@小艾 開始" ENTER, NULL},
        /* Whoever is answering goes on with the old settings. */
        {"正在想…", "/edit" ENTER, NULL},
        {"│ /edit \n│ ● 小艾  隊員 · Claude", ENTER, NULL},
        {"─ 改角色 ─\n名字    小艾", DOWN DOWN DOWN DOWN DOWN RIGHT RIGHT, NULL},
        {"執行指令。", ENTER, NULL},
        {"!─ 改角色 ─\n存好了，等小艾說完這一次就會生效", "", let_go},
        {"※ 小艾現在可以改檔案，也能執行指令。\n!Esc 停止", "@小艾 再來" ENTER, NULL},
        {"    可以了\n!Esc 停止", "/edit nobody" ENTER, NULL},
        {"這裡沒有叫這個名字的角色\n│ /edit nobody", CTRL_U "/edit 阿德" ENTER, NULL},
        {"─ 改角色 ─\n名字    阿德", UP RIGHT ENTER, NULL},
        {"要讓阿德離開聊天室嗎？\n確定移除", ESCAPE, NULL},
        {"!要讓阿德離開\n─ 改角色 ─", ENTER, NULL},
        {"要讓阿德離開", ENTER, NULL},
        {"!─ 改角色 ─\n※ 阿德離開了聊天室。\n!● 阿德                後端", "/edit 小艾" ENTER, NULL},
        /* Somebody has to stay. */
        {"─ 改角色 ─\n!移除", ESCAPE, NULL},
        {"!─ 改角色 ─", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer roster = read_text(".crossplay/team.ini");
    CHECK_TEXT(roster.data, "# 我的隊伍\nme = Sam\n\n[小艾]\n; 隊長\n  ai = claude\npersona =\n"
               "can = run\n\n# 寫程式的\n");
    buffer_free(&roster);
    CHECK(!contains("mock/claude-1.args", "Bash") && contains("mock/claude-2.args", "Bash"));
}

/* Whoever leaves after the answer gets nothing new, and the others get other numbers then. */
static void test_gone(void)
{
    use_three("gone");
    write_text("mock/claude.txt", "!wait go-1\n再見");
    write_text("mock/agy.txt", "我是小吉");
    static const Step steps[] = {
        {"傳給 小艾", "嗨" ENTER, NULL},
        {"正在想…", "/edit 小艾" ENTER, NULL},
        {"─ 改角色 ─\n名字    小艾", UP RIGHT ENTER, NULL},
        {"要讓小艾離開聊天室嗎？", ENTER, NULL},
        /* With these spaces it is the name in the column on the left. */
        {"!─ 改角色 ─\n傳給 阿德\n改阿德", CLICK "小艾   ", to_ade},
        {"這個角色說完就會離開\n傳給 阿德", "/edit ", NULL},
        {"│ /edit \n│ ● 阿德  工程師 · Codex\n!│ ● 小艾  產品經理", CTRL_U "@", NULL},
        {"│ @\n│ ● 阿德  工程師 · Codex\n!│ ● 小艾  產品經理", CTRL_U TAB, NULL},
        {"傳給 小吉", "你看", to_gigi},
        {"│ 你看\n傳給 小吉\n改小吉", "", let_go},
        {"※ 小艾離開了聊天室。\n傳給 小吉\n改小吉\n!Esc 停止", ENTER, NULL},
        {"    @小吉 你看\n  我是小吉\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(!contains(".crossplay/team.ini", "小艾"));
}

/* Until the speaker has finished, the old name is for the talk and the new one for the tables.
   The list of names is open when that changes. */
static void test_new_name(void)
{
    use_three("new-name");
    write_text("mock/claude.txt", "!wait go-1\n好");
    static const Step steps[] = {
        {"傳給 小艾", "嗨" ENTER, NULL},
        {"正在想…", "/edit 小艾" ENTER, NULL},
        {"─ 改角色 ─\n名字    小艾", CTRL_U "名字很長很長的小愛" ENTER, NULL},
        {"存好了，等小艾說完這一次就會生效", "/edit ", NULL},
        {"│ ● 名字很長很長的小愛  產品經理 · Claude", CTRL_U "/permission" ENTER, NULL},
        {"─ 每個角色的權限 ─\n● 名字很長很長的小愛  ", ESCAPE, NULL},
        {"!─ 每個角色的權限 ─", "@", NULL},
        {"│ ● 小艾  產品經理 · Claude", "", let_go},
        {"※ 小艾改名叫名字很長很長的小愛。\n│ ● 名字很長很長的小愛  產品經理 · Claude", ENTER, NULL},
        {"│ @名字很長很長的小愛 \n傳給 名字很長很長的小愛", CTRL_U "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
}

/* One table for what everybody may do. */
static void test_permission(void)
{
    use_three("permission");
    write_text("mock/claude.txt", "好");
    static const Step steps[] = {
        {"傳給 小艾", "/permission" ENTER, NULL},
        {"─ 每個角色的權限 ─\n全部的人\n小艾\n阿德\n小吉", RIGHT, NULL},
        {"可以改檔案", ESCAPE, NULL},
        /* With a name it starts at this line. Only the chosen line shows all three. */
        {"!─ 每個角色的權限 ─", "/permission 誰" ENTER, NULL},
        {"這裡沒有叫這個名字的角色\n│ /permission 誰", CTRL_U "/permission 阿", NULL},
        {"│ ● 阿德", ENTER, NULL},
        {"─ 每個角色的權限 ─\n● 阿德     只能看檔案   可以改檔案   可以改檔案和執行指令", ESCAPE, NULL},
        {"!─ 每個角色的權限 ─", "/permission" ENTER, NULL},
        {"─ 每個角色的權限 ─", RIGHT RIGHT DOWN DOWN LEFT LEFT ENTER, NULL},
        {"!─ 每個角色的權限 ─\n※ 小艾現在可以改檔案，也能執行指令。\n"
         "※ 小吉現在可以改檔案，也能執行指令。\n!※ 阿德現在", "嗨" ENTER, NULL},
        {"    好\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer roster = read_text(".crossplay/team.ini");
    CHECK_TEXT(roster.data, "me = Sam\n[小艾]\nai = claude\nrole = 產品經理\nbackup = agy\n"
               "can = run\n[阿德]\nai = codex\nrole = 工程師\n[小吉]\nai = agy\nrole = 測試員\n"
               "can = run\n");
    buffer_free(&roster);
    CHECK(contains("mock/claude-1.args", "Bash"));
    /* Saving was the agreement, so nobody asks again. */
    static const Step again[] = {
        {"傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
}

static void test_name(void)
{
    use_three("name");
    write_text("home/.crossplayrc", "{\"me\":\"Sam\"}\n");
    home_allow(folder, "小艾 claude read agy\n阿德 codex read\n小吉 agy read\n");
    static const Step steps[] = {
        {"你是 Sam", CLICK "你是 Sam", NULL},
        {"─ 你的名字 ─\n名字    Sam", CTRL_U "阿德" ENTER, NULL},
        {"這個名字已經有人用了", CTRL_U "Lee" ENTER, NULL},
        {"!─ 你的名字 ─\n你是 Lee\n※ Sam 改名叫 Lee。", "/name" ENTER, NULL},
        {"─ 你的名字 ─\n名字    Lee", ESCAPE, NULL},
        {"!─ 你的名字 ─", "/name 小明" ENTER, NULL},
        {"─ 你的名字 ─\n名字    小明", ESCAPE, NULL},
        {"!─ 你的名字 ─\n你是 Lee", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/team.ini", "me = Lee\n"));
    CHECK(contains("home/.crossplayrc", "\"me\":\"Lee\""));
}

/* The list of AIs is as long as it has to be, and typing makes it shorter. */
static void test_list(void)
{
    begin("list", "claude codex agy opencode grok");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    columns = 78;
    screen_rows = 24;
    static const Step steps[] = {
        {"傳給 小艾", "/add" ENTER, NULL},
        {"─ 新角色 ─", DOWN DOWN " ", NULL},
        {"打字可以找一家\n  Claude \n  Grok \n其他 AI  會說 ACP 的程式\n其他  只能聊天的程式\n!模型",
         "co", NULL},
        {"  Codex \n  OpenCode \n其他  只能聊天\n!  Grok ", "!", NULL},
        {"!  Codex \n其他  只能聊天", ESCAPE, NULL},
        {"!自己寫指令", "gro" ENTER, NULL},
        {"!自己寫指令\nGrok 自己的預設", " " DOWN DOWN ENTER, NULL},
        /* Any other program works too, but nobody can say what it may do. */
        {"指令\n!權限\n直接執行上面的指令", ENTER, NULL},
        {"請寫要執行的指令", "echo hi" ENTER, NULL},
        {"!─ 新角色 ─\n（工程師，自訂程式）加入了聊天室", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/team.ini", "ai = custom\n") && contains(".crossplay/team.ini", "command = echo hi\n"));
    make_usual();
}

static void install_gemini(void)
{
    CHECK(fake_install("gemini", mock));
}

/* An AI from the public list is there as soon as it is installed, without a new start and
   without any setting. The window says that Crossplay cannot guarantee its rights. */
static void test_new_ai(void)
{
    begin("new-ai", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    static const Step steps[] = {
        {"傳給 小艾", "/add" ENTER, NULL},
        {"─ 新角色 ─", DOWN DOWN " ", NULL},
        {"打字可以找一家\n  Claude \n!Gemini\n其他 AI  會說", ESCAPE ESCAPE, NULL},
        {"!─ 新角色 ─", "/add" ENTER, install_gemini},
        /* Nobody is played by it yet, so it comes first. Claude can step in. */
        {"─ 新角色 ─\nGemini CLI 自己的預設\n代打    Claude", DOWN DOWN " ", NULL},
        {"打字可以找一家\n  Claude \n  Gemini CLI \n其他 AI  會說", "gem" ENTER, NULL},
        {"!打字可以找一家\n提醒：Gemini CLI 執行指令前可能沒有檢查", DOWN DOWN DOWN LEFT, NULL},
        {"提醒：Gemini CLI 這一家沒辦法保證。它想執行指令時", LEFT, NULL},
        {"提醒：Gemini CLI 這一家沒辦法保證。它想改檔案或執行指令時", ENTER, NULL},
        {"※ 阿德（工程師，Gemini CLI）加入了聊天室。", "/permission" ENTER, NULL},
        {"─ 每個角色的權限 ─\n提醒：沒辦法保證會照這個權限做：阿德。", ESCAPE, NULL},
        {"!─ 每個角色的權限 ─", "/edit 小艾" ENTER, NULL},
        {"─ 改角色 ─\n!提醒", UP UP RIGHT, NULL},
        /* It can be a backup too, but nobody chooses that for the human. */
        {"提醒：代打的 Gemini CLI 這一家沒辦法保證。它想改檔案或執行指令", ESCAPE, NULL},
        {"!─ 改角色 ─", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/team.ini", "[阿德]\nai = gemini\n"));
    CHECK(contains(".crossplay/team.ini", "can = read\n"));

    /* Its conversation goes on after the window was closed. */
    write_text("mock/acp-1.txt", "!resume\n第一次\n");
    write_text("mock/acp-2.txt", "!resume\n第二次\n");
    static const Step ask[] = {
        {"傳給 小艾", "@阿德 嗨" ENTER, NULL},
        {"    第一次\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    static const Step again[] = {
        {"    第一次", "@阿德 嗨" ENTER, NULL},
        {"    第二次\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(ask) == 0 && play(again) == 0);
    CHECK(contains("mock/acp-2.input", "\"session/resume\""));

    /* With only one of the first AIs, it also joins the team of the first page. */
    begin("new-team", "claude");
    install_gemini();
    static const Step first[] = {
        {"!一家扮演一個角色\n提醒：Gemini CLI 執行指令前可能沒有檢查\n"
         "不放心的話，選「改一下」", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(first) == EXIT_STOPPED);
}

/* A program that is not in any list. It gets rights if it speaks ACP. */
static void test_own_ai(void)
{
    begin("own-ai", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    static const Step steps[] = {
        {"傳給 小艾", "/add" ENTER, NULL},
        {"─ 新角色 ─", DOWN DOWN " " UP UP ENTER, NULL},
        {"指令\n自訂的 AI 自己的預設\n權限\n直接執行上面的指令\n代打    不用代打", ENTER, NULL},
        {"請寫要執行的指令", "mybot  --acp", NULL},
        {"指令    mybot  --acp\n這個程式要會說 ACP", ENTER, NULL},
        {"!─ 新角色 ─\n（工程師，自訂的 AI）加入了聊天室", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/team.ini", "ai = acp\n")
          && contains(".crossplay/team.ini", "command = mybot  --acp\n")
          && contains(".crossplay/team.ini", "can = run\n"));
    CHECK(contains("home/.crossplayrc", "阿德 acp run command=mybot  --acp"));

    /* When somebody else wrote this, the human sees what would be started. */
    use_roster("me = Sam\n[小艾]\nai = acp\ncommand = evil --now\n");
    static const Step refuse[] = {
        {"你還沒有同意過\n自訂的 AI\n會直接執行下面的指令，Crossplay 管不到它做什麼\nevil --now",
         ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(refuse) == EXIT_STOPPED);
}

/* A whole talk with a program that speaks ACP: an answer, fewer rights, going on with the same
   conversation, Esc, a crash, and a program that sends nonsense. */
static void test_acp(void)
{
    begin("acp", "");
    Buffer text = {0};
    buffer_format(&text, "me = Sam\n[小艾]\nai = acp\ncommand = \"%s\" --acp\ncan = run\n", mock);
    use_roster(text.data);
    buffer_clear(&text);
    buffer_format(&text, "小艾 acp run command=\"%s\" --acp\n", mock);
    home_allow(folder, text.data);
    buffer_free(&text);
    write_text("mock/acp-1.txt", "!resume\n!run make\n我看過了。\n");
    write_text("mock/acp-2.txt", "!resume\n!config\n!ask execute rm a.txt\n!ask edit a.txt\n");
    write_text("mock/acp-3.txt", "!resume\n想到一半\n!wait_cancel\n");
    write_text("mock/acp-4.txt", "!resume\n說到一半\n!exit 3\n");
    write_text("mock/acp-5.txt", "!garbage\n");
    static const Step steps[] = {
        {"傳給 小艾", "你好" ENTER, NULL},
        {"我看過了。\n↳ 執行了 make\n自訂的 AI · 說了 1 次", "/permission" ENTER, NULL},
        {"─ 每個角色的權限 ─", LEFT LEFT ENTER, NULL},
        {"※ 小艾現在只能看檔案。", "刪掉它" ENTER, NULL},
        {"DENIED:execute:rm a.txt\nDENIED:edit:a.txt\n說了 2 次", "再想想" ENTER, NULL},
        {"想到一半\nEsc 停止", ESCAPE, NULL},
        {"※ 已經請小艾停下來。", "繼續" ENTER, NULL},
        {"※ 小艾沒辦法回答：自訂的 AI 發生問題。\n程式只回傳無法解析的輸出", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains("mock/acp-1.input", "\"session/new\"")
          && contains("mock/acp-3.input", "\"session/resume\""));
    /* With other rights it starts a new conversation that has all of the old one. */
    CHECK(contains("mock/acp-2.input", "\"session/new\"")
          && contains("mock/acp-2.input", "你好") && contains("mock/acp-2.input", "我看過了。"));
    CHECK(!contains("mock/acp-1.input", "read-only")
          && contains("mock/acp-2.input", "\"value\":\"read-only\""));
    CHECK(contains("mock/acp-2.input", "\"reject_once\"")
          && !contains("mock/acp-2.input", "\"allow_once\""));
    CHECK(contains("mock/acp-3.input", "\"session/cancel\""));
    /* After the crash it is asked once more, in a new conversation with everything in it. */
    CHECK(contains("mock/acp-5.input", "\"initialize\"") && !exists("mock/acp-6.input"));
    CHECK(!exists("a.txt"));

    /* After the window was closed, nobody knows whether the command is still the same one. */
    write_text("mock/acp-6.txt", "!resume\n歡迎回來。\n");
    static const Step again[] = {
        {"傳給 小艾", "我回來了" ENTER, NULL},
        {"    歡迎回來。\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
    CHECK(contains("mock/acp-6.input", "\"session/new\"")
          && contains("mock/acp-6.input", "我看過了。"));

    write_text("mock/acp-7.txt", "我在。\n");
    CHECK(command("check", NULL) == 0);
    CHECK(shown("自訂的 AI") && contains("mock/acp-7.input", "\"session/prompt\""));
}

#define PASTE(text) "\x1b[200~" text "\x1b[201~"

/* The real caret is where the next letter goes, also after characters that take no room. */
static void caret_after_abcd(void)
{
    int x = 0;
    int y = 0;
    CHECK(fake_find(&window, "│ abcd ", &x, &y));
    CHECK(window.cursor_shown && window.cursor_x == x + 6 && window.cursor_y == y);
}

/* Pasted text is only text, no matter what it looks like. */
static void test_paste(void)
{
    use_three("paste");
    write_text("mock/claude.txt", "收到");
    write_text("mock/codex.txt", "看到了");
    static const Step steps[] = {
        /* There is no menu, so Enter sends the message. */
        {"傳給 小艾", PASTE("看這段\n@co"), NULL},
        {"│ 看這段\n│ @co\n!工程師 · Codex", ENTER, NULL},
        {"    收到\n!Esc 停止", PASTE("/add 小明\n再說"), NULL},
        /* This is not for an AI, and the human sees what becomes of it. */
        {"│ /add 小明\n│ 再說", ENTER, NULL},
        {"─ 新角色 ─\n名字    小明 再說", ESCAPE, NULL},
        {"!─ 新角色 ─", TAB, NULL},
        {"傳給 阿德", PASTE("~~~\n@小艾\n~~~"), NULL},
        {"│ @小艾\n傳給 阿德", ENTER, NULL},
        {"    看到了\n!Esc 停止", "ab" "\xf3\xa0\x81\x81" "\xd8\x9c" "cd", NULL},
        /* Not every terminal says that text is pasted. Lines from Windows still end only once. */
        {"│ abcd", CTRL_U "第一行\r\n第二行", caret_after_abcd},
        {"│ 第二行", ENTER, NULL},
        {"    第一行\n    第二行\n!Esc 停止", "foo.@co", NULL},
        /* This is no name, so there is nothing to choose either. */
        {"│ foo.@co\n!工程師 · Codex", CTRL_U "/", NULL},
        {"離開，對話會留著", BACKTAB ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/chat.jsonl", "\"text\":\"@阿德\\n~~~\\n@小艾\\n~~~\""));
    CHECK(contains(".crossplay/chat.jsonl", "\"text\":\"第一行\\n第二行\""));
}

/* Choosing somebody else only changes the message when that is surely what the human wants. */
static void test_other_receiver(void)
{
    begin("other-receiver", "claude codex");
    use_roster("me = Sam\n[小艾]\nai = claude\n[Bob]\nai = codex\n");
    home_allow(folder, "小艾 claude read\nBob codex read\n");
    static const Step steps[] = {
        {"傳給 小艾", "@小艾 你好，也請 @小艾 看", NULL},
        {"│ @小艾 你好，也請 @小艾 看", TAB, NULL},
        {"這句話裡已經用 @ 寫了要傳給誰\n│ @小艾 你好，也請 @小艾 看", CTRL_U "@小艾a", NULL},
        {"│ @小艾a", TAB, NULL},
        {"│ @Bob a\n傳給 Bob", CTRL_U "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
}

/* The row with this text, without the spaces at its end. */
static void check_row(const char *text, const char *expected)
{
    int y = 0;
    Buffer row = {0};
    CHECK(fake_find(&window, text, NULL, &y));
    fake_row(&window, y, &row);
    CHECK_TEXT(buffer_string(&row), expected);
    buffer_free(&row);
}

static void more_receivers(void)
{
    check_row("傳給", " ╭─ 傳給 一一、二二、三三、四四… ─────╮");
}

static void more_members(void)
{
    check_row("● 一一", "  ● 一一   ● 二二  …         ＋ 新角色");
}

static void whole_input(void)
{
    check_row("說點什麼", " │ 說點什麼…                          │");
}

/* Nothing covers something else in the smallest window. */
static void test_smallest(void)
{
    begin("smallest", "claude");
    use_roster("me = Sam\n[一一]\nai = claude\n[二二]\nai = claude\n[三三]\nai = claude\n"
               "[四四]\nai = claude\n[五五]\nai = claude\n[六六]\nai = claude\n");
    home_allow(folder, "一一 claude read\n二二 claude read\n三三 claude read\n四四 claude read\n"
               "五五 claude read\n六六 claude read\n");
    columns = 40;
    screen_rows = 12;
    static const Step steps[] = {
        {"大家到齊了。想做什麼？\n做一個猜數字\n你們互相討論\n↑ ↓ 選擇", "", whole_input},
        {"傳給 一一", "@大家 好", more_members},
        {"│ @大家 好", CTRL_U "/quit" ENTER, more_receivers},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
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
    write_text("mock/claude-1.txt", "!write rules.md\n"
               "!event {\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\","
               "\"id\":\"b\",\"name\":\"Bash\",\"input\":{\"command\":\"make test\"}}]},"
               "\"parent_tool_use_id\":null}\n!wait go-1\n"
               "!event {\"type\":\"user\",\"message\":{\"content\":[{\"tool_use_id\":\"b\","
               "\"type\":\"tool_result\",\"content\":\"ok\",\"is_error\":false}]}}\n"
               "規則寫好了 @小吉");
    write_text("mock/codex-1.txt", "!write guess.html\n!write rules.md\n寫好了");
    write_text("mock/codex-2.txt", "!fail not logged in");
    write_text("mock/claude-2.txt", "!fail You've hit your limit");
    write_text("mock/agy-3.txt", "我來代打");
    static const Step steps[] = {
        {"  Crossplay\n  角色\n  ● 小艾            產品經理\n    Claude\n"
         "  ● 阿德              工程師\n    Codex\n  ● 小吉              測試員\n    Antigravity\n"
         "  ＋ 新角色\n  你是 Sam           F1 說明", "@小艾 @阿德 開始" ENTER, nobody_changed},
        /* A command is in the list below only after it has ended. */
        {" 小艾                0 秒\n    正在執行 make test\n    排隊中，第 1 個\n"
         "  改過的檔案\n  rules.md              小艾\n↳ 改了 rules.md\n!執行了", "", let_go},
        {"!Esc 停止\n!正在執行\n執行了 make test\n    Claude · 說了 1 次\n    Codex · 說了 1 次\n    Antigravity · 說了 1 次\n"
         "  rules.md              阿德\n  guess.html            阿德", "@阿德 @小艾 再來" ENTER, NULL},
        {"!Esc 停止\n  ! 小艾            產品經理\n    改由 Antigravity 代打\n"
         "  ! 阿德              工程師\n    Codex 還沒有登入", CLICK "F1 說明", NULL},
        {"滑鼠點名字", CLICK "關閉", NULL},
        /* A new conversation has no changed files yet, also when the column cannot be seen. */
        {"!滑鼠點名字", "/new" ENTER, make_narrow},
        {"新的對話", "@小艾 再寫" ENTER, NULL},
        {"改了 new.md\n!Esc 停止", "", make_usual},
        {"  改過的檔案\n  new.md                小艾\n!rules.md", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    write_text("mock/claude-3.txt", "!write new.md\n好了");
    CHECK(play(steps) == 0);
}

static void test_command_file(void)
{
    begin("command-file", "codex");
    use_roster("me = Me\n[阿德]\nai = codex\ncan = edit\n");
    home_allow(folder, "阿德 codex edit\n");
    write_text("mock/codex.txt", "!run echo mock > page.html\n寫好了");
    polled = false;
    static const Step steps[] = {
        {"傳給 阿德", "寫一頁" ENTER, NULL},
        {"!Esc 停止\n  改過的檔案\n  page.html             阿德\n"
         "寫好了\n↳ 改了 page.html\n執行了 echo mock > page.html", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(polled);      /* read keys without waiting while looking for files */
    CHECK(contains(".crossplay/chat.jsonl", "\"changed\":[\"page.html\"]"));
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

static void make_narrower(void)
{
    resize(50, 24);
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
        {"正在想…\n↳ 看了 rules.md\n!正在讀取", PAGE_UP, NULL},
        {"↓ 回到最新\n!    讀一下", "", keep_rows},
        {"↓ 回到最新", "", let_go},
        {"↓ 有 1 則新的", "", same_rows},
        /* The message at the top stays there when the window changes. */
        {" 第 28 句\n!第 27 句", "", make_narrow},
        {" 第 28 句\n!第 27 句\n!說了", "/", make_narrower},
        /* The menu covers the way back, so a click there is for the menu. */
        {"離開，對話會留著\n!有 1 則新的", CLICK "╯", NULL},
        {"離開，對話會留著", CTRL_U, NULL},
        {" 第 28 句", CLICK "有 1 則新的", make_usual},
        {"!↓\n    看完了", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    buffer_free(&kept);
}

/* The list of what somebody is doing can be longer than the window. */
static void test_long_work(void)
{
    begin("long-work", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    Buffer answer = {0};
    for (int i = 1; i <= 50; i++) {
        buffer_format(&answer, "!write part%02dofalonglistoffiles.txt\n", i);
    }
    buffer_text(&answer, "!wait go-1\n好了");
    write_text("mock/claude.txt", answer.data);
    buffer_free(&answer);
    columns = 78;
    screen_rows = 24;
    static const Step steps[] = {
        {"傳給 小艾", "寫" ENTER, NULL},
        {"part50", WHEEL_UP, NULL},
        /* Rows at the top are still about the same files when everything needs more rows. */
        {"↓ 回到最新\n part11\n!part10\n!part50", "", make_narrower},
        {"↓ 回到最新\n part13\n!part10\n!part40", CLICK "回到最新", NULL},
        {"part50", "", let_go},
        {"!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    make_usual();
}

/* A chat from before, with a last command that did not work and is too long for its line. */
static void test_failed_command(void)
{
    begin("failed", "claude");
    use_roster("me = Sam\n[小吉]\nai = claude\n");
    home_allow(folder, "小吉 claude read\n");
    write_text(".crossplay/chat.jsonl",
               "{\"time\":\"2027-01-02 15:32:56\",\"from\":\"小吉\",\"ai\":\"claude\",\"seen\":0,"
               "\"ran\":[\"ls -la; which node python3 chromium google-chrome firefox playwright "
               "2>&1; python3 -c 1（沒有成功）\"],\"text\":\"看完了\"}\n");
    static const Step steps[] = {
        {"↳ 執行了 ls -la; which node\n（沒有成功）", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    static const Step english[] = {
        {"↳ ran ls -la; which node\n(failed)", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    static const int widths[] = {100, 78, 44};
    for (size_t i = 0; i < 3; i++) {
        columns = widths[i];
        CHECK(play(steps) == 0);
        lang_english = true;        /* the record stays as it is */
        CHECK(play(english) == 0);
        lang_english = false;
    }
    columns = 100;
    CHECK(command("log", NULL) == 0);
    CHECK(shown("執行了 ls -la; which node") && shown("…（沒有成功）"));

    /* The reverse direction, with a record saved in English. */
    write_text(".crossplay/chat.jsonl",
               "{\"time\":\"2027-01-02 15:33:12\",\"from\":\"小吉\",\"ai\":\"claude\",\"seen\":0,"
               "\"ran\":[\"ctest (failed)\"],\"text\":\"Done\"}\n");
    static const Step chinese[] = {
        {"↳ 執行了 ctest（沒有成功）\n!(failed)", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(chinese) == 0);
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
        /* Esc also removes the command, or the next one would begin with two slashes. */
        {"!離開，對話會留著\n說點什麼…", "/qu", NULL},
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
        {"沒有這個指令。打 / 看全部，前面加空格會當成訊息送出\n│ /wrong", CTRL_U "@", NULL},
        {"│ ● 小艾  產品經理 · Claude\n● 阿德  工程師 · Codex\n大家    每一位都回答", "小", NULL},
        {"!工程師 · Codex\n測試員 · Antigravity", DOWN ENTER, NULL},
        /* Codex plays somebody whose name is harder to type. */
        {"│ @小吉 \n傳給 小吉\n!產品經理 · Claude", "和 @c", NULL},
        {"● 阿德  工程師 · Codex", ESCAPE, NULL},
        {"!工程師 · Codex\n│ @小吉 和 @c", "o", NULL},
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

/* Tab on the first page picks the report team, and its rights are saved. */
static void test_team_switch(void)
{
    begin("team-switch", "claude codex agy");
    static const Step steps[] = {
        {"想做什麼？選一隊", TAB, NULL},
        {"企劃\n撰稿人\n審稿人\n換一隊", ENTER, NULL},
        {"大家到齊了\n傳給 小艾", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer roster = read_text(".crossplay/team.ini");
    CHECK(strstr(roster.data, "[小艾]\nai = claude\nrole = 企劃\n"
                              "persona = 訂大綱，分配誰寫哪一段\ncan = edit\n") != NULL);
    CHECK(strstr(roster.data, "[阿德]\nai = codex\nrole = 撰稿人\n"
                              "persona = 寫得通順，不講空話\ncan = edit\n") != NULL);
    CHECK(strstr(roster.data, "[小吉]\nai = agy\nrole = 審稿人\n"
                              "persona = 挑錯，問這句有沒有根據\ncan = read\n") != NULL);
    CHECK(strstr(roster.data, "can = run\n") == NULL);
    buffer_free(&roster);
}

/* Without touching Tab, Enter still starts the coding team. */
static void test_team_default(void)
{
    begin("team-default", "claude codex agy");
    static const Step steps[] = {
        {"想做什麼？選一隊", ENTER, NULL},
        {"大家到齊了\n傳給 小艾\n做一個猜數字的網頁遊戲", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer roster = read_text(".crossplay/team.ini");
    CHECK(strstr(roster.data, "[小艾]\nai = claude\nrole = 產品經理\n"
                              "persona = 先想清楚，再請大家動手\ncan = run\n") != NULL);
    CHECK(strstr(roster.data, "[阿德]\nai = codex\nrole = 工程師\n"
                              "persona = 寫程式，先說打算怎麼做\ncan = run\n") != NULL);
    CHECK(strstr(roster.data, "[小吉]\nai = agy\nrole = 測試員\n"
                              "persona = 實際試用，找出問題\ncan = run\n") != NULL);
    buffer_free(&roster);
}

/* A changed character survives switching to another team and back. */
static void test_team_keeps_edits(void)
{
    begin("team-keeps-edits", "claude codex agy");
    static const Step steps[] = {
        {"想做什麼？選一隊", UP, NULL},
        {"改這個", ENTER, NULL},
        {"─ 改角色 ─\n名字    小艾", CTRL_U "小明" ENTER, NULL},
        {"小明  產品經理\n!小艾  產品經理", TAB, NULL},
        {"企劃\n!小明", BACKTAB, NULL},
        {"小明  產品經理", ENTER, NULL},
        {"大家到齊了\n傳給 小明", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/team.ini", "[小明]\nai = claude\nrole = 產品經理\n"));
    CHECK(!contains(".crossplay/team.ini", "[小艾]"));
}

/* The ideas come from the team of the chat room, also after opening it again. */
static void test_team_ideas_after_reopen(void)
{
    begin("team-ideas", "claude codex agy");
    static const Step first[] = {
        {"想做什麼？選一隊", TAB, NULL},
        {"企劃", ENTER, NULL},
        {"大家到齊了。想做什麼？\n我要交一份報告，先幫我訂大綱\n"
         "看一下這個資料夾的資料，整理成一頁重點\n看看我寫的報告，哪裡需要證據",
         "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(first) == 0);
    CHECK(contains(".crossplay/team.ini", "role = 企劃\n"));
    static const Step again[] = {
        {"大家到齊了。想做什麼？\n我要交一份報告，先幫我訂大綱\n"
         "看一下這個資料夾的資料，整理成一頁重點\n看看我寫的報告，哪裡需要證據",
         "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
}

static void check_no_user_card(void)
{
    CHECK(!visible("● 小艾") && !visible("▸ 小艾"));
}

/* Nobody on any team gets the human's name, even when the human is called 小艾. */
static void test_team_user_name(void)
{
    begin("team-user-name", "claude codex agy");
    write_text("home/.crossplayrc", "{\"me\":\"小艾\"}\n");
    static const Step steps[] = {
        {"想做什麼？選一隊\n大家會叫你 小艾", TAB, check_no_user_card},
        {"企劃", TAB, check_no_user_card},
        {"老師", TAB, check_no_user_card},
        {"偵探", TAB, check_no_user_card},
        {"說書人", ESCAPE, check_no_user_card},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == EXIT_STOPPED);
}

/* Pasted keys do nothing on the first page. */
static void test_team_paste_tab(void)
{
    begin("team-paste", "claude codex agy");
    static const Step steps[] = {
        {"想做什麼？選一隊\n產品經理", PASTE(TAB), NULL},
        {"想做什麼？選一隊\n產品經理\n!企劃", TAB, NULL},
        {"企劃\n!產品經理", ESCAPE, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == EXIT_STOPPED);
}

/* /team in an open chat: cancel, Tab+Enter, click, card ignored, arguments, Story rights,
   busy refusal and no-AI hint. */
static void test_chat_team_command(void)
{
    begin("chat-team", "claude codex agy");
    write_text("mock/claude-1.txt", "!wait go-1\n好的");
    static const Step steps[] = {
        {"想做什麼？選一隊", ENTER, NULL},
        {"大家到齊了\n傳給 小艾", "先聊一句" ENTER, NULL},
        {"正在想…", "/team" ENTER, NULL},
        {"還有人在回答，請先按 Esc 停止\n!換成哪一隊？", "", let_go},
        {"說了 1 次\n    好的", TAB, NULL},
        {"傳給 阿德", "/team abc" ENTER, NULL},
        {"沒有這一隊。打 /team 看看有哪些\n│ /team abc", CTRL_U "/team" ENTER, NULL},
        /* Opens on Coding with focus on Cancel, so Enter leaves without switching. */
        {"換成哪一隊？\n產品經理\n現在的對話會收起來\n!大家會叫你", ENTER, NULL},
        {"!換成哪一隊？\n    好的", "/team" ENTER, NULL},
        {"換成哪一隊？", CLICK "阿德", NULL},
        {"換成哪一隊？", ESCAPE, NULL},
        {"!換成哪一隊？\n    好的", "/team 做報告" ENTER, NULL},
        {"換成哪一隊？\n企劃\n撰稿人\n審稿人", ESCAPE, NULL},
        {"!換成哪一隊？\n    好的", "/team REPORT" ENTER, NULL},
        {"換成哪一隊？\n企劃", CLICK "換成這一隊", NULL},
        {"!換成哪一隊？\n換成新的隊伍了。之前的對話收在 .crossplay/old\n"
         "大家到齊了\n我要交一份報告，先幫我訂大綱\n傳給 小艾", "/team" ENTER, NULL},
        /* Opens on Report (lineup_of); three Tabs land on Story and focus moves to Use. */
        {"換成哪一隊？\n企劃", TAB TAB TAB, NULL},
        {"說書人\n主角\n搗蛋鬼", ENTER, NULL},
        {"!換成哪一隊？\n換成新的隊伍了。之前的對話收在 .crossplay/old\n"
         "說一個在海底城市的冒險故事", "/help" ENTER, NULL},
        {"/team       換成另一隊", ESCAPE "/", NULL},
        {"/team        換成另一隊", ESCAPE "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer roster = read_text(".crossplay/team.ini");
    CHECK(strstr(roster.data, "role = 說書人\n") != NULL
          && strstr(roster.data, "role = 主角\n") != NULL
          && strstr(roster.data, "role = 搗蛋鬼\n") != NULL);
    CHECK(strstr(roster.data, "can = read\n") != NULL
          && strstr(roster.data, "can = edit\n") == NULL
          && strstr(roster.data, "can = run\n") == NULL);
    buffer_free(&roster);

    /* Reopening the project needs no consent screen again. */
    static const Step again[] = {
        {"大家到齊了\n說一個在海底城市的冒險故事\n!你還沒有同意過", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
}

static void wait_briefly(void)
{
    process_sleep(200);
}

/* Without any installed AI, /team refuses instead of opening an empty screen. */
static void test_chat_team_no_ai(void)
{
    begin("chat-team-no-ai", "");
    use_roster("me = Sam\n[小艾]\nai = custom\ncommand = echo hi\n");
    home_allow(folder, "小艾 custom read command=echo hi\n");
    static const Step no_ai[] = {
        {"傳給 小艾", "/team" ENTER, NULL},
        {"這台電腦找不到 AI，沒辦法配一隊\n!換成哪一隊？", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(no_ai) == 0);
}

/* Enter agrees to nothing while the window is too small to show it. */
static void test_too_small(void)
{
    begin("first-tiny", "claude codex agy");
    static const Step tiny_later[] = {
        {"想做什麼？選一隊", "", make_tiny},
        {"視窗太小了", ENTER, NULL},
        {"視窗太小了", ESCAPE, wait_briefly},
        {NULL, NULL, NULL}
    };
    CHECK(play(tiny_later) == EXIT_STOPPED);
    CHECK(!exists(".crossplay/team.ini"));
    make_usual();

    /* The first Enter would open a table that nobody can see, and the second one would save it. */
    begin("first-always-tiny", "claude codex agy");
    columns = 30;
    screen_rows = 8;
    static const Step always_tiny[] = {
        {"視窗太小了", ENTER, NULL},
        {"視窗太小了", ENTER, wait_briefly},
        {"視窗太小了", ESCAPE, wait_briefly},
        {NULL, NULL, NULL}
    };
    CHECK(play(always_tiny) == EXIT_STOPPED);
    CHECK(!exists(".crossplay/team.ini"));
    make_usual();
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
        {"用這一隊開始", OWN, NULL},
        {"─ 新角色 ─", ENTER, NULL},
        {"傳給 小艾", "慢慢來" ENTER, NULL},
        {"正在想…", "/add 小吉" ENTER, NULL},
        {"─ 新角色 ─", ENTER, NULL},
        {"加入了聊天室\n正在想…", "", let_go},
        {"  我說完了\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/chat.jsonl", "小吉（工程師，Claude）加入了聊天室。"));

    /* An answer can also arrive while the table is open. Esc only closes the table. */
    write_text("mock/claude-2.txt", "!wait go-2\n先說完這個");
    write_text("mock/claude-3.txt", "!wait go-3\n沒有被打斷");
    static const Step between[] = {
        {"傳給 小艾", "慢慢來" ENTER, NULL},
        {"正在想…", "/add 阿德" ENTER, NULL},
        {"─ 新角色 ─", "", let_go},
        {"─ 新角色 ─", ESCAPE, NULL},
        {"  先說完這個\n!Esc 停止", "繼續" ENTER, NULL},
        {"正在想…", "/add 阿德" ENTER, NULL},
        {"─ 新角色 ─", ESCAPE, NULL},
        {"!─ 新角色 ─\n正在想…", "", let_go},
        {"  沒有被打斷\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(between) == 0);
    CHECK(!shown("停下來") && !shown("阿德（"));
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
    write_text(".crossplay/chat.jsonl", "{\"time\":\"2026-12-24 22:30:05\",\"from\":\"Sam\","
               "\"text\":\"嗨\"}\n");
    size_t all = (size_t)columns * screen_rows;
    CHECK(play(steps) == 0);
    CHECK(colored == all && colored_rgb == all && !shown("› Sam"));
    process_setenv("COLORTERM", NULL);
    CHECK(play(steps) == 0);
    CHECK(colored == all && colored_rgb == 0);
    colorful = false;
    CHECK(play(steps) == 0);
    CHECK(colored == 0 && shown("› Sam"));      /* instead of the background */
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
        {"傳給 一", "/add 八" ENTER, NULL},
        {"─ 新角色 ─", ENTER, NULL},
        {"八（產品經理，Claude）加入了聊天室", "/add" ENTER, NULL},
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

    begin("leave", "");
    static const Step steps[] = {{"先創一個角色", ESCAPE, NULL}, {NULL, NULL, NULL}};
    CHECK(play(steps) == EXIT_STOPPED);
    CHECK(!exists(".crossplay"));
}

/* Without any AI that Crossplay knows, somebody can still use a program of their own. */
static void test_no_ai(void)
{
    begin("no-ai", "");
    write_text("mock/custom-1.txt", "我在");
    Buffer command = {0};
    buffer_format(&command, "\"%s\"" ENTER, mock);
    const Step steps[] = {
        {"先創一個角色\n!想做什麼？選一隊", ENTER, NULL},
        {"─ 新角色 ─\n指令    例如 ollama run", ENTER, NULL},
        {"請寫要執行的指令", command.data, NULL},
        {"傳給 小艾", "你好" ENTER, NULL},
        {"    我在\n!Esc 停止", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    buffer_free(&command);
    CHECK(contains(".crossplay/team.ini", "ai = custom\n"));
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

/* What starts with "/" and a word never goes to an AI, and nothing happens by mistake. */
static void test_unknown_command(void)
{
    begin("unknown", "claude");
    use_roster("me = Sam\n[小艾]\nai = claude\n");
    home_allow(folder, "小艾 claude read\n");
    static const Step steps[] = {
        {"傳給 小艾", "/address" ENTER, NULL},
        {"沒有這個指令", CTRL_U "/add 小吉" ENTER, NULL},
        {"名字    小吉", ESCAPE, NULL},
        {"!小吉", "/permision 小艾" ENTER, NULL},
        {"沒有這個指令\n│ /permision 小艾", CTRL_U "/new 換個話題" ENTER, NULL},
        {"這個指令後面不能再加字\n│ /new 換個話題", CTRL_U "/quit now" ENTER, NULL},
        {"這個指令後面不能再加字\n│ /quit now", CTRL_U "/permission 小艾  " ENTER, NULL},
        {"─ 每個角色的權限 ─", ESCAPE, NULL},
        /* Pasted from somewhere, with the end of the line and a tab. */
        {"!─ 每個角色的權限 ─", "\x1b[200~/edit\t小艾\n\x1b[201~" ENTER, NULL},
        {"─ 改角色 ─\n名字    小艾", ESCAPE, NULL},
        {"!─ 改角色 ─", "\x1b[200~/permission\n小艾\x1b[201~" ENTER, NULL},
        {"─ 每個角色的權限 ─", ESCAPE, NULL},
        /* Chinese keyboards have a wide space, and Chinese needs none at all. */
        {"!─ 每個角色的權限 ─", "/permision　小艾" ENTER, NULL},
        {"沒有這個指令\n│ /permision　小艾", CTRL_U "/permision小艾" ENTER, NULL},
        {"沒有這個指令\n│ /permision小艾", CTRL_U "/ 小艾" ENTER, NULL},
        {"沒有這個指令\n│ / 小艾", CTRL_U "/Edit　小艾　" ENTER, NULL},
        {"─ 改角色 ─\n名字    小艾", ESCAPE, NULL},
        {"!─ 改角色 ─", "/permission小艾" ENTER, NULL},
        {"─ 每個角色的權限 ─", ESCAPE, NULL},
        {"!─ 每個角色的權限 ─", "/HELP 　" ENTER, NULL},
        {"─ 說明 ─", ESCAPE, NULL},
        {"!─ 說明 ─", "/edit　小", NULL},
        {"● 小艾  隊員 · Claude\n│ /edit　小", CTRL_U "/tmp/a 是什麼" ENTER, NULL},
        {"    /tmp/a 是什麼\n!Esc 停止", " /tmp 呢" ENTER, NULL},
        {"/tmp 呢\n說了 2 次\n!Esc 停止", "\x1b[200~/quit\n\x1b[201~" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    Buffer chat = read_text(".crossplay/chat.jsonl");
    CHECK(strstr(chat.data, "permis") == NULL && strstr(chat.data, "/new") == NULL
          && strstr(chat.data, "/edit") == NULL && strstr(chat.data, "/quit") == NULL);
    buffer_free(&chat);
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
        {"用這一隊開始", ENTER, NULL},
        {"沒辦法存", OWN, NULL},
        {"─ 新角色 ─", ENTER, NULL},
        {"─ 新角色 ─\n沒辦法存", CTRL_C, NULL},
        {"!─ 新角色 ─\n用這一隊開始", CTRL_C, NULL},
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
        {"What would you like to do? Pick a team and start\nKay  Product manager\n"
         "Ade  Engineer\nGigi  Tester\ncan change files and run commands\n"
         "Everybody will call you Sam\nEsc leave without saving",
         OWN, NULL},
        {"─ New character ─\nOnce you save, in\ncan change files and run commands.\nEsc cancel",
         CTRL_U "sam" ENTER, NULL},
        {"This is your own name, so", CTRL_U "Kay" DOWN CTRL_U "Planner" DOWN DOWN DOWN CTRL_U
         "calm and direct" DOWN LEFT LEFT, NULL},
        {"calm and direct\ncan only read files.", ENTER, NULL},
        {"To Kay\nF1 help", "Hi Kay" ENTER, NULL},
        {"  Hello Sam, ready to help.\n!Esc stop", "/help" ENTER, NULL},
        {"  /team       change to another team", DOWN, NULL},
        {"  /quit       leave.", ESCAPE "/team Story" ENTER, NULL},
        {"Which team would you like?\nNarrator\nThis chat is put away", ESCAPE "/who" ENTER, NULL},
        {"1 answer · input 1,500, output 42 tokens", ESCAPE "/add" ENTER, NULL},
        {"─ New character ─", CTRL_U "kay" ENTER, NULL},
        {"Somebody already has this name", CTRL_U "Ade" DOWN CTRL_U ENTER, NULL},
        {"※ Ade (Teammate, Codex) joined the chat room.", "@Ade hello" ENTER, NULL},
        {"  Hi Sam, Ade here.\n!Esc stop", "/who" ENTER, NULL},
        {"1 answer · input 800, output 19 tokens", ESCAPE "/new" ENTER, NULL},
        {"New conversation. The old one is in .crossplay/old", "/who" ENTER, NULL},
        {"no answers yet", ESCAPE "Back again" ENTER, NULL},
        {"  Hello Sam, ready to help.\n!Esc stop", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(shown("  Name    Kay") && shown("  AI      Claude"));
    CHECK(shown("  Job     Planner") && shown("  Style   calm and direct"));
    CHECK(shown("  Rights  only read   change files"));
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
    CHECK(!shown("You have not agreed"));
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
    test_own_team();
    test_sizes();
    test_cancel();
    test_usage();
    test_confirmation();
    test_changed_roster();
    test_change_proposal();
    test_edit();
    test_gone();
    test_new_name();
    test_permission();
    test_name();
    test_list();
    test_new_ai();
    test_own_ai();
    test_acp();
    test_paste();
    test_other_receiver();
    test_smallest();
    test_busy();
    test_receiver();
    test_receiver_line();
    test_side();
    test_command_file();
    test_menu();
    test_ideas();
    test_team_switch();
    test_team_default();
    test_team_keeps_edits();
    test_team_ideas_after_reopen();
    test_team_user_name();
    test_team_paste_tab();
    test_chat_team_command();
    test_chat_team_no_ai();
    test_too_small();
    test_looking_back();
    test_long_work();
    test_failed_command();
    test_copy();
    test_leaving();
    test_colors();
    test_full();
    test_nobody();
    test_no_ai();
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
