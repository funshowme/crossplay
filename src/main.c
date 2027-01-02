#include "home.h"
#include "lang.h"
#include "prompt.h"
#include "room.h"
#include "setup.h"
#include "terminal.h"
#include "text.h"
#include "tui.h"
#include "view.h"

#include <signal.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include "win_utf.h"
#endif

/* Exit codes, also described in the README. */
enum {
    EXIT_FAILED = 1,        /* somebody could not answer, or it was not saved */
    EXIT_USAGE = 2,
    EXIT_PAUSED = 3,        /* max_turns was reached */
    EXIT_STOPPED = 130
};

static const char usage_chinese[] =
    "Crossplay：讓不同公司的 AI 扮演角色，在終端機裡一起聊天、一起工作。\n"
    "\n"
    "用法：\n"
    "  crossplay             打開目前資料夾的聊天室，第一次會先幫你配好一隊\n"
    "  crossplay say 訊息    說一句話，等大家回答完就結束，適合寫在腳本裡\n"
    "  crossplay check       請每個 AI 回一句話，確認都能使用\n"
    "  crossplay log         印出全部的對話\n"
    "\n"
    "選項：\n"
    "  --cwd 資料夾          使用別的專案資料夾\n"
    "  --lang zh 或 en       用中文或英文顯示，沒寫就照系統的語言\n"
    "  --help                顯示這段說明\n"
    "  --version             顯示版本\n";

static const char usage_english[] =
    "Crossplay: AIs from different companies play characters who chat and work\n"
    "together in your terminal.\n"
    "\n"
    "Usage:\n"
    "  crossplay                open the chat room of this folder. The first time\n"
    "                           it puts a team together for you\n"
    "  crossplay say MESSAGE    say one thing and leave when everybody has\n"
    "                           answered. Made for scripts\n"
    "  crossplay check          ask every AI for a word, to see that it works\n"
    "  crossplay log            print the whole conversation\n"
    "\n"
    "Options:\n"
    "  --cwd FOLDER             use another project folder\n"
    "  --lang zh|en             show Chinese or English. Without it the language of\n"
    "                           the system decides\n"
    "  --help                   show this text\n"
    "  --version                show the version\n";

static volatile sig_atomic_t was_interrupted;

#ifdef _WIN32
static BOOL WINAPI on_event(DWORD event)
{
    (void)event;
    was_interrupted = 1;
    terminal_wake();
    return TRUE;
}

static void catch_signals(void)
{
    SetConsoleCtrlHandler(on_event, TRUE);
}
#else
static void on_signal(int number)
{
    (void)number;
    was_interrupted = 1;
    terminal_wake();
}

static void catch_signals(void)
{
    struct sigaction action = {.sa_handler = on_signal};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    signal(SIGPIPE, SIG_IGN);
}
#endif

static bool interrupted(void)
{
    return was_interrupted != 0;
}

static View output_view(void)
{
    View view = {0};
    if (terminal_colors(TO_OUTPUT)) {
        int height;
        terminal_size(&view.width, &height);
        view.width--;
        view.color = true;
    }
    return view;
}

static void print_message(const Room *room, size_t index, View view)
{
    Buffer text = {0};
    view_message(&text, &room->team, &room->chat.messages[index], view);
    terminal_write(TO_OUTPUT, text.data, text.size);
    buffer_free(&text);
}

static int say(Room *room, const char *text)
{
    View view = output_view();
    View status = {.color = terminal_colors(TO_ERROR)};
    bool stopped = false;
    int speaker = -1;
    room_say(room, text);
    size_t printed = room->chat.count;
    while (room_active(room)) {
        if (interrupted() && !stopped) {
            stopped = true;
            room_stop(room);
        }
        if (!room_step(room) && !watch_busy(&room->watch)) {
            process_sleep(20);
        }
        if (room->speaker >= 0 && room->speaker != speaker) {
            Buffer line = {0};
            buffer_text(&line, status.color ? view_dim : "");
            buffer_format(&line, T("… %s正在回答\n", "… %s is answering\n"),
                          room->team.members[room->speaker].name);
            buffer_text(&line, status.color ? view_plain : "");
            terminal_write(TO_ERROR, line.data, line.size);
            buffer_free(&line);
        }
        speaker = room->speaker;
        while (printed < room->chat.count) {
            print_message(room, printed++, view);
        }
    }
    if (!room->chat.saved) {
        terminal_print(TO_ERROR, T("對話沒辦法寫進 .crossplay/chat.jsonl，所以沒有存起來。\n",
                                   "The conversation was not saved, because .crossplay/chat.jsonl "
                                   "cannot be written.\n"));
    }
    return stopped ? EXIT_STOPPED : room->failures != 0 || !room->chat.saved ? EXIT_FAILED
        : room_paused(room) ? EXIT_PAUSED : 0;
}

/* Asks all AIs of the team at the same time for a tiny answer. */
static int check(Room *room)
{
    struct {
        const Ai *ai;
        const char *model;
        const Member *member;
        Turn turn;
    } tests[MAX_MEMBERS * 2];
    size_t count = 0;
    for (size_t i = 0; i < room->team.count * 2; i++) {
        const Member *member = &room->team.members[i / 2];
        const Ai *ai = i % 2 == 0 ? member->ai : member->backup;
        const char *model = i % 2 == 0 ? member->model : member->backup_model;
        bool known = ai == NULL;
        for (size_t j = 0; j < count && !known; j++) {
            bool same_model = model == NULL ? tests[j].model == NULL
                : tests[j].model != NULL && strcmp(model, tests[j].model) == 0;
            known = tests[j].ai == ai && same_model && ai->program != NULL;
        }
        if (!known) {
            tests[count].ai = ai;
            tests[count].model = model;
            tests[count++].member = member;
        }
    }
    terminal_print(TO_OUTPUT, count == 1
                   ? T("正在請 %u 個 AI 回一句話，大約需要半分鐘…\n",
                       "Asking %u AI for a word. This takes about half a minute…\n")
                   : T("正在請 %u 個 AI 各回一句話，大約需要半分鐘…\n",
                       "Asking %u AIs for a word each. This takes about half a minute…\n"),
                   (unsigned)count);
    for (size_t i = 0; i < count; i++) {
        Ask ask = {
            .prompt = prompt_check(),
            .model = tests[i].model,
            .effort = tests[i].member->effort,
            .command = tests[i].member->command,
            .can = CAN_READ
        };
        turn_start(&tests[i].turn, tests[i].ai, &ask, room->folder, 3 * 60 * 1000);
    }
    size_t left = count;
    size_t failed = 0;
    bool done[MAX_MEMBERS * 2] = {false};
    while (left != 0) {
        for (size_t i = 0; i < count; i++) {
            Turn *turn = &tests[i].turn;
            if (interrupted()) {
                turn_stop(turn);
            }
            turn_poll(turn);
            if (turn->working || done[i]) {
                continue;
            }
            done[i] = true;
            left--;
            Buffer line = {0};
            bool silent = turn->reply.failure == FAIL_NONE && turn->reply.text.size == 0;
            bool ok = turn->reply.failure == FAIL_NONE && !silent;
            failed += !ok;
            buffer_format(&line, "  %s %s%s%s", ok ? T("可以用", "works ")
                          : T("不能用", "failed"), ai_name(tests[i].ai),
                          tests[i].model == NULL ? "" : " ",
                          tests[i].model == NULL ? "" : tests[i].model);
            if (silent) {
                buffer_text(&line, T("：已連線，但沒有收到回答", ": connected, but got no answer"));
            } else if (!ok) {
                buffer_text(&line, T("：", ": "));
                room_explain(&line, tests[i].ai, tests[i].member, turn->reply.failure);
                if (turn->reply.error.size != 0) {
                    buffer_format(&line, T("\n         原始訊息：%s", "\n         Its own words: %s"),
                                  turn->reply.error.data);
                }
            }
            buffer_text(&line, "\n");
            terminal_write(TO_OUTPUT, line.data, line.size);
            buffer_free(&line);
        }
        process_sleep(20);
    }
    for (size_t i = 0; i < count; i++) {
        turn_free(&tests[i].turn);
    }
    return interrupted() ? EXIT_STOPPED : failed != 0 ? EXIT_FAILED : 0;
}

static int print_log(const Room *room)
{
    View view = output_view();
    view.time = true;
    for (size_t i = 0; i < room->chat.count; i++) {
        print_message(room, i, view);
    }
    if (room->chat.count == 0) {
        terminal_print(TO_ERROR, T("還沒有任何對話。\n", "Nobody has said anything yet.\n"));
    }
    return 0;
}

/* The AIs can read the folder they work in, so do not start in one with everything in it. */
static bool is_too_big(const char *folder)
{
    char *home = home_folder();
    char *full = home == NULL ? NULL : folder_resolve(home);
#ifdef _WIN32
    bool result = strlen(folder) <= 3;      /* C:\ */
#else
    bool result = strcmp(folder, "/") == 0;
#endif
#if defined(_WIN32) || defined(__APPLE__)
    result |= full != NULL && text_same(full, folder, strlen(folder) + 1);
#else
    result |= full != NULL && strcmp(full, folder) == 0;
#endif
    free(full);
    free(home);
    return result;
}

/* The window is gone, and this is the only line that stays. */
static void say_goodbye(const Room *room, const char *cwd)
{
    Buffer again = {0};
    buffer_text(&again, cwd == NULL ? T("在這個資料夾再執行一次 crossplay", "Run crossplay here again")
                : T("再執行一次 crossplay --cwd ", "Run crossplay --cwd "));
    if (cwd != NULL) {
        buffer_format(&again, T("%s", "%s again"), cwd);
    }
    if (!room->chat.saved) {
        terminal_print(TO_ERROR, T("對話沒辦法寫進 .crossplay/chat.jsonl，所以沒有存起來。\n",
                                   "The conversation was not saved, because .crossplay/chat.jsonl "
                                   "cannot be written.\n"));
    } else if (room->chat.count == 0) {
        terminal_print(TO_OUTPUT, T("角色都留著。%s，就能開始聊。\n",
                                    "The characters are saved. %s to start.\n"), again.data);
    } else {
        terminal_print(TO_OUTPUT, T("對話留著了。%s，就能接著聊。\n",
                                    "The conversation is saved. %s to go on.\n"), again.data);
    }
    buffer_free(&again);
}

/* Says why the chat screen is gone, if that needs an explanation. Returns the exit code. */
static int explain_end(TuiResult result)
{
    if (result == TUI_CANCELED) {
        terminal_print(TO_ERROR, T("已經離開，沒有存任何東西。\n", "You left. Nothing was saved.\n"));
        return EXIT_STOPPED;
    }
    if (result == TUI_UNUSABLE) {
#ifdef _WIN32
        const char *other = "Windows Terminal";
#else
        const char *other = T("一般的終端機視窗", "a normal terminal window");
#endif
        Buffer text = {0};
        buffer_format(&text, T("這裡沒辦法顯示聊天室，請改用%s。已經有角色的話，也可以用 "
                               "crossplay say。\n",
                               "The chat room cannot be shown here. Please use %s. If you already "
                               "have characters, crossplay say works too.\n"), other);
        terminal_print(TO_ERROR, "%s", text.data);
        buffer_free(&text);
        return EXIT_USAGE;
    }
    return 0;
}

/* Makes sure that there is somebody to talk to, and that the human agreed to what they may do.
   The chat room uses exactly the team that they have seen, also when the file changes later.
   Returns 0 when the chat room can open, and otherwise the exit code. */
static int prepare(const char *folder, bool chat, Team *team)
{
    int code = 0;
    TuiResult result = TUI_DONE;
    switch (setup_project(folder, chat, team)) {
    case SETUP_EMPTY:
        result = tui_start(folder, team, interrupted);
        break;
    case SETUP_UNKNOWN:
        result = tui_agree(folder, team, interrupted);
        if (result == TUI_DONE) {
            setup_agree(folder, team);
        }
        break;
    case SETUP_REFUSED:
        code = EXIT_USAGE;
        break;
    case SETUP_READY:
        break;
    }
    if (result != TUI_DONE) {
        tui_close();
        code = explain_end(result);
    }
    if (code != 0) {
        team_free(team);
    }
    return code;
}

static int run(const char *command, const char *text, const char *cwd)
{
    char *folder = folder_resolve(cwd == NULL ? "." : cwd);
    if (folder == NULL) {
        terminal_print(TO_ERROR, T("找不到資料夾：%s\n", "There is no such folder: %s\n"),
                       cwd == NULL ? "." : cwd);
        return EXIT_USAGE;
    }
    if (cwd == NULL && is_too_big(folder)) {
        terminal_print(TO_ERROR, T("這裡是你的家目錄或整個磁碟，AI 會看到很多不相關的檔案。\n"
                                   "請先用 cd 進到專案資料夾，或用 --cwd 指定資料夾。\n",
                                   "This is your home folder or a whole disk, where the AIs would "
                                   "see many files that do not matter.\n"
                                   "Please go to a project folder with cd, or name one with "
                                   "--cwd.\n"));
        free(folder);
        return EXIT_USAGE;
    }
    bool chat = command == NULL;
    if (chat && !terminal_interactive()) {
        terminal_print(TO_ERROR, T("聊天室要在終端機視窗裡打開。寫在腳本裡請用 crossplay say。\n",
                                   "The chat room needs a terminal window. In a script, please "
                                   "use crossplay say.\n"));
        free(folder);
        return EXIT_USAGE;
    }
    Room room;
    Buffer problem = {0};
    Team team;
    int result = prepare(folder, chat, &team);
    if (result != 0) {
        free(folder);
        return result;
    }
    if (!room_open(&room, folder, &team, &problem)) {
        tui_close();
        team_free(&team);
        terminal_print(TO_ERROR, "%s\n", problem.data);
        buffer_free(&problem);
        free(folder);
        return EXIT_USAGE;
    }
    buffer_free(&problem);
    free(folder);
    if (chat) {
        TuiResult end = tui_run(&room, interrupted);
        tui_close();
        result = explain_end(end);
        if (end == TUI_DONE) {
            say_goodbye(&room, cwd);
        }
    } else if (strcmp(command, "say") == 0) {
        result = say(&room, text);
    } else if (strcmp(command, "check") == 0) {
        result = check(&room);
    } else {
        result = print_log(&room);
    }
    room_close(&room);
    return result;
}

static int command_main(int argc, char **argv)
{
    const char *command = NULL;
    const char *cwd = NULL;
    Buffer text = {0};
    bool valid = true;
    bool help = false;
    lang_detect();
    /* After "--help" only the language still matters. */
    for (int i = 1; i < argc && valid; i++) {
        const char *word = argv[i];
        if (command == NULL && (strcmp(word, "--help") == 0 || strcmp(word, "-h") == 0)) {
            help = true;
        } else if (strcmp(word, "--lang") == 0) {
            valid = i + 1 < argc && lang_set(argv[i + 1]);
            i++;
        } else if (strcmp(word, "--cwd") == 0) {
            valid = i + 1 < argc && *argv[i + 1] != '\0';
            cwd = argv[++i];
        } else if (help) {
            continue;
        } else if (command == NULL && strcmp(word, "--version") == 0) {
            terminal_print(TO_OUTPUT, "crossplay %s\n", CROSSPLAY_VERSION);
            return 0;
        } else if (command == NULL) {
            valid = strcmp(word, "say") == 0 || strcmp(word, "check") == 0
                || strcmp(word, "log") == 0;
            command = word;
        } else {
            valid = strcmp(command, "say") == 0;
            buffer_format(&text, "%s%s", text.size == 0 ? "" : " ", word);
        }
    }
    const char *usage = T(usage_chinese, usage_english);
    if (help && valid) {
        terminal_write(TO_OUTPUT, usage, strlen(usage));
        buffer_free(&text);
        return 0;
    }
    const char *message = buffer_string(&text);
    if (command != NULL && strcmp(command, "say") == 0) {
        valid &= message[strspn(message, " \t\r\n")] != '\0';
    }
    if (!valid) {
        terminal_write(TO_ERROR, usage, strlen(usage));
        buffer_free(&text);
        return EXIT_USAGE;
    }
    catch_signals();
    int result = run(command, message, cwd);
    buffer_free(&text);
    return result;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **wide)
{
    char **argv = win_arguments(argc, wide);
    return argv == NULL ? EXIT_USAGE : command_main(argc, argv);
}
#else
int main(int argc, char **argv)
{
    return command_main(argc, argv);
}
#endif
