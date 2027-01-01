#include "tui.h"
#include "create.h"
#include "draw.h"
#include "editor.h"
#include "lang.h"
#include "menu.h"
#include "setup.h"
#include "side.h"
#include "talk.h"
#include "terminal.h"
#include "text.h"
#include "view.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    WIDE = 90,              /* with so many columns there is room for the column on the left */
    LEAST_WIDTH = 40,
    LEAST_HEIGHT = 12,
    MOST_WIDTH = 104,       /* longer lines are hard to read */
    POPUP_WIDTH = 78,
    INPUT_ROWS = 8,
    BUSY_MS = 160,          /* how often the sign of somebody who is answering moves */
    CONFIRM_MS = 3000,      /* time for the second Ctrl+C */
    BELL_MS = 20000         /* ring when the human had to wait longer than this */
};

static const char help_chinese[] =
    "說話\n"
    "  Enter       送出。輸入框上會寫這句話要傳給誰\n"
    "  Tab         換一個人回答，也可以用滑鼠點名字\n"
    "  @名字       指定誰回答，可以一次找好幾位；@大家 會請每一位都回答\n"
    "  Alt+Enter   換行，也可以按 Ctrl+J\n"
    "  ↑ ↓         找以前說過的話\n"
    "  有人正在回答時也可以插話，對方說完後就會看到\n"
    "停止\n"
    "  Esc         請正在回答的人停下來，也取消後面等著說話的人\n"
    "看前面的對話\n"
    "  PgUp PgDn   往上看、往下看，滑鼠滾輪也可以\n"
    "  Shift       按住就能用滑鼠選文字（macOS 是 Fn，iTerm2 是 Option）\n"
    "指令\n"
    "  /copy       複製上一則回答\n"
    "  /who        看聊天室裡有誰，這次聊天各回答了幾次、用了多少 token\n"
    "  /add        再加一個角色，馬上就能一起聊\n"
    "  /new        收起現在的對話，重新開始\n"
    "  /stop       和 Esc 一樣\n"
    "  /quit       離開。對話會留著，下次接著聊\n";

static const char help_english[] =
    "Talking\n"
    "  Enter       send. Above the input it says who will get it\n"
    "  Tab         write to somebody else. Clicking on a name does the same\n"
    "  @name       choose who answers, also several. @everyone asks all\n"
    "  Alt+Enter   new line, like Ctrl+J\n"
    "  ↑ ↓         look for something you said before\n"
    "  You can also send while somebody is answering. They see it later\n"
    "Stopping\n"
    "  Esc         stop whoever is answering, and everybody who waits\n"
    "Looking back\n"
    "  PgUp PgDn   scroll up and down. The mouse wheel does the same\n"
    "  Shift       hold it to select text (macOS: Fn, iTerm2: Option)\n"
    "Commands\n"
    "  /copy       copy the last answer\n"
    "  /who        who is here, with answers and tokens in this chat\n"
    "  /add        make another character, who can join at once\n"
    "  /new        put this conversation away and start a new one\n"
    "  /stop       the same as Esc\n"
    "  /quit       leave. The conversation stays and goes on next time\n";

/* What covers the chat until it is closed. */
typedef enum { POPUP_NONE, POPUP_HELP, POPUP_WHO } Popup;

typedef struct {
    Room *room;
    Screen screen;
    int width;
    int height;
    bool dirty;             /* the picture has to be drawn again */
    unsigned step;          /* of the sign of somebody who is answering */
    uint64_t stepped;
    Side side;
    Talk talk;
    Menu menu;
    Editor editor;
    size_t idea;            /* the chosen one, while nobody has said anything yet */
    int target;             /* who gets the message. -1 leaves it to the room */
    bool chosen;            /* the human has chosen who gets it */
    Buffer hint;            /* shown instead of the keys until the next one */
    char bytes[8192];       /* typed, but not handled yet */
    size_t count;
    bool pasting;
    KeyKind last;           /* the key before this one */
    size_t history;         /* the old message in the editor. SIZE_MAX means a new one */
    char *draft;            /* the new message while looking at old ones */
    Popup popup;
    int popup_top;          /* rows above the visible part */
    int popup_rows;         /* rows of everything in it */
    int popup_height;       /* rows that are visible */
    bool creating;          /* what is typed answers the questions about a new character */
    Create create;
    Buffer problem;         /* why the last answer does not work */
    Buffer warning;         /* what the human has to know about the new character */
    uint64_t said;          /* when the human last spoke */
    uint64_t interrupt;     /* when Ctrl+C was pressed the first time */
    bool quit;
} Tui;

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

enum { IDEA_COUNT = 3 };

/* Something to begin with. */
static const char *idea(const Tui *tui, size_t index)
{
    bool several = tui->room->team.count > 1;
    return index == 0 ? T("做一個猜數字的網頁遊戲", "Make a number guessing game as a web page")
        : index == 1 ? T("看一下這個資料夾，告訴我裡面有什麼", "Look at this folder and tell me what is in it")
        : several ? T("幫我想五個專題題目，你們互相討論", "Find five ideas for a project and discuss them")
        : T("幫我想五個專題題目", "Find five ideas for a project");
}

static bool has_ideas(const Tui *tui)
{
    return tui->room->chat.count == 0 && !room_active(tui->room) && tui->editor.text.size == 0;
}

/* Who will get the message that is being typed. Returns how many there are. Mentions in the
   text count more than what was chosen. */
static size_t find_receivers(const Tui *tui, size_t found[MAX_MEMBERS])
{
    const Room *room = tui->room;
    const char *text = buffer_string(&tui->editor.text);
    size_t count = team_mentions(&room->team, text, MENTION_NOBODY, found);
    if (count == 0) {
        found[count++] = tui->target >= 0 ? (size_t)tui->target : room_listener(room);
    }
    return count;
}

/* The receiver must not change while the human is typing, just because somebody else begins to
   speak. */
static void keep_receiver(Tui *tui)
{
    if (tui->editor.text.size == 0 && !tui->chosen) {
        tui->target = -1;
    } else if (tui->target < 0) {
        tui->target = (int)room_listener(tui->room);
    }
}

static void choose_receiver(Tui *tui, size_t member)
{
    const Team *team = &tui->room->team;
    const char *text = buffer_string(&tui->editor.text);
    size_t found[MAX_MEMBERS];
    size_t count = team_mentions(team, text, MENTION_NOBODY, found);
    size_t length = 0;
    if (count == 1 && team_mention(team, text, text + strlen(text), ' ', &length) >= 0) {
        /* The message starts with a name, so that is what has to change. */
        Buffer name = {0};
        size_t caret = tui->editor.caret;
        buffer_format(&name, "@%s", team->members[member].name);
        editor_replace(&tui->editor, 0, length, name.data);
        tui->editor.caret = caret < length ? name.size : caret - length + name.size;
        buffer_free(&name);
    } else if (count != 0) {
        set_hint(tui, T("這句話裡已經用 @ 寫了要傳給誰",
                        "The names with @ in this message already say who gets it"));
        return;
    }
    tui->target = (int)member;
    tui->chosen = true;
}

static void choose_next(Tui *tui, bool forward)
{
    size_t count = tui->room->team.count;
    size_t found[MAX_MEMBERS];
    if (count == 1) {
        set_hint(tui, T("現在只有一個角色，用 /add 可以再加",
                        "There is only one character. /add makes another one"));
        return;
    }
    find_receivers(tui, found);
    choose_receiver(tui, (found[0] + (forward ? 1 : count - 1)) % count);
}

/* Where the conversation and the input are. */
typedef struct {
    bool wide;              /* with the column on the left */
    int x;
    int width;
} Layout;

static Layout layout_of(const Tui *tui)
{
    bool wide = tui->width >= WIDE && side_fits(tui->room, tui->height);
    int x = wide ? SIDE_WIDTH + 4 : 2;
    int width = tui->width - x - (wide ? 4 : 2);
    return (Layout){wide, x, width < MOST_WIDTH ? width : MOST_WIDTH};
}

/* How many rows the input has now, and which one of them is the first visible one. */
static int input_rows(const Editor *editor, int width, int most, int *first)
{
    Place caret = editor_place(editor, editor->caret, width);
    int total = editor_place(editor, editor->text.size, width).row + 1;
    int shown = total < most ? total : most;
    *first = caret.row < shown ? 0 : caret.row - shown + 1;
    return shown;
}

/* Draws the text being typed and puts the real caret into it. Input methods for Chinese show
   their window there. */
static void draw_editor(Screen *screen, const Editor *editor, Area area, int first)
{
    Place caret = editor_place(editor, editor->caret, area.width);
    for (int i = 0; i < area.height; i++) {
        Buffer row = {0};
        editor_row(editor, first + i, area.width, &row);
        screen_text(screen, area.x, area.y + i, buffer_string(&row), COLOR_TEXT);
        buffer_free(&row);
    }
    screen_caret(screen, area.x + caret.column, area.y + caret.row - first);
}

/* The title of the input says who will get it. */
static void draw_receivers(Tui *tui, int x, int y, int end)
{
    const Team *team = &tui->room->team;
    size_t found[MAX_MEMBERS];
    size_t count = find_receivers(tui, found);
    x = screen_text(&tui->screen, x, y, T(" 傳給 ", " To "), COLOR_SOFT);
    for (size_t i = 0; i < count && x < end - 2; i++) {
        if (i != 0) {
            x = screen_text(&tui->screen, x, y, T("、", ", "), COLOR_SOFT);
        }
        x = draw_fit(&tui->screen, x, y, end - 1 - x, team->members[found[i]].name,
                     (COLOR_MEMBER + (int)found[i]) | LOOK_BOLD);
    }
    screen_text(&tui->screen, x, y, " ", COLOR_SOFT);
}

static void draw_hints(Tui *tui, int x, int y, int end)
{
    const Room *room = tui->room;
    KeyHint hints[8];
    size_t count = 0;
    if (tui->hint.size != 0) {
        draw_fit(&tui->screen, x, y, end - x, tui->hint.data, COLOR_WARN);
        return;
    }
    if (tui->menu.count != 0) {
        hints[count++] = (KeyHint){"Enter", T("選這個", "take this one"), -1};
        hints[count++] = (KeyHint){"↑ ↓", T("換一個", "choose"), -1};
        hints[count++] = (KeyHint){"Esc", T("關掉選單", "close the menu"), -1};
        draw_keys(&tui->screen, x, y, end, hints, count);
        return;
    }
    bool go_on = tui->editor.text.size == 0 && room_paused(room);
    hints[count++] = (KeyHint){"Enter", go_on ? T("讓大家繼續", "let them go on")
                               : T("送出", "send"), -1};
    if (room_active(room)) {
        hints[count++] = (KeyHint){"Esc", T("停止", "stop"), DO_STOP};
    }
    if (room->team.count > 1) {
        hints[count++] = (KeyHint){"Tab", T("換人", "switch"), DO_NEXT};
    }
    hints[count++] = (KeyHint){"@", T("點名", "call somebody"), DO_MENTION};
    hints[count++] = (KeyHint){"/", T("選單", "menu"), DO_MENU};
    if (!layout_of(tui).wide) {
        hints[count++] = (KeyHint){"F1", T("說明", "help"), DO_HELP};
    }
    if (talk_has_more(&tui->talk)) {
        hints[count++] = (KeyHint){"PgUp", T("看前面", "look back"), DO_UP};
    }
    draw_keys(&tui->screen, x, y, end, hints, count);
}

/* Helps when nobody has said anything yet. */
static void draw_ideas(Tui *tui, Area area)
{
    Screen *screen = &tui->screen;
    const Team *team = &tui->room->team;
    int y = area.y + (area.height > 16 ? (area.height - 8) / 2 : area.height > 8 ? 1 : 0);
    int widest = 0;
    Buffer title = {0};
    if (team->count > 1) {
        buffer_text(&title, T("大家到齊了。想做什麼？", "Everybody is here. What would you like to do?"));
    } else {
        buffer_format(&title, T("%s準備好了。想做什麼？", "%s is ready. What would you like to do?"),
                      team->members[0].name);
    }
    draw_fit(screen, area.x, y, area.width, title.data, COLOR_TEXT | LOOK_BOLD);
    buffer_free(&title);
    draw_fit(screen, area.x, y + 1, area.width,
             T("直接打字，或選一個開始：", "Just type, or choose something to begin with:"), COLOR_DIM);
    for (size_t i = 0; i < IDEA_COUNT; i++) {
        int width = text_width(idea(tui, i), strlen(idea(tui, i)));
        widest = width > widest ? width : widest;
    }
    int width = widest + 4 < 50 ? 50 : widest + 4;
    for (size_t i = 0; i < IDEA_COUNT; i++) {
        bool picked = tui->idea == i;
        Area line = {area.x - 1, y + 3 + (int)i, width < area.width + 2 ? width : area.width + 2, 1};
        if (picked) {
            screen_fill(screen, line, COLOR_PICKED);
        }
        draw_fit(screen, area.x + 1, line.y, line.width - 3, idea(tui, i),
                 picked ? COLOR_ACCENT | LOOK_BOLD : COLOR_SOFT);
        screen_zone(screen, line, DO_ITEM + (int)i);
    }
    draw_fit(screen, area.x, y + 4 + IDEA_COUNT, area.width,
             T("↑ ↓ 選擇，Enter 放進輸入框", "↑ ↓ choose, Enter puts it into the input"), COLOR_DIM);
}

static void draw_chat(Tui *tui)
{
    Screen *screen = &tui->screen;
    const Room *room = tui->room;
    Layout layout = layout_of(tui);
    int x = layout.x;
    int width = layout.width;
    size_t found[MAX_MEMBERS];
    bool chosen[MAX_MEMBERS] = {false};
    for (size_t i = find_receivers(tui, found); i-- > 0;) {
        chosen[found[i]] = true;
    }
    if (layout.wide) {
        side_draw(&tui->side, screen, (Area){0, 0, SIDE_WIDTH, tui->height}, room, chosen,
                  tui->step);
    } else {
        side_draw_line(screen, (Area){0, 0, tui->width, 1}, room, chosen, tui->step);
    }

    int first;
    int most = tui->height / 3 < INPUT_ROWS ? tui->height / 3 : INPUT_ROWS;
    int rows = input_rows(&tui->editor, width - 2, most, &first);
    Area box = {x - 1, tui->height - rows - 3, width + 2, rows + 2};
    int top = layout.wide ? 1 : 2;
    Area talk = {x, top, width, box.y - 1 - top};
    talk_draw(&tui->talk, screen, talk, room, tui->step, DO_END);
    if (has_ideas(tui)) {
        draw_ideas(tui, talk);
    }

    screen_box(screen, box, COLOR_LINE);
    draw_receivers(tui, box.x + 2, box.y, box.x + box.width - 1);
    if (tui->editor.text.size == 0) {
        draw_fit(screen, x + 1, box.y + 1, width - 2, room_paused(room)
                 ? T("按 Enter 讓大家繼續，或直接說話…", "Press Enter to let them go on, or type…")
                 : T("說點什麼…", "Say something…"), COLOR_DIM);
    }
    draw_editor(screen, &tui->editor, (Area){x + 1, box.y + 1, width - 2, rows}, first);
    draw_hints(tui, x + 1, tui->height - 1, x + width);
    menu_draw(&tui->menu, screen, box.x, top, box.y, box.width, &room->team);
}

/* The lines that do not start with a space are titles. */
static int draw_help(Screen *screen, int x, int y, int width)
{
    int top = y;
    for (const char *line = T(help_chinese, help_english); *line != '\0';) {
        size_t length = strcspn(line, "\n");
        char *text = copy_bytes(line, length);
        y += view_draw_text(screen, x, y, width, text, *text == ' ' ? COLOR_TEXT
                            : COLOR_ACCENT | LOOK_BOLD);
        free(text);
        line += length + (line[length] == '\n');
    }
    return y - top;
}

/* Draws what is inside of the popup and returns how many rows it has. */
static int draw_page(const Tui *tui, Screen *screen, int x, int y, int width)
{
    const Room *room = tui->room;
    if (tui->popup == POPUP_HELP) {
        return draw_help(screen, x, y, width);
    }
    return view_draw_who(screen, x, y, width, &room->team, &room->chat);
}

static void draw_open_popup(Tui *tui)
{
    Screen *screen = &tui->screen;
    int width = tui->width - 4 < POPUP_WIDTH ? tui->width - 4 : POPUP_WIDTH;
    int rows = draw_page(tui, NULL, 0, 0, width - 6);
    int most = tui->height - 2 - 5;
    int shown = rows < most ? rows : most;
    Area box = {(tui->width - width) / 2, (tui->height - shown - 5) / 2, width, shown + 5};
    draw_popup(screen, box, tui->popup == POPUP_HELP ? T("說明", "Help")
               : T("誰在這裡", "Who is here"));
    tui->popup_rows = rows;
    tui->popup_height = shown;
    tui->popup_top = tui->popup_top > rows - shown ? rows - shown : tui->popup_top;
    tui->popup_top = tui->popup_top < 0 ? 0 : tui->popup_top;
    Area inside = {box.x + 3, box.y + 2, width - 6, shown};
    Area before = screen_clip(screen, inside);
    draw_page(tui, screen, inside.x, inside.y - tui->popup_top, inside.width);
    screen_clip(screen, before);
    KeyHint hints[2];
    size_t count = 0;
    if (rows > shown) {
        hints[count++] = (KeyHint){"↑ ↓", T("往下看", "scroll"), -1};
    }
    hints[count++] = (KeyHint){"Esc", T("關閉", "close"), DO_CLOSE};
    draw_keys(screen, inside.x, box.y + box.height - 2, inside.x + inside.width, hints, count);
}

/* The questions about a new character. */
static void draw_questions(Tui *tui)
{
    Screen *screen = &tui->screen;
    int width = tui->width - 4 < POPUP_WIDTH ? tui->width - 4 : POPUP_WIDTH;
    int x = (tui->width - width) / 2;
    int y = 1;
    Buffer lines = {0};
    Buffer title = {0};
    Buffer details = {0};
    screen_text(screen, x, y, "Crossplay", COLOR_ACCENT | LOOK_BOLD);
    y += 2;
    y += view_draw_text(screen, x, y, width, is_first(tui)
                        ? T("這個資料夾還沒有角色。先創一個，創好就能開始聊天。",
                            "This folder has no characters yet. Make one, and the chat can start.")
                        : T("新角色", "New character"), COLOR_SOFT);
    for (int i = tui->create.first; i < (int)tui->create.question; i++) {
        create_line(&lines, &tui->create, (Question)i);
    }
    y += view_draw_text(screen, x, y, width, buffer_string(&lines), COLOR_TEXT) + 1;
    if (tui->warning.size != 0) {
        const KeyHint go_on = {"Enter", T("知道了", "I understand"), -1};
        y += view_draw_text(screen, x, y, width, tui->warning.data, COLOR_WARN) + 1;
        draw_keys(screen, x, y, x + width, &go_on, 1);
        buffer_free(&lines);
        return;
    }
    create_ask(&title, &details, &tui->create);
    if (tui->problem.size != 0) {
        y += view_draw_text(screen, x, y, width, tui->problem.data, COLOR_WARN);
    }
    y += view_draw_text(screen, x, y, width, buffer_string(&title), COLOR_TEXT | LOOK_BOLD);
    y += view_draw_text(screen, x, y, width, buffer_string(&details), COLOR_DIM);
    buffer_free(&lines);
    buffer_free(&title);
    buffer_free(&details);

    int first;
    int rows = input_rows(&tui->editor, width - 4, 3, &first);
    y = y > tui->height - rows - 3 ? tui->height - rows - 3 : y;
    Area box = {x, y, width, rows + 2};
    screen_fill(screen, box, COLOR_BASE);
    screen_box(screen, box, COLOR_LINE);
    draw_editor(screen, &tui->editor, (Area){x + 2, y + 1, width - 4, rows}, first);
    bool own = tui->create.question == ASK_NAME && tui->create.can_change_me;
    const KeyHint hints[] = {
        {"Enter", T("下一題", "next"), -1},
        {is_first(tui) ? "Ctrl+C" : "Esc", is_first(tui) ? T("離開，不會存", "leave without saving")
         : T("取消，不會存", "cancel without saving"), -1},
        {"Esc", T("改自己名字", "your name"), -1}
    };
    if (tui->hint.size != 0) {
        draw_fit(screen, x + 2, y + rows + 2, width - 4, tui->hint.data, COLOR_WARN);
    } else {
        draw_keys(screen, x + 2, y + rows + 2, x + width, hints, own ? 3 : 2);
    }
}

static void draw(Tui *tui)
{
    Screen *screen = &tui->screen;
    screen_clear(screen, tui->width, tui->height);
    if (tui->width < LEAST_WIDTH || tui->height < LEAST_HEIGHT) {
        view_draw_text(screen, 0, 0, tui->width, T("視窗太小了，請拉大一點。",
                       "This window is too small. Please make it bigger."), COLOR_TEXT);
    } else if (tui->creating) {
        draw_questions(tui);
    } else {
        draw_chat(tui);
        if (tui->popup != POPUP_NONE) {
            draw_open_popup(tui);
        }
    }
    Buffer out = {0};
    screen_send(screen, &out);
    if (out.size != 0) {
        terminal_write(TO_OUTPUT, out.data, out.size);
    }
    buffer_free(&out);
    tui->dirty = false;
}

static void set_editor(Tui *tui, const char *text)
{
    editor_set(&tui->editor, text);
    tui->history = SIZE_MAX;
    free(tui->draft);
    tui->draft = NULL;
}

static void open_popup(Tui *tui, Popup popup)
{
    tui->popup = popup;
    tui->popup_top = 0;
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
    set_hint(tui, T("取消了，沒有加角色", "Canceled, nobody was added"));
}

/* The new character is saved. */
static void finish_create(Tui *tui)
{
    buffer_clear(&tui->warning);
    if (is_first(tui)) {
        tui->quit = true;               /* the chat room can open now */
        return;
    }
    room_join(tui->room, &tui->create.member);
    tui->create.member = (Member){0};
    tui->creating = false;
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
    if (good && done) {
        create_warning(&tui->warning, create);
        if (tui->warning.size == 0) {
            finish_create(tui);
        }
    }
}

/* Gives the last answer to the terminal, which puts it into the clipboard of the human, even
   when Crossplay runs on another computer. Nobody can tell whether the terminal did that. */
static void copy_answer(Tui *tui)
{
    const Chat *chat = &tui->room->chat;
    for (size_t i = chat->count; i-- > 0;) {
        const Message *message = &chat->messages[i];
        if (message->ai != NULL) {
            terminal_copy(message->text, strlen(message->text));
            buffer_clear(&tui->hint);
            buffer_format(&tui->hint, T("複製了%s的回答。貼不出來的話，代表這個終端機不支援",
                                        "Copied the answer of %s, if this terminal allows it"),
                          message->name);
            return;
        }
    }
    set_hint(tui, T("還沒有可以複製的回答", "There is no answer to copy yet"));
}

/* Returns false when there is no such command. */
static bool run_command(Tui *tui, const char *command)
{
    Room *room = tui->room;
    if (strcmp(command, "/help") == 0) {
        open_popup(tui, POPUP_HELP);
    } else if (strcmp(command, "/who") == 0) {
        open_popup(tui, POPUP_WHO);
    } else if (strcmp(command, "/copy") == 0) {
        copy_answer(tui);
    } else if (strcmp(command, "/add") == 0 || menu_rest(command, "/add") != NULL) {
        start_create(tui);
        if (tui->creating) {
            set_editor(tui, command + 4 + strspn(command + 4, " "));
        }
    } else if (strcmp(command, "/new") == 0) {
        if (room->speaker >= 0) {
            set_hint(tui, T("還有人在回答，請先按 Esc 停止",
                            "Somebody is still answering. Press Esc first"));
        } else if (room_restart(room)) {
            talk_restart(&tui->talk);
            set_hint(tui, T("新的對話。之前的對話收在 .crossplay/old",
                            "New conversation. The old one is in .crossplay/old"));
        } else {
            set_hint(tui, T("沒辦法把舊的對話移到 .crossplay/old",
                            "The old conversation could not be moved to .crossplay/old"));
        }
    } else if (strcmp(command, "/stop") == 0) {
        room_stop(room);
    } else if (strcmp(command, "/quit") == 0) {
        tui->quit = true;
    } else {
        set_hint(tui, T("沒有這個指令，打 / 可以看全部的指令",
                        "There is no such command. Type / to see all of them"));
        return false;
    }
    return true;
}

/* Sends a message to the one whose name stands above the input. */
static void say(Tui *tui, const char *text)
{
    Room *room = tui->room;
    Buffer message = {0};
    size_t found[MAX_MEMBERS];
    if (team_mentions(&room->team, text, MENTION_NOBODY, found) == 0 && tui->target >= 0
        && (size_t)tui->target != room_listener(room)) {
        /* The room would choose somebody else. With a name in the message, everybody who reads
           it later also knows who was meant. A code block has to start on a line of its own. */
        buffer_format(&message, "@%s%s", room->team.members[tui->target].name,
                      strncmp(text, "```", 3) == 0 ? "\n" : " ");
    }
    buffer_text(&message, text);
    room_say(room, message.data);
    buffer_free(&message);
    talk_end(&tui->talk);
    tui->target = -1;
    tui->chosen = false;
    tui->said = process_now_ms();
}

static void submit(Tui *tui)
{
    if (tui->creating) {
        answer_question(tui);
        return;
    }
    char *text = copy_text(buffer_string(&tui->editor.text));
    set_editor(tui, "");
    if (menu_is_command(text)) {
        if (!run_command(tui, text)) {
            set_editor(tui, text);      /* so that it can be corrected */
        }
    } else if (text[strspn(text, " \t\n")] != '\0') {
        say(tui, text);
    } else if (room_paused(tui->room)) {
        room_continue(tui->room);
        tui->said = process_now_ms();
    } else if (has_ideas(tui)) {
        set_editor(tui, idea(tui, tui->idea));
    }
    free(text);
}

/* Takes the line that was chosen in the menu. A command begins at once. */
static void choose_item(Tui *tui)
{
    menu_complete(&tui->menu, &tui->editor);
    if (menu_is_command(buffer_string(&tui->editor.text))) {
        submit(tui);
    }
}

/* The menu gets the keys first. Returns whether it used this one. */
static bool menu_key(Tui *tui, KeyKind kind)
{
    Menu *menu = &tui->menu;
    if (menu->count == 0) {
        return false;
    }
    switch (kind) {
    case KEY_UP:
    case KEY_DOWN:
        menu_move(menu, kind == KEY_UP ? -1 : 1);
        return true;
    case KEY_TAB:
        menu_complete(menu, &tui->editor);
        return true;
    case KEY_ENTER:
        choose_item(tui);
        return true;
    case KEY_ESCAPE:
        menu_close(menu);
        return true;
    default:
        return false;
    }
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

static void interrupt(Tui *tui)
{
    uint64_t now = process_now_ms();
    if (tui->creating) {
        cancel_create(tui);
    } else if (tui->popup != POPUP_NONE) {
        tui->popup = POPUP_NONE;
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

static void escape(Tui *tui)
{
    if (!tui->creating) {
        room_stop(tui->room);
    } else if (tui->create.can_change_me && tui->create.question == ASK_NAME) {
        create_back(&tui->create);
        buffer_clear(&tui->problem);
        set_editor(tui, tui->room->team.me == NULL ? "" : tui->room->team.me);
    } else if (is_first(tui)) {
        set_hint(tui, T("按 Ctrl+C 可以離開，不會存任何東西",
                        "Press Ctrl+C to leave. Nothing will be saved"));
    } else {
        cancel_create(tui);
    }
}

static void click(Tui *tui, int what)
{
    if (what >= DO_MEMBER && what < DO_ADD) {
        choose_receiver(tui, (size_t)(what - DO_MEMBER));
        return;
    }
    if (what >= DO_ITEM) {
        size_t item = (size_t)(what - DO_ITEM);
        if (item < tui->menu.count) {
            tui->menu.picked = item;
            choose_item(tui);
        } else if (has_ideas(tui) && item < IDEA_COUNT) {
            set_editor(tui, idea(tui, item));
        }
        return;
    }
    switch (what) {
    case DO_ADD:
        set_editor(tui, "");
        start_create(tui);
        break;
    case DO_NEXT:
        choose_next(tui, true);
        break;
    case DO_MENTION:
        editor_insert(&tui->editor, "@", 1);
        break;
    case DO_MENU:
        if (tui->editor.text.size == 0) {
            editor_insert(&tui->editor, "/", 1);
        } else {
            set_hint(tui, T("選單要在空白的輸入框打 /", "For the menu, type / into the empty input"));
        }
        break;
    case DO_HELP:
        open_popup(tui, POPUP_HELP);
        break;
    case DO_STOP:
        room_stop(tui->room);
        break;
    case DO_UP:
        talk_page(&tui->talk, true);
        break;
    case DO_END:
        talk_end(&tui->talk);
        break;
    default:
        break;
    }
}

static void popup_key(Tui *tui, const Key *key, int what)
{
    int page = tui->popup_height > 1 ? tui->popup_height - 1 : 1;
    switch (key->kind) {
    case KEY_UP:
    case KEY_DOWN:
        tui->popup_top += key->kind == KEY_UP ? -1 : 1;
        break;
    case KEY_WHEEL_UP:
    case KEY_WHEEL_DOWN:
        tui->popup_top += key->kind == KEY_WHEEL_UP ? -3 : 3;
        break;
    case KEY_PAGE_UP:
    case KEY_PAGE_DOWN:
        tui->popup_top += key->kind == KEY_PAGE_UP ? -page : page;
        break;
    case KEY_CLICK:
        tui->popup = what == DO_CLOSE ? POPUP_NONE : tui->popup;
        break;
    case KEY_ESCAPE:
    case KEY_ENTER:
    case KEY_HELP:
    case KEY_INTERRUPT:
        tui->popup = POPUP_NONE;
        break;
    default:
        break;
    }
}

static int input_width(const Tui *tui)
{
    if (tui->creating) {
        return (tui->width - 4 < POPUP_WIDTH ? tui->width - 4 : POPUP_WIDTH) - 4;
    }
    return layout_of(tui).width - 2;
}

static void handle_key(Tui *tui, const Key *key, bool more)
{
    if (key->kind == KEY_NONE) {
        return;
    }
    tui->dirty = true;
    buffer_clear(&tui->hint);
    if (tui->warning.size != 0) {
        if (key->kind == KEY_ENTER || key->kind == KEY_ESCAPE || key->kind == KEY_INTERRUPT) {
            finish_create(tui);
        }
        return;
    }
    int what = key->kind == KEY_CLICK ? screen_touched(&tui->screen, key->x, key->y) : -1;
    if (tui->popup != POPUP_NONE) {
        popup_key(tui, key, what);
        return;
    }
    /* Pasted text arrives in one piece. Only these two keys can be a part of it. */
    bool pasted = (tui->pasting || more) && (key->kind == KEY_ENTER || key->kind == KEY_TAB);
    if (!tui->creating && !pasted && menu_key(tui, key->kind)) {
        menu_update(&tui->menu, &tui->room->team, &tui->editor);
        keep_receiver(tui);
        tui->last = key->kind;
        return;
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
        if (pasted) {
            editor_insert(&tui->editor, "\n", 1);
        } else {
            submit(tui);
        }
        break;
    case KEY_TAB:
        if (pasted) {
            editor_insert(&tui->editor, "\t", 1);
        } else if (!tui->creating) {
            choose_next(tui, true);
        }
        break;
    case KEY_BACKTAB:
        if (!tui->creating) {
            choose_next(tui, false);
        }
        break;
    case KEY_ESCAPE:
        escape(tui);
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
        screen_forget(&tui->screen);
        break;
    case KEY_HELP:
        if (!tui->creating) {
            open_popup(tui, POPUP_HELP);
        }
        break;
    case KEY_CLICK:
        click(tui, what);
        break;
    case KEY_WHEEL_UP:
    case KEY_WHEEL_DOWN:
        talk_scroll(&tui->talk, key->kind == KEY_WHEEL_UP ? -3 : 3);
        break;
    case KEY_PAGE_UP:
    case KEY_PAGE_DOWN:
        talk_page(&tui->talk, key->kind == KEY_PAGE_UP);
        break;
    case KEY_UP:
    case KEY_DOWN:
        if (!tui->creating && has_ideas(tui)) {
            tui->idea = (tui->idea + (key->kind == KEY_UP ? IDEA_COUNT - 1 : 1)) % IDEA_COUNT;
        } else if (!editor_key(&tui->editor, key->kind, input_width(tui)) && !tui->creating) {
            browse_history(tui, key->kind == KEY_UP);
        }
        break;
    default:
        editor_key(&tui->editor, key->kind, input_width(tui));
        break;
    }
    tui->last = key->kind;
    if (!tui->creating) {
        keep_receiver(tui);
        menu_update(&tui->menu, &tui->room->team, &tui->editor);
    }
}

/* Waits for keys, without an end when "wait" is negative. Returns false when the terminal is
   gone. */
static bool handle_input(Tui *tui, int wait)
{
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
        /* The mouse can move at any time, but pasted text goes on with more text. */
        handle_key(tui, &key, used < tui->count && tui->bytes[used] != '\x1b');
    }
    memmove(tui->bytes, tui->bytes + used, tui->count - used);
    tui->count -= used;
    return true;
}

static void check_size(Tui *tui)
{
    int width, height;
    terminal_size(&width, &height);
    tui->dirty |= width != tui->width || height != tui->height;
    tui->width = width;
    tui->height = height;
}

static bool open_window(Tui *tui)
{
    tui->history = SIZE_MAX;
    tui->target = -1;
    if (!terminal_start()) {
        return false;
    }
    screen_start(&tui->screen, terminal_palette());
    check_size(tui);
    tui->dirty = true;
    return true;
}

static void close_window(Tui *tui)
{
    terminal_stop();
    screen_free(&tui->screen);
    side_free(&tui->side);
    talk_free(&tui->talk);
    menu_free(&tui->menu);
    editor_free(&tui->editor);
    create_free(&tui->create);
    buffer_free(&tui->problem);
    buffer_free(&tui->warning);
    buffer_free(&tui->hint);
    free(tui->draft);
}

static void run_window(Tui *tui, bool (*interrupted)(void))
{
    Room *room = tui->room;
    bool active = false;
    bool saved = true;
    while (!tui->quit && !interrupted()) {
        tui->dirty |= room_step(room);
        uint64_t now = process_now_ms();
        if (active && !room_active(room) && now - tui->said >= BELL_MS) {
            terminal_write(TO_OUTPUT, "\a", 1);
        }
        active = room_active(room);
        if (saved && !room->chat.saved && !is_first(tui)) {
            saved = false;
            tui->dirty = true;
            set_hint(tui, T("對話沒辦法寫進 .crossplay/chat.jsonl，離開後會消失",
                            "Cannot save .crossplay/chat.jsonl. This chat will be lost when you leave"));
        }
        if (room->speaker >= 0 && now - tui->stepped >= BUSY_MS) {
            tui->stepped = now;
            tui->step++;
            tui->dirty = true;
        }
        check_size(tui);
        if (tui->dirty) {
            draw(tui);
        }
        /* When nobody is answering, nothing happens until the human does something. */
        if (!handle_input(tui, active ? 40 : -1)) {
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
    if (open_window(&tui)) {
        start_create(&tui);
        tui.quit = !tui.creating;
        run_window(&tui, interrupted);
        result = tui.create.question == ASK_DONE ? TUI_DONE : TUI_CANCELED;
        close_window(&tui);
    }
    *team = room.team;      /* it may have the name of the human now */
    free(room.folder);
    return result;
}

TuiResult tui_run(Room *room, bool (*interrupted)(void))
{
    Tui tui = {.room = room};
    if (!open_window(&tui)) {
        return TUI_UNUSABLE;
    }
    run_window(&tui, interrupted);
    /* Let the one who is speaking stop properly, so that the chat says so. */
    room_stop(room);
    if (room->speaker >= 0) {
        set_hint(&tui, T("正在離開…", "Leaving…"));
        draw(&tui);
    }
    for (int i = 0; room->speaker >= 0 && i < 150; i++) {
        room_step(room);
        process_sleep(20);
    }
    close_window(&tui);
    return TUI_DONE;
}
