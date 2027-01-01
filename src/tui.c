#include "tui.h"
#include "create.h"
#include "editor.h"
#include "lang.h"
#include "setup.h"
#include "terminal.h"
#include "text.h"
#include "view.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    OLD_MESSAGES = 6,       /* shown again when a conversation continues */
    INPUT_ROWS = 8,
    STATUS_WIDTH = 16,      /* at least this much for what somebody is doing */
    SETTLE_MS = 200,        /* a window that is being resized has to stay still this long */
    CONFIRM_MS = 3000,      /* time for the second Ctrl+C */
    BELL_MS = 20000         /* ring when the human had to wait longer than this */
};

static const char help_chinese[] =
    "說話\n"
    "  直接打字，按 Enter 送出。最下面一行會寫這句話要傳給誰\n"
    "  @名字       指定誰回答，可以一次找好幾位；@大家 會請每一位都回答\n"
    "  Tab         補完名字，再按一次換下一位\n"
    "  Alt+Enter   換行\n"
    "  ↑ ↓         找以前說過的話\n"
    "  有人正在回答時也可以插話，對方說完後就會看到\n"
    "停止\n"
    "  Esc         請正在回答的人停下來，也取消後面等著說話的人\n"
    "指令\n"
    "  /who        看聊天室裡有誰，這次聊天各回答了幾次、用了多少 token\n"
    "  /add        再加一個角色，馬上就能一起聊\n"
    "  /new        收起現在的對話，重新開始\n"
    "  /stop       和 Esc 一樣\n"
    "  /quit       離開。對話會留著，下次接著聊\n";

static const char help_english[] =
    "Talking\n"
    "  Type something and press Enter. The line at the bottom says who will get it\n"
    "  @name       choose who answers, also several at once. @everyone asks all\n"
    "  Tab         complete a name. Press it again for the next one\n"
    "  Alt+Enter   new line\n"
    "  ↑ ↓         look for something you said before\n"
    "  You can also send while somebody is answering. They see it afterwards\n"
    "Stopping\n"
    "  Esc         stop the one who is answering and everybody who waits to speak\n"
    "Commands\n"
    "  /who        who is here, and everybody's answers and tokens in this chat\n"
    "  /add        make another character, who can join at once\n"
    "  /new        put this conversation away and start a new one\n"
    "  /stop       the same as Esc\n"
    "  /quit       leave. The conversation stays and goes on next time\n";

static const char *const commands[] = {"/help", "/who", "/add", "/new", "/stop", "/quit"};
enum { COMMAND_COUNT = sizeof(commands) / sizeof(*commands) };

/* What the Tab key filled in, so that pressing it again can offer the next choice. */
typedef struct {
    bool active;
    char *typed;
    size_t from;
    size_t to;
    size_t choice;
} Completion;

typedef struct {
    Room *room;
    Editor editor;
    bool color;
    int width;
    int height;
    size_t printed;         /* how many messages are on the screen */
    bool gap;               /* the line above the frame is empty */
    Buffer frame;           /* the lines at the bottom that keep changing */
    int caret_row;          /* rows between the top of the frame and the caret */
    Buffer hint;            /* shown instead of the usual hint until the next key */
    char bytes[8192];       /* typed, but not handled yet */
    size_t count;
    bool pasting;
    KeyKind last;           /* the key before this one */
    size_t history;         /* the old message in the editor. SIZE_MAX means a new one */
    char *draft;            /* the new message while looking at old ones */
    Completion completion;
    bool creating;          /* what is typed answers the questions about a new character */
    Create create;
    Buffer problem;         /* why the last answer does not work */
    uint64_t said;          /* when the human last spoke */
    uint64_t interrupt;     /* when Ctrl+C was pressed the first time */
    bool quit;
} Tui;

static View view_of(const Tui *tui)
{
    return (View){.width = tui->width > 1 ? tui->width - 1 : 1, .color = tui->color};
}

/* Without members there is no chat room yet, only the questions about the first character. */
static bool is_first(const Tui *tui)
{
    return tui->room->team.count == 0;
}

static void set_hint(Tui *tui, const char *text)
{
    buffer_clear(&tui->hint);
    buffer_text(&tui->hint, text);
}

/* The terminal needs a carriage return at the end of every line. */
static void add_lines(Buffer *out, const char *text)
{
    while (*text != '\0') {
        size_t length = strcspn(text, "\n");
        buffer_add(out, text, length);
        text += length;
        if (*text == '\n') {
            buffer_text(out, "\r\n");
            text++;
        }
    }
}

static void add_duration(Buffer *out, uint64_t milliseconds)
{
    unsigned seconds = (unsigned)(milliseconds / 1000);
    if (seconds < 60) {
        buffer_format(out, T("%u 秒", "%u s"), seconds);
    } else {
        buffer_format(out, T("%u 分 %02u 秒", "%u min %02u s"), seconds / 60, seconds % 60);
    }
}

static void add_waiting(Buffer *out, const Room *room)
{
    for (size_t i = 0; i < room->waiting; i++) {
        buffer_format(out, "%s%s", i == 0 ? T("接下來：", "next: ") : T("、", ", "),
                      room->team.members[room->queue[i]].name);
    }
}

/* "● 阿德 正在修改 main.c · 12 秒 · 接下來：小吉" */
static void add_status(Buffer *out, const Tui *tui)
{
    const Room *room = tui->room;
    const char *name = room->team.members[room->speaker].name;
    /* The line must not break into two. What is less important gets the space that is left. */
    Buffer who = {0};
    Buffer end = {0};
    int left = tui->width - 1 - text_width("●  ", strlen("●  "));
    text_fit(&who, name, left < 1 ? 1 : left);
    left -= text_width(who.data, who.size);
    buffer_text(&end, " · ");
    add_duration(&end, process_now_ms() - room->turn.started);
    if (left - text_width(end.data, end.size) < STATUS_WIDTH) {
        buffer_clear(&end);
    }
    left -= text_width(buffer_string(&end), end.size);
    int dot = text_width(" · ", strlen(" · "));
    if (room->waiting != 0 && left - dot >= STATUS_WIDTH * 2) {
        Buffer waiting = {0};
        size_t before = end.size;
        add_waiting(&waiting, room);
        buffer_text(&end, " · ");
        text_fit(&end, waiting.data, left - dot - STATUS_WIDTH);
        left -= text_width(end.data + before, end.size - before);
        buffer_free(&waiting);
    }
    view_color(out, (size_t)room->speaker, tui->color);
    buffer_format(out, "● %s", who.data);
    buffer_text(out, tui->color ? view_plain : "");
    if (left >= text_width("…", strlen("…"))) {
        const Buffer *status = &room->turn.reply.status;
        buffer_text(out, " ");
        text_fit(out, status->size == 0 ? T("正在想…", "thinking…") : status->data, left);
    }
    buffer_text(out, tui->color ? view_dim : "");
    buffer_text(out, buffer_string(&end));
    buffer_text(out, tui->color ? view_plain : "");
    buffer_free(&who);
    buffer_free(&end);
}

/* A command is one word. Only "/add" may have a name behind it. */
static bool is_command(const char *text)
{
    return *text == '/' && (text[1 + strspn(text + 1, "abcdefghijklmnopqrstuvwxyz")] == '\0'
                            || strncmp(text, "/add ", 5) == 0);
}

static void add_hint(Buffer *out, const Tui *tui)
{
    const Room *room = tui->room;
    const char *text = buffer_string(&tui->editor.text);
    Buffer hint = {0};
    if (tui->hint.size != 0) {
        buffer_text(&hint, tui->hint.data);
    } else if (tui->creating) {
        if (tui->create.question == ASK_ME) {
            buffer_text(&hint, T("第 1 步：認識你 · ", "About you · "));
        } else if (tui->create.question != ASK_DONE) {
            buffer_format(&hint, T("第 %d 題，共 %d 題 · ", "Question %d/%d · "),
                          tui->create.question - ASK_NAME + 1, ASK_DONE - ASK_NAME);
        }
        bool own = tui->create.question == ASK_NAME && tui->create.can_change_me;
        if (own) {
            buffer_text(&hint, T("Esc 改自己名字 · ", "Esc: your name · "));
        }
        buffer_text(&hint, is_first(tui) ? T("Ctrl+C 離開，不會存",
                                                own ? "Ctrl+C: leave" : "Ctrl+C: leave without saving")
                    : T("Esc 取消，不會存", "Esc: cancel without saving"));
    } else if (is_command(text)) {
        for (size_t i = 0; i < COMMAND_COUNT; i++) {
            buffer_format(&hint, "%s%s", i == 0 ? "" : "  ", commands[i]);
        }
    } else if (*text == '\0' && room_paused(room)) {
        buffer_text(&hint, T("按 Enter 讓大家繼續，或直接說話 · ",
                             "Enter: go on, or say something · "));
        add_waiting(&hint, room);
    } else {
        size_t found[MAX_MEMBERS];
        size_t count = team_mentions(&room->team, text, MENTION_NOBODY, found);
        if (count == 0) {
            found[count++] = room_listener(room);
        }
        for (size_t i = 0; i < count; i++) {
            buffer_format(&hint, "%s%s", i == 0 ? T("傳給 ", "To ") : T("、", ", "),
                          room->team.members[found[i]].name);
        }
        buffer_text(&hint, room_active(room) ? T(" · Esc 停止", " · Esc: stop")
                    : room->team.count == 1 ? T(" · /add 加角色", " · /add: new character")
                    : T(" · Tab 換人", " · Tab: switch"));
        buffer_text(&hint, T(" · /help 說明", " · /help"));
    }
    buffer_text(out, tui->color ? (tui->hint.size != 0 ? view_warning : view_dim) : "");
    text_fit(out, buffer_string(&hint), tui->width > 3 ? tui->width - 3 : 1);
    buffer_text(out, tui->color ? view_plain : "");
    buffer_free(&hint);
}

static int input_width(const Tui *tui)
{
    return tui->width - 3 < 4 ? 4 : tui->width - 3;
}

static int count_lines(const char *text)
{
    int count = 0;
    for (const char *p = text; (p = strchr(p, '\n')) != NULL; p++) {
        count++;
    }
    return count;
}

/* Adds at most this many rows of already wrapped text. Returns how many were added. */
static int add_wrapped(Buffer *out, const Tui *tui, const char *style, const char *lines, int most)
{
    int rows = 0;
    for (const char *line = lines; *line != '\0' && rows < most; rows++) {
        size_t length = strcspn(line, "\n");
        buffer_text(out, tui->color ? style : "");
        buffer_add(out, line, length);
        buffer_text(out, tui->color ? view_plain : "");
        buffer_text(out, "\r\n");
        line += length + (line[length] == '\n');
    }
    return rows;
}

/* The question about the new character. When the window is short, the title comes first so
   that the human can always see what is being asked. */
static int add_question(Buffer *out, const Tui *tui, int most)
{
    if (most <= 0) {
        return 0;
    }
    Buffer reason = {0};
    Buffer title = {0};
    Buffer details = {0};
    Buffer wrapped[3] = {{0}, {0}, {0}};
    if (tui->problem.size != 0) {
        buffer_format(&reason, "※ %s", tui->problem.data);
    }
    create_ask(&title, &details, &tui->create);
    View view = view_of(tui);
    view_text(&wrapped[0], buffer_string(&reason), view);
    view_text(&wrapped[1], buffer_string(&title), view);
    view_text(&wrapped[2], buffer_string(&details), view);
    int title_rows = count_lines(buffer_string(&wrapped[1]));
    int reason_rows = count_lines(buffer_string(&wrapped[0]));
    int shown_title = title_rows < most ? title_rows : most;
    int left = most - shown_title;
    int shown_reason = reason_rows < left ? reason_rows : left;
    int shown_details = left - shown_reason;
    int rows = add_wrapped(out, tui, view_warning, buffer_string(&wrapped[0]), shown_reason);
    rows += add_wrapped(out, tui, view_bold, buffer_string(&wrapped[1]), shown_title);
    rows += add_wrapped(out, tui, view_plain, buffer_string(&wrapped[2]), shown_details);
    buffer_free(&reason);
    buffer_free(&title);
    buffer_free(&details);
    for (size_t i = 0; i < 3; i++) {
        buffer_free(&wrapped[i]);
    }
    return rows;
}

/* Builds the changing part of the screen. Returns how many rows it has. */
static int build_frame(const Tui *tui, Buffer *out, Place *caret)
{
    int rows = 0;
    int width = input_width(tui);
    if (tui->room->speaker >= 0) {
        add_status(out, tui);
        buffer_text(out, "\r\n");
        rows++;
    }
    buffer_text(out, tui->color ? view_dim : "");
    int line = text_width("─", strlen("─"));
    for (int i = line; i < tui->width; i += line) {
        buffer_text(out, "─");
    }
    buffer_text(out, tui->color ? view_plain : "");
    buffer_text(out, "\r\n");
    rows++;
    if (tui->creating) {
        /* Leave at least two rows below: one for the input and one for the hint. */
        rows += add_question(out, tui, tui->height - rows - 2);
    }

    Place place = editor_place(&tui->editor, tui->editor.caret, width);
    int total = editor_place(&tui->editor, tui->editor.text.size, width).row + 1;
    int shown = tui->height - rows - 3;
    shown = shown < 1 ? 1 : shown > INPUT_ROWS ? INPUT_ROWS : shown;
    int first = place.row < shown ? 0 : place.row - shown + 1;
    for (int row = first; row < total && row < first + shown; row++) {
        buffer_text(out, row == 0 ? "› " : "  ");
        editor_row(&tui->editor, row, width, out);
        buffer_text(out, "\r\n");
        if (row == place.row) {
            *caret = (Place){rows, place.column + 2};
        }
        rows++;
    }
    buffer_text(out, "  ");
    add_hint(out, tui);
    return rows + 1;
}

/* Prints new messages above the frame and draws the frame again. The terminal keeps
   everything above it, so the human can scroll back and copy as usual. */
static void draw(Tui *tui, const char *extra)
{
    Buffer frame = {0};
    Place caret = {0, 0};
    int rows = build_frame(tui, &frame, &caret);
    buffer_format(&frame, "\x1b[%dA\r\x1b[%dC", rows - 1 - caret.row, caret.column);
    size_t count = tui->room->chat.count;
    if (tui->printed == count && *extra == '\0'
        && strcmp(buffer_string(&frame), buffer_string(&tui->frame)) == 0) {
        buffer_free(&frame);
        return;
    }
    Buffer out = {0};
    /* The first code asks the terminal to show everything at once. */
    buffer_text(&out, "\x1b[?2026h\x1b[?25l\r");
    if (tui->frame.size != 0 && tui->caret_row > 0) {
        buffer_format(&out, "\x1b[%dA", tui->caret_row);
    }
    buffer_text(&out, "\x1b[J");
    add_lines(&out, extra);
    size_t length = strlen(extra);
    if (length != 0) {
        tui->gap = length > 1 && strcmp(extra + length - 2, "\n\n") == 0;
    }
    Buffer messages = {0};
    if (tui->printed < count && !tui->gap) {
        buffer_text(&messages, "\n");
        tui->gap = true;
    }
    for (; tui->printed < count; tui->printed++) {
        view_message(&messages, &tui->room->team, &tui->room->chat.messages[tui->printed],
                     view_of(tui));
    }
    add_lines(&out, buffer_string(&messages));
    buffer_add(&out, frame.data, frame.size);
    buffer_text(&out, "\x1b[?25h\x1b[?2026l");
    terminal_write(TO_OUTPUT, out.data, out.size);
    buffer_free(&messages);
    buffer_free(&out);
    buffer_free(&tui->frame);
    tui->frame = frame;
    tui->caret_row = caret.row;
}

/* The end of a path says more than its start. */
static void add_path(Buffer *out, const char *path, int columns)
{
    if (text_width(path, strlen(path)) > columns) {
        while (*path != '\0' && text_width(path, strlen(path)) > columns - 1) {
            path += text_glyph(path).bytes;
        }
        buffer_text(out, "…");
    }
    buffer_text(out, path);
}

static void show_welcome(Tui *tui)
{
    static const char title[] = "Crossplay";
    const Room *room = tui->room;
    Buffer text = {0};
    buffer_text(&text, "\n");
    buffer_text(&text, tui->color ? view_bold : "");
    buffer_text(&text, title);
    buffer_text(&text, tui->color ? view_plain : "");
    buffer_text(&text, "  ");
    add_path(&text, room->folder, tui->width - 3 - (int)strlen(title));
    buffer_text(&text, "\n\n");
    view_members(&text, &room->team, view_of(tui));
    buffer_text(&text, "\n");
    Buffer lines = {0};
    bool alone = room->team.count == 1;
    if (alone) {
        buffer_text(&lines, T("現在只有一個角色。輸入 /add 可以再加，角色之間也會互相聊天。\n\n",
                              "There is only one character now. Type /add for more, and they will "
                              "talk to each other too.\n\n"));
    }
    size_t count = room->chat.count;
    tui->printed = count > OLD_MESSAGES ? count - OLD_MESSAGES : 0;
    if (tui->printed != 0) {
        buffer_format(&lines, T("接著上次的對話。前面還有 %u 則，可以用 crossplay log 看全部。\n\n",
                                "This goes on from last time. Earlier messages: %u. crossplay log "
                                "shows all of them.\n\n"),
                      (unsigned)tui->printed);
    } else if (count == 0) {
        Buffer greeting = {0};
        buffer_format(&greeting, T("跟%s打聲招呼，或直接說你想做什麼。%s\n\n",
                                 "Say hello to %s, or just say what you want to do.%s\n\n"),
                      alone ? room->team.members[0].name : T("大家", "everybody"),
                      alone ? "" : T("用 @名字 可以指定誰回答。",
                                     " Use @name to choose who answers."));
        text_space(&lines, greeting.data);
        buffer_free(&greeting);
    }
    view_text(&text, buffer_string(&lines), view_of(tui));
    buffer_free(&lines);
    draw(tui, buffer_string(&text));
    buffer_free(&text);
}

/* What was answered about the new character so far. */
static void show_answers(Tui *tui)
{
    Buffer lines = {0};
    Buffer text = {0};
    buffer_text(&lines, is_first(tui) ? 
                T("\n這個資料夾還沒有角色。先創一個，創好就能開始聊天。\n\n",
                  "\nThis folder has no characters yet. Make one, and the chat can start.\n\n")
                : T("── 新角色 ──\n\n", "── New character ──\n\n"));
    for (int i = tui->create.first; i < (int)tui->create.question; i++) {
        create_line(&lines, &tui->create, (Question)i);
    }
    view_text(&text, lines.data, view_of(tui));
    draw(tui, text.data);
    buffer_free(&lines);
    buffer_free(&text);
}

/* After the window changed its size the old lines are broken in unknown places. */
static void redraw_all(Tui *tui)
{
    terminal_write(TO_OUTPUT, "\x1b[H\x1b[J", 6);
    buffer_clear(&tui->frame);
    tui->caret_row = 0;
    tui->gap = true;
    /* Go back over as many messages as fit into the window. */
    size_t first = tui->room->chat.count;
    int left = tui->height - 5;
    Buffer text = {0};
    while (first > 0 && left > 0) {
        buffer_clear(&text);
        view_message(&text, &tui->room->team, &tui->room->chat.messages[first - 1], view_of(tui));
        for (const char *p = text.data; (p = strchr(p, '\n')) != NULL; p++) {
            left--;
        }
        first -= left >= 0 || first == tui->room->chat.count;
    }
    buffer_free(&text);
    tui->printed = first;
    draw(tui, "");
    if (tui->creating) {
        show_answers(tui);
    }
}

static void set_editor(Tui *tui, const char *text)
{
    editor_set(&tui->editor, text);
    tui->history = SIZE_MAX;
    free(tui->draft);
    tui->draft = NULL;
}

static void start_create(Tui *tui)
{
    bool can_change_me = is_first(tui) && !setup_has_roster(tui->room->folder);
    if (tui->room->team.count == MAX_MEMBERS) {
        buffer_format(&tui->hint, T("已經有 %d 個角色了，不能再加",
                                       "There are %d characters already, which is the most"),
                      MAX_MEMBERS);
    } else if (!create_start(&tui->create, &tui->room->team, can_change_me)) {
        set_hint(tui, T("這台電腦找不到可以用的 AI，安裝方式請看 README",
                        "There is no AI on this computer. The README explains how to install one"));
    } else {
        tui->creating = true;
        show_answers(tui);
    }
}

/* Leaves the questions. Nothing was saved yet, so there is nothing to undo. */
static void cancel_create(Tui *tui)
{
    if (is_first(tui)) {
        tui->quit = true;
        return;
    }
    create_free(&tui->create);
    buffer_clear(&tui->problem);
    tui->creating = false;
    set_editor(tui, "");
    const char *text = T("\n── 取消了，沒有加角色 ──\n\n", "\n── Canceled, nobody was added ──\n\n");
    draw(tui, tui->gap ? text + 1 : text);
}

static void answer_question(Tui *tui)
{
    Room *room = tui->room;
    Create *create = &tui->create;
    Question question = create->question;
    buffer_clear(&tui->problem);
    bool good = create_answer(create, buffer_string(&tui->editor.text), &tui->problem);
    bool done = create->question == ASK_DONE;
    if (done && !setup_add(room->folder, &room->team, &create->member,
                           create->new_me, &tui->problem)) {
        create->question = question;    /* so that the human can try again */
        good = false;
    }
    if (good || question == ASK_AI || question == ASK_CAN) {
        set_editor(tui, "");            /* a wrong name stays, because it can be corrected */
    }
    if (!good) {
        return;
    }
    Buffer lines = {0};
    Buffer text = {0};
    create_line(&lines, create, question);
    view_text(&text, lines.data, view_of(tui));
    if (done) {
        Buffer warning = {0};
        create_warning(&warning, create);
        buffer_text(&text, "\n");
        if (warning.size != 0) {
            view_message(&text, &room->team, &(Message){.text = warning.data}, view_of(tui));
        }
        buffer_free(&warning);
        if (is_first(tui)) {
            tui->quit = true;           /* the chat room can open now */
        } else {
            room_join(room, &create->member);
            create->member = (Member){0};
            tui->creating = false;
        }
    }
    draw(tui, text.data);
    buffer_free(&lines);
    buffer_free(&text);
}

static void run_command(Tui *tui, const char *command)
{
    Room *room = tui->room;
    if (strcmp(command, "/help") == 0) {
        Buffer text = {0};
        view_text(&text, T(help_chinese, help_english), view_of(tui));
        buffer_text(&text, "\n");
        draw(tui, text.data);
        buffer_free(&text);
    } else if (strcmp(command, "/who") == 0) {
        Buffer text = {0};
        view_who(&text, &room->team, &room->chat, view_of(tui));
        view_text(&text, T("\n輸入 /add 可以再加角色。\n"
                             "想改設定，請編輯 .crossplay/team.ini，再重新執行 crossplay。\n\n",
                             "\nType /add to make another character.\n"
                             "To change settings, edit .crossplay/team.ini and start crossplay "
                             "again.\n\n"), view_of(tui));
        draw(tui, text.data);
        buffer_free(&text);
    } else if (strcmp(command, "/add") == 0 || strncmp(command, "/add ", 5) == 0) {
        start_create(tui);
        if (tui->creating) {
            set_editor(tui, command + 4 + strspn(command + 4, " "));
        }
    } else if (strcmp(command, "/new") == 0) {
        if (room->speaker >= 0) {
            set_hint(tui, T("還有人在回答，請先按 Esc 停止",
                            "Somebody is still answering. Press Esc first"));
        } else if (room_restart(room)) {
            tui->printed = 0;
            draw(tui, T("── 新的對話。之前的對話收在 .crossplay/old ──\n\n",
                        "── New conversation. The old one is in .crossplay/old ──\n\n"));
        } else {
            set_hint(tui, T("沒辦法把舊的對話移到 .crossplay/old",
                            "The old conversation could not be moved to .crossplay/old"));
        }
    } else if (strcmp(command, "/stop") == 0) {
        room_stop(room);
    } else if (strcmp(command, "/quit") == 0) {
        tui->quit = true;
    } else {
        set_hint(tui, T("沒有這個指令，輸入 /help 看說明",
                        "There is no such command. Type /help to see all of them"));
    }
}

static void submit(Tui *tui)
{
    if (tui->creating) {
        answer_question(tui);
        return;
    }
    char *text = copy_text(buffer_string(&tui->editor.text));
    set_editor(tui, "");
    if (is_command(text)) {
        run_command(tui, text);
    } else if (text[strspn(text, " \t\n")] != '\0') {
        room_say(tui->room, text);
        tui->said = process_now_ms();
    } else if (room_paused(tui->room)) {
        room_continue(tui->room);
        tui->said = process_now_ms();
    }
    free(text);
}

/* Puts an older or newer message of the human into the editor. */
static void browse_history(Tui *tui, bool older)
{
    const Chat *chat = &tui->room->chat;
    size_t i = tui->history == SIZE_MAX ? chat->count : tui->history;
    while (older ? i-- > 0 : ++i < chat->count) {
        const Message *message = &chat->messages[i];
        if (message->name != NULL && message->ai == NULL) {
            if (tui->history == SIZE_MAX) {
                tui->draft = copy_text(buffer_string(&tui->editor.text));
            }
            editor_set(&tui->editor, message->text);
            tui->history = i;
            return;
        }
    }
    if (!older && tui->history != SIZE_MAX) {
        char *draft = tui->draft;
        tui->draft = NULL;
        set_editor(tui, draft);
        free(draft);
    }
}

static bool starts_with(const char *text, const char *start)
{
    return text_same(text, start, strlen(start));
}

/* Returns the choice with this number for what was typed, or NULL after the last one. */
static const char *completion_choice(const Tui *tui, const char *typed, size_t number)
{
    if (*typed == '/') {
        for (size_t i = 0; i < COMMAND_COUNT; i++) {
            if (starts_with(commands[i], typed) && number-- == 0) {
                return commands[i];
            }
        }
        return NULL;
    }
    const Team *team = &tui->room->team;
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        /* "@co" finds the member played by Codex, which is easier to type than Chinese. */
        if ((starts_with(member->name, typed) || starts_with(member->ai->id, typed)
             || starts_with(member->ai->name, typed)) && number-- == 0) {
            return member->name;
        }
    }
    bool everybody = starts_with("大家", typed) || starts_with("all", typed)
        || starts_with("everyone", typed);
    return team->count > 1 && everybody && number == 0 ? T("大家", "everyone") : NULL;
}

static void complete(Tui *tui)
{
    Completion *completion = &tui->completion;
    Editor *editor = &tui->editor;
    const char *text = buffer_string(&editor->text);
    if (completion->active) {
        completion->choice++;
    } else {
        /* Look for the @ or / that the caret is still behind. */
        size_t start = editor->caret;
        while (start > 0 && strchr(" \n", text[start - 1]) == NULL && text[start - 1] != '@'
               && !(start >= 3 && strncmp(text + start - 3, "＠", 3) == 0)) {
            start--;
        }
        bool at = start > 0 && strchr(" \n", text[start - 1]) == NULL;
        bool command = !at && start == 0 && *text == '/';
        if (!at && !command) {
            start = editor->caret;
        }
        free(completion->typed);
        completion->typed = copy_bytes(text + start, editor->caret - start);
        completion->from = !at ? start : text[start - 1] == '@' ? start - 1 : start - 3;
        completion->to = editor->caret;
        completion->choice = 0;
    }
    const char *choice = completion_choice(tui, completion->typed, completion->choice);
    if (choice == NULL && completion->choice != 0) {
        completion->choice = 0;
        choice = completion_choice(tui, completion->typed, 0);
    }
    if (choice == NULL) {
        return;
    }
    Buffer filled = {0};
    if (*choice == '/') {
        buffer_text(&filled, choice);
    } else {
        /* "hello@name" would look like an e-mail address. */
        char before = completion->from == 0 ? ' ' : text[completion->from - 1];
        bool letter = (before >= '0' && before <= '9') || (before >= 'a' && before <= 'z')
            || (before >= 'A' && before <= 'Z');
        buffer_format(&filled, "%s@%s ", letter ? " " : "", choice);
    }
    editor_replace(editor, completion->from, completion->to, filled.data);
    completion->to = editor->caret;
    completion->active = true;
    buffer_free(&filled);
}

static void interrupt(Tui *tui)
{
    uint64_t now = process_now_ms();
    if (tui->creating) {
        cancel_create(tui);
    } else if (tui->editor.text.size != 0) {
        set_editor(tui, "");
    } else if (tui->interrupt != 0 && now - tui->interrupt < CONFIRM_MS) {
        tui->quit = true;
    } else {
        room_stop(tui->room);
        tui->interrupt = now;
        set_hint(tui, T("再按一次 Ctrl+C 就會離開", "Press Ctrl+C again to leave"));
    }
}

static void handle_key(Tui *tui, const Key *key, bool more)
{
    if (key->kind == KEY_NONE) {
        return;
    }
    buffer_clear(&tui->hint);
    if (key->kind != KEY_TAB) {
        tui->completion.active = false;
    }
    switch (key->kind) {
    case KEY_TEXT:
        editor_insert(&tui->editor, key->text, key->length);
        break;
    case KEY_PASTE:
    case KEY_PASTE_END:
        tui->pasting = key->kind == KEY_PASTE;
        break;
    case KEY_NEW_LINE:
        /* Text from Windows has two characters at the end of a line. One is enough. */
        if (!tui->pasting || tui->last != KEY_ENTER) {
            editor_insert(&tui->editor, "\n", 1);
        }
        break;
    case KEY_ENTER:
        /* Pasted text arrives in one piece. Its line breaks must not send the message. */
        if (tui->pasting || more) {
            editor_insert(&tui->editor, "\n", 1);
        } else {
            submit(tui);
        }
        break;
    case KEY_TAB:
        if (tui->pasting || more) {
            editor_insert(&tui->editor, "\t", 1);
        } else if (!tui->creating) {
            complete(tui);
        }
        break;
    case KEY_ESCAPE:
        if (!tui->creating) {
            room_stop(tui->room);
        } else if (tui->create.can_change_me && tui->create.question == ASK_NAME) {
            bool had_me_line = tui->create.first == ASK_ME;
            create_back(&tui->create);
            buffer_clear(&tui->problem);
            set_editor(tui, tui->room->team.me == NULL ? "" : tui->room->team.me);
            if (had_me_line) {
                redraw_all(tui);
            }
        } else if (is_first(tui)) {
            set_hint(tui, T("按 Ctrl+C 可以離開，不會存任何東西",
                            "Press Ctrl+C to leave. Nothing will be saved"));
        } else {
            cancel_create(tui);
        }
        break;
    case KEY_INTERRUPT:
        interrupt(tui);
        break;
    case KEY_CLOSE:
        if (tui->editor.text.size == 0 && tui->creating) {
            cancel_create(tui);
        } else if (tui->editor.text.size == 0) {
            tui->quit = true;
        } else {
            editor_key(&tui->editor, KEY_DELETE, input_width(tui));
        }
        break;
    case KEY_REDRAW:
        redraw_all(tui);
        break;
    case KEY_UP:
    case KEY_DOWN:
        if (!editor_key(&tui->editor, key->kind, input_width(tui)) && !tui->creating) {
            browse_history(tui, key->kind == KEY_UP);
        }
        break;
    default:
        editor_key(&tui->editor, key->kind, input_width(tui));
        break;
    }
    tui->last = key->kind;
}

/* Returns false when the terminal is gone. */
static bool handle_input(Tui *tui)
{
    unsigned wait = room_active(tui->room) ? 40 : 200;
    /* A single Esc is only known after a moment without more bytes. */
    int count = terminal_read(tui->bytes + tui->count, sizeof(tui->bytes) - tui->count,
                              tui->count != 0 ? 40 : wait);
    if (count < 0) {
        return false;
    }
    tui->count += (size_t)count;
    size_t used = 0;
    while (used < tui->count && !tui->quit) {
        Key key;
        size_t length = key_read(tui->bytes + used, tui->count - used, count == 0, &key);
        if (length == 0) {
            break;
        }
        used += length;
        handle_key(tui, &key, used < tui->count);
    }
    memmove(tui->bytes, tui->bytes + used, tui->count - used);
    tui->count -= used;
    return true;
}

static void check_size(Tui *tui)
{
    static int new_width, new_height;
    static uint64_t since;
    int width, height;
    terminal_size(&width, &height);
    if (width == tui->width && height == tui->height) {
        since = 0;
        return;
    }
    uint64_t now = process_now_ms();
    if (since == 0 || width != new_width || height != new_height) {
        new_width = width;
        new_height = height;
        since = now;
    } else if (now - since >= SETTLE_MS) {
        bool wide = width != tui->width;
        tui->width = width;
        tui->height = height;
        since = 0;
        if (wide) {
            redraw_all(tui);
        }
    }
}

static bool open_screen(Tui *tui)
{
    tui->history = SIZE_MAX;
    tui->color = terminal_colors(TO_OUTPUT);
    if (!terminal_start()) {
        return false;
    }
    terminal_size(&tui->width, &tui->height);
    /* Ask the terminal to mark pasted text. */
    terminal_write(TO_OUTPUT, "\x1b[?2004h", 8);
    return true;
}

/* Leaves the screen with what was printed and without the input line. */
static void close_screen(Tui *tui)
{
    Buffer out = {0};
    buffer_text(&out, "\x1b[?2004l\r");
    if (tui->caret_row > 0) {
        buffer_format(&out, "\x1b[%dA", tui->caret_row);
    }
    buffer_text(&out, "\x1b[J");
    terminal_write(TO_OUTPUT, out.data, out.size);
    buffer_free(&out);
    terminal_stop();
    editor_free(&tui->editor);
    create_free(&tui->create);
    buffer_free(&tui->problem);
    buffer_free(&tui->frame);
    buffer_free(&tui->hint);
    free(tui->draft);
    free(tui->completion.typed);
}

static void run_screen(Tui *tui, bool (*interrupted)(void))
{
    Room *room = tui->room;
    bool active = false;
    bool saved = true;
    while (!tui->quit && !interrupted()) {
        room_step(room);
        if (active && !room_active(room) && process_now_ms() - tui->said >= BELL_MS) {
            terminal_write(TO_OUTPUT, "\a", 1);
        }
        active = room_active(room);
        if (saved && !room->chat.saved && !is_first(tui)) {
            saved = false;
            set_hint(tui, T("對話沒辦法寫進 .crossplay/chat.jsonl，離開後會消失",
                            "Cannot save .crossplay/chat.jsonl. This chat will be lost when you leave"));
        }
        check_size(tui);
        draw(tui, "");
        if (!handle_input(tui)) {
            break;
        }
    }
}

TuiResult tui_create(const char *folder, Team *team, bool (*interrupted)(void))
{
    /* A room without members and without a chat. Nobody can speak in it. */
    Room room = {.folder = copy_text(folder), .team = *team, .speaker = -1};
    Tui tui = {.room = &room};
    TuiResult result = TUI_UNUSABLE;
    if (open_screen(&tui)) {
        start_create(&tui);
        tui.quit = !tui.creating;
        run_screen(&tui, interrupted);
        result = tui.create.question == ASK_DONE ? TUI_DONE : TUI_CANCELED;
        close_screen(&tui);
    }
    *team = room.team;      /* it may have the name of the human now */
    free(room.folder);
    return result;
}

TuiResult tui_run(Room *room, bool (*interrupted)(void))
{
    Tui tui = {.room = room};
    if (!open_screen(&tui)) {
        return TUI_UNUSABLE;
    }
    show_welcome(&tui);
    run_screen(&tui, interrupted);
    /* Let the one who is speaking stop properly, so that the chat says so. */
    room_stop(room);
    for (int i = 0; room->speaker >= 0 && i < 150; i++) {
        room_step(room);
        process_sleep(20);
    }
    set_editor(&tui, "");
    draw(&tui, "");
    close_screen(&tui);
    return TUI_DONE;
}
