#include "tui.h"
#include "allow.h"
#include "draw.h"
#include "editor.h"
#include "form.h"
#include "lang.h"
#include "lineup.h"
#include "menu.h"
#include "setup.h"
#include "side.h"
#include "start.h"
#include "talk.h"
#include "terminal.h"
#include "text.h"
#include "view.h"

#include <limits.h>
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
    "  Tab         換一個人回答，Shift+Tab 換回來，也可以用滑鼠點名字\n"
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
    "  /edit       改角色的設定，或讓角色離開，例如 /edit 小艾\n"
    "  /permission 調整每個角色能做什麼\n"
    "  /team       換成另一隊，現在的對話會先收起來\n"
    "  /name       改大家怎麼叫你\n"
    "  /new        收起現在的對話，重新開始\n"
    "  /stop       和 Esc 一樣\n"
    "  /quit       離開。對話會留著，下次接著聊\n";

static const char help_english[] =
    "Talking\n"
    "  Enter       send. Above the input it says who will get it\n"
    "  Tab         write to somebody else, like Shift+Tab or a click on a name\n"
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
    "  /edit       change or remove a character, for example /edit Kay\n"
    "  /permission choose what everybody may do\n"
    "  /team       change to another team and put this chat away\n"
    "  /name       change what everybody calls you\n"
    "  /new        put this conversation away and start a new one\n"
    "  /stop       the same as Esc\n"
    "  /quit       leave. The conversation stays and goes on next time\n";

/* The chat room, and what can come before it. */
typedef enum { PAGE_CHAT, PAGE_START, PAGE_AGREE } Page;

/* What covers the chat until it is closed. */
typedef enum { POPUP_NONE, POPUP_HELP, POPUP_WHO, POPUP_FORM, POPUP_ALLOW, POPUP_TEAM } Popup;

typedef struct {
    Page page;
    Room *room;             /* before the chat room only the folder and the team count */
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
    Start start;
    Team ready[LINEUP_COUNT];   /* the teams that are not on the page, as the human left them */
    bool made[LINEUP_COUNT];
    Lineup shown;               /* the one that is in the room */
    Team nobody;            /* only the settings, for the human who wants to make their own team */
    Agree agree;
    bool done;              /* the page before the chat room got its answer */
    size_t idea;            /* the chosen one, while nobody has said anything yet */
    int target;             /* who gets the message. -1 leaves it to the room */
    bool chosen;            /* the human has chosen who gets it */
    Buffer hint;            /* shown instead of the keys until the next one */
    char bytes[8192];       /* typed, but not handled yet */
    size_t count;
    uint64_t received;      /* when the last part of an unfinished key arrived */
    bool pasting;
    bool pasted_enter;      /* the key before this one was a pasted Enter */
    size_t history;         /* the old message in the editor. SIZE_MAX means a new one */
    char *draft;            /* the new message while looking at old ones */
    Popup popup;
    int popup_top;          /* rows above the visible part */
    int popup_rows;         /* rows of everything in it */
    int popup_height;       /* rows that are visible */
    Form form;
    Allow allow;
    Buffer problem;         /* why the chat room cannot begin */
    uint64_t said;          /* when the human last spoke */
    uint64_t interrupt;     /* when Ctrl+C was pressed the first time */
    bool quit;
} Tui;

static void set_hint(Tui *tui, const char *text)
{
    buffer_clear(&tui->hint);
    buffer_text(&tui->hint, text);
}

/* A hint about somebody. "format" has one %s for the name. */
static void set_hint_about(Tui *tui, const char *format, const char *name)
{
    Buffer text = {0};
    buffer_format(&text, format, name);
    buffer_clear(&tui->hint);
    text_space(&tui->hint, text.data);
    buffer_free(&text);
}

/* Something to begin with. */
static const char *idea(const Tui *tui, size_t index)
{
    return lineup_idea(lineup_of(&tui->room->team), index, tui->room->team.count > 1);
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
    size_t count = room_mentions(room, text, found);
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

static void say_leaving(Tui *tui)
{
    set_hint(tui, T("這個角色說完就會離開", "This character leaves after the answer"));
}

static void choose_receiver(Tui *tui, size_t member)
{
    const Team *team = &tui->room->team;
    if (room_member(tui->room, member) == NULL) {
        say_leaving(tui);
        return;
    }
    const char *text = buffer_string(&tui->editor.text);
    size_t found[MAX_MEMBERS];
    size_t count = team_mentions(team, text, MENTION_NOBODY, found);
    size_t length = 0;
    if (count == 1 && team_mention(team, text, text + strlen(text), ' ', &length) >= 0
        && team_mentions(team, text + length, MENTION_NOBODY, found) == 0) {
        /* The message starts with the only name in it, so that is what has to change. */
        Buffer name = {0};
        size_t caret = tui->editor.caret;
        buffer_format(&name, "@%s%s", team->members[member].name,
                      text_is_letter(text[length]) ? " " : "");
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
    size_t step = forward ? 1 : count - 1;
    size_t found[MAX_MEMBERS];
    if (count == 1) {
        set_hint(tui, T("現在只有一個角色，用 /add 可以再加",
                        "There is only one character. /add makes another one"));
        return;
    }
    find_receivers(tui, found);
    size_t next = (found[0] + step) % count;
    /* At most one of them is about to leave. */
    choose_receiver(tui, room_member(tui->room, next) != NULL ? next : (next + step) % count);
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
    for (size_t i = 0; i < count; i++) {
        const char *between = i == 0 ? "" : T("、", ", ");
        const char *name = team->members[found[i]].name;
        int width = text_width(between, strlen(between)) + text_width(name, strlen(name));
        /* When there are more names, "…" still needs a column. */
        if (i != 0 && x + width + (i + 1 < count) > end - 1) {
            x = screen_text(&tui->screen, x, y, "…", COLOR_SOFT);
            break;
        }
        x = screen_text(&tui->screen, x, y, between, COLOR_SOFT);
        x = draw_fit(&tui->screen, x, y, end - 1 - x, name,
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
    bool roomy = area.height >= LINEUP_IDEAS + 5;
    int y = area.y + (area.height > 16 ? (area.height - 8) / 2 : area.height > 8 ? 1 : 0);
    int widest = 0;
    Buffer title = {0};
    Buffer spaced = {0};
    if (team->count > 1) {
        buffer_text(&title, T("大家到齊了。想做什麼？", "Everybody is here. What would you like to do?"));
    } else {
        buffer_format(&title, T("%s準備好了。想做什麼？", "%s is ready. What would you like to do?"),
                      team->members[0].name);
    }
    text_space(&spaced, title.data);
    draw_fit(screen, area.x, y++, area.width, spaced.data, COLOR_TEXT | LOOK_BOLD);
    buffer_free(&title);
    buffer_free(&spaced);
    if (roomy) {
        draw_fit(screen, area.x, y, area.width,
                 T("直接打字，或選一個開始：", "Just type, or choose something to begin with:"),
                 COLOR_DIM);
        y += 2;
    }
    for (size_t i = 0; i < LINEUP_IDEAS; i++) {
        int width = text_width(idea(tui, i), strlen(idea(tui, i)));
        widest = width > widest ? width : widest;
    }
    int width = widest + 4 < 50 ? 50 : widest + 4;
    for (size_t i = 0; i < LINEUP_IDEAS; i++) {
        bool picked = tui->idea == i;
        Area line = {area.x - 1, y++, width < area.width + 2 ? width : area.width + 2, 1};
        if (picked) {
            screen_fill(screen, line, COLOR_PICKED);
        }
        draw_fit(screen, area.x + 1, line.y, line.width - 3, idea(tui, i),
                 picked ? COLOR_ACCENT | LOOK_BOLD : COLOR_SOFT);
        screen_zone(screen, line, DO_ITEM + (int)i);
    }
    draw_fit(screen, area.x, y + roomy, area.width,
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
                  found[0], tui->step);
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
    menu_draw(&tui->menu, screen, box.x, top, box.y, box.width);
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

/* Everybody has some rows, with an empty one in between. */
static int draw_who(Screen *screen, int x, int y, int width, const Room *room)
{
    int top = y;
    for (size_t i = 0; i < room->team.count; i++) {
        const Member *member = &room->team.members[i];
        y += i != 0;
        if (screen != NULL) {
            int look = (COLOR_MEMBER + (int)i) | LOOK_BOLD;
            screen_text(screen, x, y, draw_dot(), look);
            int after = draw_fit(screen, x + 2, y, width - 2, member->name, look);
            draw_fit(screen, after + 2, y, x + width - after - 2, member->role, COLOR_SOFT);
        }
        y++;
        Buffer text = {0};
        view_player(&text, member);
        y += draw_words(screen, x + 2, y, width - 2, text.data, COLOR_TEXT);
        buffer_clear(&text);
        view_usage(&text, &room->team, &room->chat, i);
        y += draw_words(screen, x + 2, y, width - 2, text.data, COLOR_DIM);
        buffer_free(&text);
    }
    return y - top;
}

/* Draws what is inside of the popup and returns how many rows it has. */
static int draw_page(const Tui *tui, Screen *screen, int x, int y, int width)
{
    return tui->popup == POPUP_HELP ? draw_help(screen, x, y, width)
        : draw_who(screen, x, y, width, tui->room);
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
        hints[count++] = (KeyHint){"↑ ↓", T("捲動", "scroll"), -1};
    }
    hints[count++] = (KeyHint){"Esc", T("關閉", "close"), DO_CLOSE};
    draw_keys(screen, inside.x, box.y + box.height - 2, inside.x + inside.width, hints, count);
}

static void draw(Tui *tui)
{
    Screen *screen = &tui->screen;
    bool usable = tui->width >= LEAST_WIDTH && tui->height >= LEAST_HEIGHT;
    screen_clear(screen, tui->width, tui->height);
    if (!usable) {
        view_draw_text(screen, 0, 0, tui->width, T("視窗太小了，請拉大一點。",
                       "This window is too small. Please make it bigger."), COLOR_TEXT);
    } else if (tui->page == PAGE_START) {
        start_draw(&tui->start, screen, &tui->room->team, tui->room->folder,
                   tui->problem.size == 0 ? NULL : tui->problem.data);
    } else if (tui->page == PAGE_AGREE) {
        agree_draw(&tui->agree, screen, &tui->room->team, tui->room->folder);
    } else if (tui->popup == POPUP_TEAM) {
        start_draw(&tui->start, screen, &tui->ready[tui->start.which], tui->room->folder,
                   tui->problem.size == 0 ? NULL : tui->problem.data);
    } else {
        draw_chat(tui);
    }
    if (usable && tui->popup == POPUP_FORM) {
        form_draw(&tui->form, screen, tui->room->folder);
    } else if (usable && tui->popup == POPUP_ALLOW) {
        allow_draw(&tui->allow, screen, tui->room);
    } else if (usable && tui->popup != POPUP_NONE && tui->popup != POPUP_TEAM) {
        draw_open_popup(tui);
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
    menu_close(&tui->menu);     /* the names in it can change now */
}

/* Opens the table for a new character, which has sensible values already. */
static void open_new(Tui *tui, const Team *team, const char *name)
{
    Member member;
    if (team->count == MAX_MEMBERS) {
        buffer_format(&tui->hint, T("已經有 %d 個角色了，不能再加",
                                    "There are already %d characters, and no room for more"),
                      MAX_MEMBERS);
        return;
    }
    lineup_member(&member, team);
    if (*name != '\0') {
        free(member.name);
        member.name = copy_text(name);
    }
    form_free(&tui->form);
    form_open(&tui->form, FORM_NEW, team, 0, &member);
    member_free(&member);
    open_popup(tui, POPUP_FORM);
}

static void open_change(Tui *tui, size_t index)
{
    const Member *member = room_member(tui->room, index);
    if (member == NULL) {
        say_leaving(tui);
        return;
    }
    form_free(&tui->form);
    form_open(&tui->form, FORM_CHANGE, &tui->room->team, index, member);
    open_popup(tui, POPUP_FORM);
}

static void open_name(Tui *tui)
{
    form_free(&tui->form);
    form_open(&tui->form, FORM_ME, &tui->room->team, 0, NULL);
    open_popup(tui, POPUP_FORM);
}

/* The others get new numbers when somebody has left after the answer. */
static void member_left(Tui *tui, int index)
{
    if (tui->target == index) {
        tui->target = -1;
        tui->chosen = false;
    } else if (tui->target > index) {
        tui->target--;
    }
    if (tui->popup == POPUP_FORM) {
        form_left(&tui->form, (size_t)index);
    } else if (tui->popup == POPUP_ALLOW) {
        allow_open(&tui->allow, tui->room);
    }
}

/* Before the chat room, nothing is saved until the human begins. */
static void change_proposal(Tui *tui, Member *member)
{
    Team *team = &tui->room->team;
    member_free(&team->members[tui->form.index]);
    team->members[tui->form.index] = *member;
    *member = (Member){0};
}

/* The human does not want the proposed characters, but this one. */
static bool begin_alone(Tui *tui, Member *member)
{
    Team *team = &tui->room->team;
    Team alone = tui->nobody;
    alone.members[alone.count++] = *member;
    if (!setup_begin(tui->room->folder, &alone, &tui->form.problem)) {
        return false;
    }
    while (team->count != 0) {
        member_free(&team->members[--team->count]);
    }
    team->members[team->count++] = *member;
    *member = (Member){0};
    tui->done = tui->quit = true;
    return true;
}

static void finish_change(Tui *tui, Change change, const char *name)
{
    if (change == CHANGE_FAILED) {
        return;
    }
    if (change == CHANGE_AFTER_REPLY) {
        set_hint_about(tui, T("存好了，等%s說完這一次就會生效",
                              "Saved. It counts when %s has finished this answer"), name);
    }
    tui->popup = POPUP_NONE;
}

static void save_form(Tui *tui)
{
    Form *form = &tui->form;
    Room *room = tui->room;
    Member member;
    Change change = CHANGE_NOW;
    if (!form_finish(form, &member)) {
        return;
    }
    if (form->kind == FORM_ME) {
        change = room_rename_me(room, member.name, &form->problem) ? CHANGE_NOW : CHANGE_FAILED;
    } else if (tui->page == PAGE_START && form->kind == FORM_CHANGE) {
        change_proposal(tui, &member);
    } else if (tui->page == PAGE_START) {
        change = begin_alone(tui, &member) ? CHANGE_NOW : CHANGE_FAILED;
    } else if (form->kind == FORM_NEW) {
        change = room_add(room, &member, &form->problem) ? CHANGE_NOW : CHANGE_FAILED;
    } else {
        change = room_edit(room, form->index, &member, &form->problem);
    }
    finish_change(tui, change, form->member.name);
    member_free(&member);
}

static void remove_member(Tui *tui)
{
    Room *room = tui->room;
    Team *team = &room->team;
    size_t index = tui->form.index;
    Change change = CHANGE_NOW;
    if (tui->page == PAGE_CHAT) {
        change = room_remove(room, index, &tui->form.problem);
        tui->target = -1;
        tui->chosen = false;
    } else {
        member_free(&team->members[index]);
        team->count--;
        memmove(team->members + index, team->members + index + 1,
                (team->count - index) * sizeof(Member));
    }
    finish_change(tui, change, tui->form.member.name);
}

static void use_form(Tui *tui, FormChoice choice)
{
    if (choice == FORM_SAVE) {
        save_form(tui);
    } else if (choice == FORM_REMOVE) {
        remove_member(tui);
    } else if (choice == FORM_CANCEL) {
        tui->popup = POPUP_NONE;
    }
}

static void use_allow(Tui *tui, AllowChoice choice)
{
    Room *room = tui->room;
    if (choice == ALLOW_SAVE) {
        const char *name = room->speaker < 0 ? "" : room->team.members[room->speaker].name;
        finish_change(tui, room_allow(room, tui->allow.can, &tui->allow.problem), name);
    } else if (choice == ALLOW_CANCEL) {
        tui->popup = POPUP_NONE;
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
            set_hint_about(tui, T("複製了%s的回答。貼不出來的話，代表這個終端機不支援",
                                  "Copied %s's answer, if this terminal allows it"), message->name);
            return;
        }
    }
    set_hint(tui, T("還沒有可以複製的回答", "There is no answer to copy yet"));
}

/* Finds somebody by name. Otherwise it says so and returns -1. */
static int find_named(Tui *tui, const char *name)
{
    const Room *room = tui->room;
    for (size_t i = 0; i < room->team.count; i++) {
        const Member *member = room_member(room, i);
        if (member != NULL && strlen(member->name) == strlen(name)
            && text_same(member->name, name, strlen(name))) {
            return (int)i;
        }
    }
    set_hint(tui, T("這裡沒有叫這個名字的角色", "There is no character with this name"));
    return -1;
}

/* Opens the table for somebody, or without a name for the one who gets the next message. */
static bool change_member(Tui *tui, const char *name)
{
    size_t found[MAX_MEMBERS];
    if (*name != '\0') {
        int index = find_named(tui, name);
        if (index >= 0) {
            open_change(tui, (size_t)index);
        }
        return index >= 0;
    }
    find_receivers(tui, found);
    open_change(tui, found[0]);
    return true;
}

/* Without a name the table starts at the first line, which is for everybody. */
static bool change_rights(Tui *tui, const char *name)
{
    int index = *name == '\0' ? -1 : find_named(tui, name);
    if (*name != '\0' && index < 0) {
        return false;
    }
    allow_open(&tui->allow, tui->room);
    tui->allow.line = (size_t)(index + 1);
    open_popup(tui, POPUP_ALLOW);
    return true;
}

static void free_ready(Tui *tui)
{
    for (int i = 0; i < LINEUP_COUNT; i++) {
        team_free(&tui->ready[i]);
        tui->made[i] = false;
    }
}

static bool prepare_ready(Tui *tui, Lineup which)
{
    if (tui->made[which]) {
        return tui->ready[which].count != 0;
    }
    Team *team = &tui->ready[which];
    *team = (Team){
        .me = copy_text(tui->room->team.me),
        .max_turns = tui->room->team.max_turns,
        .timeout_minutes = tui->room->team.timeout_minutes
    };
    bool ok = lineup_make_ready(team, which);
    tui->made[which] = true;
    return ok;
}

static void close_team(Tui *tui)
{
    free_ready(tui);
    buffer_clear(&tui->problem);
    tui->popup = POPUP_NONE;
}

static int find_lineup(const char *name)
{
    bool saved = lang_english;
    size_t length = strlen(name);
    int found = -1;
    for (int en = 0; en < 2 && found < 0; en++) {
        lang_english = en != 0;
        for (int i = 0; i < LINEUP_COUNT; i++) {
            const char *label = lineup_name((Lineup)i);
            if (strlen(label) == length && text_same(label, name, length)) {
                found = i;
                break;
            }
        }
    }
    lang_english = saved;
    return found;
}

static bool open_team(Tui *tui, const char *name)
{
    if (tui->room->speaker >= 0) {
        set_hint(tui, T("還有人在回答，請先按 Esc 停止",
                        "Somebody is still answering. Press Esc first"));
        return true;
    }
    Lineup which = lineup_of(&tui->room->team);
    if (*name != '\0') {
        int found = find_lineup(name);
        if (found < 0) {
            set_hint(tui, T("沒有這一隊。打 /team 看看有哪些",
                            "There is no such team. Type /team to see them"));
            return false;
        }
        which = (Lineup)found;
    }
    free_ready(tui);
    buffer_clear(&tui->problem);
    if (!prepare_ready(tui, which)) {
        free_ready(tui);
        set_hint(tui, T("這台電腦找不到 AI，沒辦法配一隊",
                        "No AI was found on this computer, so there is no team to choose"));
        return true;
    }
    tui->start = (Start){.which = which, .switching = true, .button = 1};
    open_popup(tui, POPUP_TEAM);
    return true;
}

/* "rest" is what stands behind the command. Returns false when it does not work like this, and
   the human can correct it. */
static bool run_command(Tui *tui, const char *command, const char *rest)
{
    Room *room = tui->room;
    if (!menu_has(command)) {
        set_hint(tui, T("沒有這個指令。打 / 看全部，前面加空格會當成訊息送出",
                        "No such command. Type / to see all, or a space first to send it"));
        return false;
    }
    if (strcmp(command, "/add") == 0) {
        open_new(tui, &room->team, rest);
    } else if (strcmp(command, "/edit") == 0) {
        return change_member(tui, rest);
    } else if (strcmp(command, "/permission") == 0) {
        return change_rights(tui, rest);
    } else if (strcmp(command, "/team") == 0) {
        return open_team(tui, rest);
    } else if (strcmp(command, "/name") == 0) {
        open_name(tui);
        if (*rest != '\0') {
            editor_set(&tui->form.texts[LINE_NAME], rest);
        }
    } else if (*rest != '\0') {
        /* This could be a message that was meant for somebody, so do not do anything yet. */
        set_hint(tui, T("這個指令後面不能再加字", "This command takes no other words"));
        return false;
    } else if (strcmp(command, "/help") == 0) {
        open_popup(tui, POPUP_HELP);
    } else if (strcmp(command, "/who") == 0) {
        open_popup(tui, POPUP_WHO);
    } else if (strcmp(command, "/copy") == 0) {
        copy_answer(tui);
    } else if (strcmp(command, "/new") == 0) {
        if (room->speaker >= 0) {
            set_hint(tui, T("還有人在回答，請先按 Esc 停止",
                            "Somebody is still answering. Press Esc first"));
        } else if (room_restart(room)) {
            talk_restart(&tui->talk);
            side_free(&tui->side);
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
    }
    return true;
}

static bool starts_with_code(const char *text)
{
    Fence fence = {0};
    return text_fence(&fence, text, text + strcspn(text, "\n"));
}

/* Sends a message to the one whose name stands above the input. */
static void say(Tui *tui, const char *text)
{
    Room *room = tui->room;
    Buffer message = {0};
    size_t found[MAX_MEMBERS];
    if (room_mentions(room, text, found) == 0 && tui->target >= 0
        && (size_t)tui->target != room_listener(room)) {
        /* The room would choose somebody else. With a name in the message, everybody who reads
           it later also knows who was meant. A code block has to start on a line of its own. */
        buffer_format(&message, "@%s%s", room->team.members[tui->target].name,
                      starts_with_code(text) ? "\n" : " ");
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
    char *text = copy_text(buffer_string(&tui->editor.text));
    set_editor(tui, "");
    Buffer command = {0};
    Buffer rest = {0};
    if (menu_split(text, &command, &rest)) {
        if (!run_command(tui, command.data, buffer_string(&rest))) {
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
    buffer_free(&command);
    buffer_free(&rest);
    free(text);
}

/* Takes the line that was chosen in the menu. A command begins at once, unless it still needs
   a name. */
static void choose_item(Tui *tui)
{
    menu_complete(&tui->menu, &tui->editor);
    const char *text = buffer_string(&tui->editor.text);
    const char *who = menu_rest(text, "/edit");
    if (menu_is_command(text) && (who == NULL || *who != '\0')) {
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
    case KEY_BACKTAB:
        menu_move(menu, -1);
        return true;
    case KEY_DOWN:
        menu_move(menu, 1);
        return true;
    case KEY_TAB:
        menu_complete(menu, &tui->editor);
        return true;
    case KEY_ENTER:
        choose_item(tui);
        return true;
    case KEY_ESCAPE:
        /* Without the menu, a command that is not complete would only be in the way. */
        if (*buffer_string(&tui->editor.text) == '/') {
            editor_set(&tui->editor, "");
        }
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
    if (tui->editor.text.size != 0) {
        set_editor(tui, "");
    } else if (tui->interrupt != 0 && now - tui->interrupt < CONFIRM_MS) {
        tui->quit = true;
    } else {
        room_stop(tui->room);
        tui->interrupt = now;
        set_hint(tui, T("再按一次 Ctrl+C 就會離開", "Press Ctrl+C again to leave"));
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
        } else if (has_ideas(tui) && item < LINEUP_IDEAS) {
            set_editor(tui, idea(tui, item));
        }
        return;
    }
    switch (what) {
    case DO_ADD:
        open_new(tui, &tui->room->team, "");
        break;
    case DO_EDIT:
        change_member(tui, "");
        break;
    case DO_NAME:
        open_name(tui);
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

/* Shows another ready-made team. What the human changed in the last one stays for later. */
static void change_ready(Tui *tui)
{
    Team *team = &tui->room->team;
    Lineup next = tui->start.which;
    if (next == tui->shown) {
        return;
    }
    Team *other = &tui->ready[next];
    char *me = team->me;
    if (!tui->made[next]) {
        other->max_turns = team->max_turns;
        other->timeout_minutes = team->timeout_minutes;
        other->me = me;         /* so that nobody gets the name of the human */
        lineup_make_ready(other, next);
        tui->made[next] = true;
    }
    other->me = me;
    team->me = NULL;
    tui->ready[tui->shown] = *team;
    tui->made[tui->shown] = true;
    *team = *other;
    *other = (Team){0};
    tui->shown = next;
}

/* The human has chosen something on the first page. */
static void begin(Tui *tui, StartChoice choice)
{
    Room *room = tui->room;
    buffer_clear(&tui->problem);
    switch (choice) {
    case START_BEGIN:
        tui->done = tui->quit = setup_begin(room->folder, &room->team, &tui->problem);
        break;
    case START_TEAM:
        change_ready(tui);
        break;
    case START_CHANGE:
        open_change(tui, tui->start.member);
        break;
    case START_OWN:
        tui->nobody = room->team;
        tui->nobody.count = 0;
        open_new(tui, &tui->nobody, "");
        break;
    case START_LEAVE:
        tui->quit = true;
        break;
    default:
        break;
    }
}

static void page_key(Tui *tui, const Key *key, bool pasted)
{
    int what = key->kind == KEY_CLICK ? screen_touched(&tui->screen, key->x, key->y) : -1;
    if (key->kind == KEY_REDRAW) {
        screen_forget(&tui->screen);
    } else if (key->kind == KEY_INTERRUPT || key->kind == KEY_CLOSE) {
        tui->quit = true;
    } else if (pasted) {
        return;             /* only a key that was really pressed can start or agree */
    } else if (tui->page == PAGE_START) {
        begin(tui, what >= 0 ? start_click(&tui->start, what) : start_key(&tui->start, key));
    } else {
        AgreeChoice choice = what >= 0 ? agree_click(&tui->agree, what)
            : agree_key(&tui->agree, key);
        tui->quit = choice != AGREE_NOTHING;
        tui->done = choice == AGREE_YES;
    }
}

static void use_team(Tui *tui, const Key *key, int what, bool pasted)
{
    if (key->kind == KEY_INTERRUPT || key->kind == KEY_CLOSE) {
        close_team(tui);
        return;
    }
    if (pasted) {
        return;
    }
    StartChoice choice = key->kind == KEY_CLICK ? start_click(&tui->start, what)
        : start_key(&tui->start, key);
    if (choice == START_TEAM) {
        buffer_clear(&tui->problem);
        prepare_ready(tui, tui->start.which);
    } else if (choice == START_BEGIN) {
        buffer_clear(&tui->problem);
        if (room_change_team(tui->room, &tui->ready[tui->start.which], &tui->problem)) {
            close_team(tui);
            talk_restart(&tui->talk);
            side_free(&tui->side);
            tui->target = -1;
            tui->chosen = false;
            tui->idea = 0;
            tui->history = SIZE_MAX;
            free(tui->draft);
            tui->draft = NULL;
            set_hint(tui, T("換成新的隊伍了。之前的對話收在 .crossplay/old",
                            "This is the new team. The old conversation is in .crossplay/old"));
        }
    } else if (choice == START_LEAVE) {
        close_team(tui);
    }
}

/* Returns whether this key is for a table that is open. */
static bool table_key(Tui *tui, const Key *key, bool pasted)
{
    int what = key->kind == KEY_CLICK ? screen_touched(&tui->screen, key->x, key->y) : -1;
    if (tui->popup == POPUP_FORM) {
        use_form(tui, key->kind == KEY_CLICK ? form_click(&tui->form, what)
                 : form_key(&tui->form, key, pasted));
        return true;
    }
    if (tui->popup == POPUP_ALLOW) {
        use_allow(tui, key->kind == KEY_CLICK ? allow_click(&tui->allow, tui->room, what)
                  : pasted ? ALLOW_NOTHING : allow_key(&tui->allow, tui->room, key->kind));
        return true;
    }
    if (tui->popup == POPUP_TEAM) {
        use_team(tui, key, what, pasted);
        return true;
    }
    return false;
}

static int input_width(const Tui *tui)
{
    return layout_of(tui).width - 2;
}

/* There is no menu while text is being pasted, and the next Enter sends the message. */
static void set_pasting(Tui *tui, bool pasting)
{
    tui->pasting = pasting;
    menu_update(&tui->menu, tui->room, &tui->editor);
    menu_close(&tui->menu);
}

static void handle_key(Tui *tui, const Key *key, bool more)
{
    if (key->kind == KEY_NONE) {
        return;
    }
    tui->dirty = true;
    buffer_clear(&tui->hint);
    if (key->kind == KEY_PASTE || key->kind == KEY_PASTE_END) {
        set_pasting(tui, key->kind == KEY_PASTE);
        return;
    }
    if (key->kind == KEY_REDRAW) {
        screen_forget(&tui->screen);
        return;
    }
    /* Some terminals do not say that text is pasted, but then it arrives in one piece. Only
       these two keys can be a part of it. */
    bool pasted = (tui->pasting || more) && (key->kind == KEY_ENTER || key->kind == KEY_TAB);
    bool after_enter = tui->pasted_enter;
    tui->pasted_enter = pasted && key->kind == KEY_ENTER;
    /* Somebody who is fast with Tab does not paste. */
    bool no_press = pasted && (tui->pasting || key->kind == KEY_ENTER);
    if (table_key(tui, key, no_press)) {
        return;
    }
    if (tui->page != PAGE_CHAT) {
        page_key(tui, key, no_press);
        return;
    }
    int what = key->kind == KEY_CLICK ? screen_touched(&tui->screen, key->x, key->y) : -1;
    if (tui->popup != POPUP_NONE) {
        popup_key(tui, key, what);
        return;
    }
    if (!pasted && menu_key(tui, key->kind)) {
        menu_update(&tui->menu, tui->room, &tui->editor);
        keep_receiver(tui);
        return;
    }
    switch (key->kind) {
    case KEY_TEXT:
        editor_insert(&tui->editor, key->text, key->length);
        break;
    case KEY_NEW_LINE:
        /* Text from Windows has two characters at the end of a line. One is enough. */
        if (!after_enter) {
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
        } else {
            choose_next(tui, true);
        }
        break;
    case KEY_BACKTAB:
        choose_next(tui, false);
        break;
    case KEY_ESCAPE:
        room_stop(tui->room);
        break;
    case KEY_INTERRUPT:
        interrupt(tui);
        break;
    case KEY_CLOSE:
        if (tui->editor.text.size == 0) {
            tui->quit = true;
        } else {
            editor_key(&tui->editor, KEY_DELETE, input_width(tui));
        }
        break;
    case KEY_HELP:
        open_popup(tui, POPUP_HELP);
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
        if (has_ideas(tui)) {
            tui->idea = (tui->idea + (key->kind == KEY_UP ? LINEUP_IDEAS - 1 : 1)) % LINEUP_IDEAS;
        } else if (!editor_key(&tui->editor, key->kind, input_width(tui))) {
            browse_history(tui, key->kind == KEY_UP);
        }
        break;
    default:
        editor_key(&tui->editor, key->kind, input_width(tui));
        break;
    }
    keep_receiver(tui);
    if (!tui->pasting) {
        menu_update(&tui->menu, tui->room, &tui->editor);
    }
}

/* Waits for keys, without an end when "wait" is negative. Returns false when the terminal is
   gone. */
static bool handle_input(Tui *tui, int wait)
{
    /* A single Esc is only known after a moment without more bytes. */
    int count = terminal_read(tui->bytes + tui->count, sizeof(tui->bytes) - tui->count,
                              tui->count != 0 && wait != 0 ? 40 : wait);
    if (count < 0) {
        return false;
    }
    if (count > 0) {
        tui->received = process_now_ms();
    }
    bool last = count == 0 && (wait != 0 || process_now_ms() - tui->received >= 40);
    tui->count += (size_t)count;
    size_t used = 0;
    while (used < tui->count && !tui->quit) {
        Key key;
        size_t length = key_read(tui->bytes + used, tui->count - used, last, &key);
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

static bool is_open;            /* the terminal belongs to the window */

static bool open_window(Tui *tui)
{
    tui->history = SIZE_MAX;
    tui->target = -1;
    if (!is_open && !terminal_start()) {
        return false;
    }
    is_open = true;
    screen_start(&tui->screen, terminal_palette());
    check_size(tui);
    tui->dirty = true;
    return true;
}

void tui_close(void)
{
    if (is_open) {
        terminal_stop();
        is_open = false;
    }
}

static void free_window(Tui *tui)
{
    screen_free(&tui->screen);
    side_free(&tui->side);
    talk_free(&tui->talk);
    menu_free(&tui->menu);
    editor_free(&tui->editor);
    form_free(&tui->form);
    allow_free(&tui->allow);
    free_ready(tui);
    buffer_free(&tui->problem);
    buffer_free(&tui->hint);
    free(tui->draft);
}

static void run_window(Tui *tui, bool (*interrupted)(void))
{
    Room *room = tui->room;
    bool active = false;
    bool saved = true;
    while (!tui->quit && !interrupted()) {
        int speaker = room->speaker;
        size_t count = room->team.count;
        if (room_step(room)) {
            tui->dirty = true;
            if (room->team.count < count) {
                member_left(tui, speaker);
            }
            if (tui->menu.count != 0) {
                menu_update(&tui->menu, room, &tui->editor);    /* it does not own the names */
            }
        }
        uint64_t now = process_now_ms();
        if (active && !room_active(room) && now - tui->said >= BELL_MS) {
            terminal_write(TO_OUTPUT, "\a", 1);
        }
        active = room_active(room);
        if (saved && !room->chat.saved && tui->page == PAGE_CHAT) {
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
        if (!handle_input(tui, watch_busy(&room->watch) ? 0 : active ? 40 : -1)) {
            break;
        }
    }
}

static TuiResult run_page(Tui *tui, bool (*interrupted)(void))
{
    if (!open_window(tui)) {
        return TUI_UNUSABLE;
    }
    run_window(tui, interrupted);
    free_window(tui);
    return tui->done ? TUI_DONE : TUI_CANCELED;
}

TuiResult tui_agree(const char *folder, const Team *team, bool (*interrupted)(void))
{
    Room room = {.folder = copy_text(folder), .team = *team, .speaker = -1};
    Tui tui = {.page = PAGE_AGREE, .room = &room};
    TuiResult result = run_page(&tui, interrupted);
    free(room.folder);
    return result;
}

TuiResult tui_start(const char *folder, Team *team, bool (*interrupted)(void))
{
    if (team->me == NULL) {
        team->me = lineup_me();
    }
    lineup_make(team);      /* when that is not possible, the first page says why */
    Room room = {.folder = copy_text(folder), .team = *team, .speaker = -1};
    Tui tui = {.page = PAGE_START, .room = &room};
    TuiResult result = run_page(&tui, interrupted);
    *team = room.team;      /* the human may have changed it */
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
    for (int i = 0; room->speaker >= 0 && i < 150;) {
        room_step(room);
        if (!watch_busy(&room->watch)) {
            process_sleep(20);
            i++;
        }
    }
    free_window(&tui);
    return TUI_DONE;
}
