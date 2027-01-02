/* Covers interactive TUI user flows that unit tests do not drive: input history with draft
   recovery, Ctrl+D quit/delete, Ctrl+K, popup scrolling, footer clicks, single-member Tab,
   pause continuation on Enter, and startup cancellation / unusable terminal messages. */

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
#define CTRL_D "\x04"
#define CTRL_K "\x0b"
#define CTRL_L "\x0c"
#define TAB "\t"
#define UP "\x1b[A"
#define DOWN "\x1b[B"
#define RIGHT "\x1b[C"
#define LEFT "\x1b[D"
#define PAGE_UP "\x1b[5~"
#define PAGE_DOWN "\x1b[6~"
#define WHEEL_UP "\x1b[<64;40;9M"
#define WHEEL_DOWN "\x1b[<65;40;9M"
#define CLICK "\x01"

typedef struct {
    const char *wait;
    const char *keys;
} Step;

static const Step *step;
static FakeTerminal window;
static bool in_window;
static bool start_works = true;
static bool timed_out;
static Buffer output;
static Buffer picture;
static uint64_t since;
static char *work;
static char *folder;
static const char *mock;

void terminal_write(int stream, const char *text, size_t length)
{
    (void)stream;
    if (in_window) {
        fake_write(&window, text, length);
        return;
    }
    buffer_add(&output, text, length);
}

bool terminal_interactive(void)
{
    return true;
}

bool terminal_colors(int stream)
{
    (void)stream;
    return in_window;
}

static int columns = 100;
static int screen_rows = 24;

void terminal_size(int *width, int *height)
{
    *width = columns;
    *height = screen_rows;
}

bool terminal_start(void)
{
    if (!start_works) {
        return false;
    }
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

bool terminal_ask(const char *question)
{
    (void)question;
    return false;
}

static bool has_all(const char *screen, const char *wanted)
{
    while (*wanted != '\0') {
        const char *end = wanted + strcspn(wanted, "\n");
        bool absent = *wanted == '!';
        char *part = copy_bytes(wanted + absent, (size_t)(end - wanted) - (size_t)absent);
        bool ok = (strstr(screen, part) != NULL) != absent;
        free(part);
        if (!ok) {
            return false;
        }
        wanted = end + (*end == '\n');
    }
    return true;
}

static int take_keys(char *bytes, size_t capacity, const char *keys)
{
    if (*keys == '\x01') {
        int x = 0;
        int y = 0;
        if (!fake_find(&window, keys + 1, &x, &y)) {
            fprintf(stderr, "Cannot find \"%s\" to click\n%s\n", keys + 1, picture.data);
            return -1;
        }
        Buffer code = {0};
        buffer_format(&code, "\x1b[<0;%d;%dM", x + 1, y + 1);
        size_t len = code.size < capacity ? code.size : capacity;
        memcpy(bytes, code.data, len);
        buffer_free(&code);
        return (int)len;
    }
    size_t len = strlen(keys);
    len = len < capacity ? len : capacity;
    memcpy(bytes, keys, len);
    return (int)len;
}

int terminal_read(char *bytes, size_t capacity, int milliseconds)
{
    if (step == NULL || step->wait == NULL) {
        return -1;
    }
    buffer_clear(&picture);
    fake_text(&window, &picture);
    if (has_all(buffer_string(&picture), step->wait)) {
        const char *keys = step->keys;
        step++;
        since = process_now_ms();
        return keys == NULL ? 0 : take_keys(bytes, capacity, keys);
    }
    if (process_now_ms() - since > 8000) {
        timed_out = true;
        fprintf(stderr, "Timed out waiting for:\n%s\nScreen:\n%s\n", step->wait, picture.data);
        return -1;
    }
    process_sleep(milliseconds > 0 && milliseconds < 15 ? (unsigned)milliseconds : 15);
    return 0;
}

static void write_file_at(const char *relative, const char *text)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", folder, relative);
    CHECK(file_write(path.data, text, strlen(text)));
    buffer_free(&path);
}

static void setup_case(const char *name, const char *roster)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", work, name);
    CHECK(folder_create(path.data));
    free(folder);
    folder = folder_resolve(path.data);     /* the program remembers the full path */
    buffer_free(&path);
    if (folder == NULL) {
        exit(2);
    }
    Buffer sub = {0};
    buffer_format(&sub, "%s/home", folder);
    CHECK(folder_create(sub.data));
    process_setenv("HOME", sub.data);
    process_setenv("USERPROFILE", sub.data);
    buffer_clear(&sub);
    buffer_format(&sub, "%s/mock", folder);
    CHECK(folder_create(sub.data));
    process_setenv("MOCK_FOLDER", sub.data);
    buffer_clear(&sub);
    buffer_format(&sub, "%s/bin", folder);
    CHECK(folder_create(sub.data));
    fake_path(sub.data);
    buffer_clear(&sub);
    buffer_format(&sub, "%s/.crossplay", folder);
    CHECK(folder_create(sub.data));
    process_setenv("CROSSPLAY_CLAUDE", mock);
    process_setenv("CROSSPLAY_CODEX", mock);
    process_setenv("CROSSPLAY_AGY", "crossplay-no-such-program");
    process_setenv("CROSSPLAY_OPENCODE", "crossplay-no-such-program");
    process_setenv("CROSSPLAY_GROK", "crossplay-no-such-program");
    process_setenv("CROSSPLAY_LANG", "zh");
    if (roster != NULL) {
        write_file_at(".crossplay/team.ini", roster);
        Team parsed = {0};
        Buffer prob = {0};
        CHECK(team_parse(&parsed, roster, &prob));
        setup_agree(folder, &parsed);
        team_free(&parsed);
        buffer_free(&prob);
    }
    buffer_free(&sub);
}

static int run_case(const Step *steps)
{
    step = steps;
    timed_out = false;
    since = process_now_ms();
    buffer_clear(&output);
    fake_start(&window, columns, screen_rows);
    char *args[] = {"crossplay", "--cwd", folder, NULL};
    int code = command_main(3, args);
    fake_free(&window);
    CHECK(!timed_out);
    return code;
}

static void test_history_editing_and_ctrl_d(void)
{
    setup_case("history", "me = Sam\n[小艾]\nai = claude\n");
    write_file_at("mock/claude.txt", "收到");
    const Step steps[] = {
        /* Single character: Tab shows hint instead of switching. */
        {"傳給 小艾", TAB},
        {"現在只有一個角色，用 /add 可以再加", "第一句" ENTER},
        {"    收到\n!Esc 停止", "第二句" ENTER},
        {"說了 2 次\n!Esc 停止", "草稿字"},
        /* Up recalls history, Down returns to unsent draft. */
        {"│ 草稿字", UP},
        {"│ 第二句", UP},
        {"│ 第一句", DOWN},
        {"│ 第二句", DOWN},
        {"│ 草稿字", LEFT LEFT CTRL_D},
        {"│ 草字", LEFT RIGHT CTRL_K},
        {"│ 草", CTRL_L},
        {"│ 草", LEFT CTRL_D},
        /* Empty input + Ctrl+D quits cleanly and prints goodbye message. */
        {"!│ 草", CTRL_D},
        {NULL, NULL}
    };
    CHECK(run_case(steps) == 0);
    CHECK_TEXT(buffer_string(&window.clipboard), "");
    CHECK(strstr(buffer_string(&output), "對話留著了") != NULL);
}

static void test_popup_scroll_footer_clicks_and_continue(void)
{
    setup_case("clicks", "me = Sam\nmax_turns = 1\n"
               "[小艾]\nai = claude\n[阿德]\nai = codex\n");
    write_file_at("mock/claude-1.txt", "請 @阿德 看看");
    write_file_at("mock/codex-1.txt", "我看好了");
    screen_rows = 16;
    const Step steps[] = {
        /* Click footer hints: Tab 換人, @ 點名, / 選單, F1 說明, scroll help popup. */
        {"傳給 小艾", CLICK "換人"},
        {"傳給 阿德", CLICK "換人"},
        {"傳給 小艾", CLICK "說明"},
        {"─ 說明 ─\nEnter       送出", DOWN DOWN},
        {"─ 說明 ─\n!Enter       送出", UP UP},
        {"─ 說明 ─\nEnter       送出", PAGE_DOWN PAGE_DOWN PAGE_DOWN},
        {"─ 說明 ─\n/quit       離開", PAGE_UP PAGE_UP PAGE_UP},
        {"─ 說明 ─\nEnter       送出", WHEEL_DOWN},
        {"─ 說明 ─\n!Enter       送出", WHEEL_UP},
        {"─ 說明 ─\nEnter       送出", ESCAPE},
        {"!─ 說明 ─", CLICK "點名"},
        {"│ @", ESCAPE},
        {"│ @", LEFT CTRL_D},
        {"!│ @", CLICK "選單"},
        {"│ /", ESCAPE},
        /* Trigger max_turns pause, then press empty Enter to continue! */
        {"傳給 小艾", "開始" ENTER},
        {"先停下來等", ENTER},
        {"我看好了\n!Esc 停止", CTRL_D},
        {NULL, NULL}
    };
    CHECK(run_case(steps) == 0);
    screen_rows = 24;
}

static void test_cancel_and_unusable_terminal(void)
{
    /* Esc on first-run screen exits with EXIT_STOPPED and goodbye explanation. */
    setup_case("cancel-start", NULL);
    const Step cancel_steps[] = {
        {"想做什麼？選一隊", ESCAPE},
        {NULL, NULL}
    };
    CHECK(run_case(cancel_steps) == EXIT_STOPPED);
    CHECK(strstr(buffer_string(&output), "已經離開，沒有存任何東西") != NULL);

    /* Unusable terminal exits with EXIT_USAGE and clear error message. */
    setup_case("unusable", "me = Sam\n[小艾]\nai = claude\n");
    start_works = false;
    const Step empty_steps[] = {{NULL, NULL}};
    CHECK(run_case(empty_steps) == EXIT_USAGE);
    CHECK(strstr(buffer_string(&output), "沒辦法顯示聊天室") != NULL);
    start_works = true;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        return 2;
    }
    mock = argv[1];
    work = argv[2];
    CHECK(folder_create(work));
    test_history_editing_and_ctrl_d();
    test_popup_scroll_footer_clicks_and_continue();
    test_cancel_and_unusable_terminal();
    free(folder);
    buffer_free(&output);
    buffer_free(&picture);
    return check_failures != 0;
}
