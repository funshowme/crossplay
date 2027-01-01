/* Uses the whole program the way a human does. The terminal is a pretend one in this file:
   it waits until something is on the screen, and then it presses the next keys. */

#define main crossplay_main
#define wmain crossplay_wmain
#include "main.c"
#undef main
#undef wmain
#include "check.h"
#ifndef _WIN32
#include <unistd.h>
#endif

#define ENTER "\r"
#define ESCAPE "\x1b"
#define CTRL_C "\x03"
#define CTRL_U "\x15"

/* A message has two spaces in front. Without them the text could also be the first sign of
   an answer in the status line, when the pretend AI has not finished yet. */
typedef struct {
    const char *wait;           /* for this to be shown after the last keys */
    const char *keys;           /* and then press these */
    void (*first)(void);        /* something that happens just before that */
} Step;

static const Step *step;
static Buffer output;           /* everything the program printed since it was started */
static size_t seen;             /* where the output after the last keys begins */
static uint64_t since;

static char *work;              /* a folder that is empty when the tests start */
static char *folder;            /* the project of the current test */
static const char *mock;

/* These replace the functions of terminal_windows.c and terminal_posix.c. */

static void (*after_write)(void);   /* something that happens once, after the next output */

void terminal_write(int stream, const char *text, size_t length)
{
    (void)stream;
    buffer_add(&output, text, length);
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

bool terminal_colors(int stream)
{
    (void)stream;
    return false;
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
    return true;
}

void terminal_stop(void)
{
}

int terminal_read(char *bytes, size_t capacity, unsigned milliseconds)
{
    (void)milliseconds;
    if (step->wait != NULL && strstr(buffer_string(&output) + seen, step->wait) != NULL) {
        size_t length = strlen(step->keys);
        CHECK(length <= capacity);
        memcpy(bytes, step->keys, length);
        if (step->first != NULL) {
            step->first();
        }
        step++;
        seen = output.size;
        since = process_now_ms();
        return (int)length;
    }
    if (process_now_ms() - since > 10000) {
        CHECK_TEXT(buffer_string(&output) + seen, step->wait == NULL ? "(the end)" : step->wait);
        return -1;
    }
    process_sleep(5);
    return 0;
}

/* Starts the program, presses all the keys and returns the exit code. */
static int play(const Step *steps)
{
    step = steps;
    seen = 0;
    since = process_now_ms();
    buffer_clear(&output);
    int code = run(NULL, "", folder);
    CHECK(step->wait == NULL);
    return code;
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

/* Makes an empty project with its own home folder, where these AIs are installed. */
static void begin(const char *name, const char *installed)
{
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
        {"第 1 步：認識你 · Ctrl+C 離開，不會存", ENTER, NULL},
        {"※ 名字不能是空的。", "Sam" ENTER, NULL},
        {"接著創第一個 AI 角色，這個角色叫什麼名字？", "小 艾" ENTER, NULL},
        {"※ 名字裡不能有空格", CTRL_U "小艾" ENTER, NULL},
        {"由哪一家 AI 扮演小艾？", "4" ENTER, NULL},
        {"※ 沒有「4」這個選項。請輸入 1 到 3", "2" ENTER, NULL},
        {"小艾的職務是什麼？", "工程師" ENTER, NULL},
        {"小艾的個性和說話方式是什麼？", "\x1b[200~動手派\r\n說話直接\x1b[201~" ENTER, NULL},
        {"小艾能做什麼？", "2" ENTER, NULL},
        {"傳給 小艾 · /add 加角色", "你好" ENTER, NULL},
        {"  嗨 Sam，我是小艾", "/add" ENTER, NULL},
        {"角色叫什麼名字？", "sam" ENTER, NULL},
        {"※ 這是你自己的名字，AI 角色要取別的名字。"
         "想改自己的名字，請改 .crossplay/team.ini 的 me", CTRL_U "小艾" ENTER, NULL},
        {"※ 這個名字已經有人用了", CTRL_U "小吉" ENTER, NULL},
        {"同一家 AI 可以扮演好幾個角色。", "3" ENTER, NULL},
        {"小吉的職務是什麼？", ENTER, NULL},
        {"小吉的個性和說話方式是什麼？", ENTER, NULL},
        {"小吉能做什麼？", ENTER, NULL},
        {"※ 小吉（隊員，Antigravity）加入了聊天室。", "@小吉 你好" ENTER, NULL},
        {"  我是小吉", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(shown("先認識你：你叫什麼名字？") && shown("這是問你自己，不是 AI 角色"));
    CHECK(shown("  你是  Sam") && shown("你是 Sam。按 Esc 可以改自己的名字。"));
    CHECK(shown("  3  Antigravity") && !shown("OpenCode") && !shown("Grok"));
    CHECK(shown("現在只有一個角色。輸入 /add 可以再加"));
    CHECK(shown("跟小艾打聲招呼") && !shown("要使用這份名單嗎"));
    CHECK(shown("\x1b[JSam\r\n  你好\r\n\r\n"));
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
        {"傳給 小吉 · Tab 換人", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
    CHECK(!shown("要使用這份名單嗎") && !shown("現在只有一個角色"));
    CHECK(command("say", "@小艾 在嗎") == 0);
    CHECK(shown("小艾：嗨 Sam"));

    /* The next project already knows the name of the human. */
    char *home = path_of("home");
    begin("second", "claude");
    process_setenv("HOME", home);
    process_setenv("USERPROFILE", home);
    free(home);
    static const Step second[] = {
        {"第 1 題，共 5 題 · Esc 改自己名字 · Ctrl+C 離開，不會存", "小艾" ENTER, NULL},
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
        {"※ 這是你自己的名字，AI 角色要取別的名字。想改自己的名字，請按 Esc。", ESCAPE, NULL},
        {"› 小克", CTRL_U "Sean" ENTER, NULL},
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
        {"› Sean", CTRL_U "Temp" ENTER, NULL},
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
        {"› Sean", CTRL_U "Alex" ENTER, NULL},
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
        {"› Sam", ENTER, NULL},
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
        {"› Sam", CTRL_U "Lee" ENTER, NULL},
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

/* Even in a very short and narrow terminal, the question title stays visible. */
static void test_small_create_window(void)
{
    begin("small-window", "claude");
    columns = 24;
    screen_rows = 7;
    static const Step steps[] = {
        {"先認識你", "Sam" ENTER, NULL},
        {"接著創第一個", "Sam" ENTER, NULL},
        {"※ 這是你自己的名字", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == EXIT_STOPPED);
    const char *error = strstr(buffer_string(&output), "※ 這是你自己的名字");
    CHECK(error != NULL && strstr(error, "接著創第一個") != NULL
          && strstr(error, "名字？") != NULL);

    columns = 30;
    screen_rows = 6;
    static const Step tiny[] = {
        {"先認識你：你叫什麼名字？", CTRL_C, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(tiny) == EXIT_STOPPED);
    columns = 100;
    screen_rows = 30;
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
        {"傳給 小艾", "/add 小吉" ENTER, NULL},
        {"› 小吉", ENTER, NULL},
        {"由哪一家 AI 扮演小吉？", "1" ENTER, NULL},
        {"小吉的職務", ESCAPE, NULL},
        {"── 取消了，沒有加角色 ──", "/add" ENTER, NULL},
        {"第 1 題，共 5 題 · Esc 取消，不會存", "阿德", NULL},
        {"阿德", CTRL_C, NULL},
        {"── 取消了，沒有加角色 ──", "/who" ENTER, NULL},
        {"輸入 /add 可以再加角色。", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(warn) == 0);
    CHECK(shown("※ 提醒：OpenCode 執行指令前沒有任何檢查"));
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
        {"還沒回答", "嗨" ENTER, NULL},
        {"  收到。", "/who" ENTER, NULL},
        {"回答了 1 次 · 輸入 1,200、輸出 34 token", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    static const Step again[] = {
        {"傳給 小艾", "/who" ENTER, NULL},
        {"回答了 1 次 · 輸入 1,200、輸出 34 token", "/new" ENTER, NULL},
        {"── 新的對話", "/who" ENTER, NULL},
        {"還沒回答", "/quit" ENTER, NULL},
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
        {"  收到。", "/quit" ENTER, NULL},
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
        {"第 1 題，共 5 題 · Ctrl+C 離開，不會存", "sam" ENTER, NULL},
        {"※ 這是你自己的名字，AI 角色要取別的名字。"
         "想改自己的名字，請改 .crossplay/team.ini 的 me", ESCAPE, NULL},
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
        {"※ .crossplay/team.ini 第 3 行：不認識這個 AI", "2" ENTER, raise_rights},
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

/* Lets the pretend AI go on that is waiting for "go-1", then the one for "go-2", and so on. */
static void let_go(void)
{
    static int count;
    Buffer name = {0};
    buffer_format(&name, "mock/go-%d", ++count);
    write_text(name.data, "go");
    buffer_free(&name);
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
        {"● 小艾 正在想…", "/add" ENTER, NULL},
        {"角色叫什麼名字？", "小吉" ENTER, NULL},
        {"由哪一家 AI", "1" ENTER, NULL},
        {"小吉的職務", ENTER, NULL},
        {"小吉的個性", ENTER, NULL},
        {"小吉能做什麼？", ENTER, NULL},
        {"加入了聊天室", "", let_go},
        {"  我說完了", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(contains(".crossplay/chat.jsonl", "小吉（隊員，Claude）加入了聊天室。"));

    /* An answer can also arrive between two questions. Esc only stops the questions. */
    write_text("mock/claude-2.txt", "!wait go-2\n先說完這個");
    write_text("mock/claude-3.txt", "!wait go-3\n沒有被打斷");
    static const Step between[] = {
        {"傳給 小艾", "慢慢來" ENTER, NULL},
        {"● 小艾 正在想…", "/add 阿德" ENTER, NULL},
        {"› 阿德", ENTER, NULL},
        {"由哪一家 AI 扮演阿德？", "", let_go},
        {"  先說完這個", ESCAPE, NULL},
        {"── 取消了，沒有加角色 ──", "繼續" ENTER, NULL},
        {"● 小艾 正在想…", "/add 阿德" ENTER, NULL},
        {"› 阿德", ENTER, NULL},
        {"由哪一家 AI 扮演阿德？", ESCAPE, NULL},
        {"── 取消了，沒有加角色 ──", "", let_go},
        {"  沒有被打斷", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(between) == 0);
    /* There is one empty line after the answers, no matter what comes next. */
    CHECK(shown("\x1b[J\r\n小艾 · 隊員（Claude）\r\n  先說完這個\r\n\r\n"));
    CHECK(shown("\x1b[J── 取消了，沒有加角色 ──\r\n\r\n"));
    CHECK(shown("\x1b[J\r\n── 取消了，沒有加角色 ──\r\n\r\n"));
    CHECK(!shown("停下來"));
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
        {"沒有這個指令", "/add 小吉" ENTER, NULL},
        {"› 小吉", ESCAPE, NULL},
        {"── 取消了，沒有加角色 ──", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
}

/* A line that is too long would break into two, and then drawing it again leaves a mess. */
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
        {"● ", ESCAPE, NULL},
        {"※ ", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    char *chat = path_of(".crossplay/chat.jsonl");
    static const int widths[] = {100, 80, 40, 30, 20, 19, 18, 17, 16, 15};
    for (size_t i = 0; i < 20; i++) {
        columns = widths[i % 10];
        text_wide_symbols(i >= 10);     /* as in the old console of Windows */
        CHECK(play(steps) == 0);
        CHECK(shown("接下來：") == (columns >= 80));
        for (const char *p = buffer_string(&output); (p = strstr(p, "● ")) != NULL; p++) {
            CHECK(text_width(p, strcspn(p, "\r")) < columns);
        }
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

/* Every draw() ends a frame with the hint line, two cursor moves and "\x1b[?25h\x1b[?2026l". */
static void check_hints_fit(const char *text)
{
    static const char frame_end[] = "\x1b[?25h\x1b[?2026l";
    size_t frames = 0;
    for (const char *end = text; (end = strstr(end, frame_end)) != NULL;
         end += sizeof(frame_end) - 1) {
        const char *p = end;
        int escapes = 0;
        while (p > text && escapes < 2) {
            p--;
            escapes += *p == '\x1b';
        }
        CHECK(escapes == 2);
        const char *line = p;
        while (line > text && line[-1] != '\n') {
            line--;
        }
        CHECK(p - line >= 2 && memcmp(line, "  ", 2) == 0);
        char *hint = copy_bytes(line, (size_t)(p - line));
        if (strstr(hint, "…") != NULL) {
            CHECK_TEXT(hint, "(untruncated hint)");
        }
        free(hint);
        frames++;
    }
    CHECK(frames > 0);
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
        {"About you · Ctrl+C: leave without saving", "Kay" ENTER, NULL},
        {"Question 1/5 · Esc: your name · Ctrl+C: leave", "kay" ENTER, NULL},
        {"※ This is your own name.", ESCAPE, NULL},
        {"› Kay", CTRL_U "Sam" ENTER, NULL},
        {"You are Sam. Press Esc to change your own name.", "Kay" ENTER, NULL},
        {"Which AI plays Kay? Type a number.", "9" ENTER, NULL},
        {"※ There is no choice \"9\". Please type 1 to 3.", "1" ENTER, NULL},
        {"What is Kay's job?", "Planner" ENTER, NULL},
        {"What are Kay's personality and way of speaking?",
         "calm and direct" ENTER, NULL},
        {"What may Kay do? Type a number.", "4" ENTER, NULL},
        {"※ There is no choice \"4\". Please type 1 to 3.", "1" ENTER, NULL},
        {"To Kay · /add: new character · /help", "Hi Kay" ENTER, NULL},
        {"  Hello Sam, ready to help.", "/help" ENTER, NULL},
        {"  /quit       leave.", "/who" ENTER, NULL},
        {"1 answer · input 1,500, output 42 tokens", "/add" ENTER, NULL},
        {"What is the name of the character?", "sam" ENTER, NULL},
        {"start crossplay again.", CTRL_U "Ade" ENTER, NULL},
        {"One AI can play several characters.", "2" ENTER, NULL},
        {"What is Ade's job?", ENTER, NULL},
        {"What are Ade's personality and way of speaking?", ENTER, NULL},
        {"What may Ade do? Type a number.", "2" ENTER, NULL},
        {"※ Ade (Teammate, Codex) joined the chat room.", "@Ade hello" ENTER, NULL},
        {"  Hi Sam, Ade here.", "/who" ENTER, NULL},
        {"1 answer · input 800, output 19 tokens", "/new" ENTER, NULL},
        {"── New conversation. The old one is in .crossplay/old ──", "/who" ENTER, NULL},
        {"no answers yet", "Back again" ENTER, NULL},
        {"  Hello Sam, ready to help.", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(steps) == 0);
    CHECK(shown("First, about you: what is your name?"));
    CHECK(shown("name, press Esc.") && shown(".crossplay/team.ini"));
    CHECK(shown("  You     Sam") && shown("  Name    Kay") && shown("  AI      Claude"));
    CHECK(shown("  Job     Planner") && shown("  Style   calm and direct"));
    CHECK(shown("  Rights  can only read files") && shown("  Backup  Antigravity"));
    CHECK(shown("There is only one character now. Type /add for more"));
    CHECK(shown("Say hello to Kay, or just say what you want to do."));
    CHECK(shown("Talking") && shown("Stopping") && shown("Commands"));
    CHECK(shown("Type /add to make another character."));
    CHECK(contains(".crossplay/team.ini", "# This is the team of the chat room."));
    CHECK(contains(".crossplay/team.ini", "me = Sam\n")
          && contains(".crossplay/team.ini", "role = Teammate\n"));
    CHECK(contains("mock/claude-1.input", "# Rules of the chat"));
    check_no_chinese(buffer_string(&output));
    check_hints_fit(buffer_string(&output));

    /* Reopen the same project: saved chat and usage return, still all English at 80 columns. */
    static const Step again[] = {
        {"To Kay · Tab: switch · /help", "/who" ENTER, NULL},
        {"1 answer · input 1,500, output 42 tokens", "/quit" ENTER, NULL},
        {NULL, NULL, NULL}
    };
    CHECK(play(again) == 0);
    CHECK(shown("Crossplay") && shown("  Back again") && shown("  Hello Sam, ready to help."));
    CHECK(!shown("Use this team?") && !shown("There is only one character now."));
    check_no_chinese(buffer_string(&output));
    check_hints_fit(buffer_string(&output));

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
    /* A name with a space and Chinese characters, because real folders have them. */
    Buffer path = {0};
    buffer_format(&path, "%s/專案 資料夾", argv[2]);
    folder_create(path.data);
    work = path.data;
    test_first_time();
    test_change_me();
    test_other_name();
    test_small_create_window();
    test_cancel();
    test_usage();
    test_confirmation();
    test_changed_roster();
    test_busy();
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
