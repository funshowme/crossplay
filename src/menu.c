#include "menu.h"
#include "draw.h"
#include "lang.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static const struct {
    const char *name;
    const char *chinese;
    const char *english;
} commands[] = {
    {"/add", "加一個角色", "Add a character"},
    {"/edit", "改角色的設定，或讓角色離開", "Change or remove a character"},
    {"/permission", "調整每個角色能做什麼", "Choose what everybody may do"},
    {"/team", "換成另一隊", "Change to another team"},
    {"/who", "看誰在這裡，用了多少 token", "See who is here and the tokens used"},
    {"/new", "收起對話，重新開始", "Put this chat away and start again"},
    {"/copy", "複製上一則回答", "Copy the last answer"},
    {"/stop", "請正在回答的人停下來", "Stop whoever is answering"},
    {"/name", "改大家怎麼叫你", "Change what everybody calls you"},
    {"/help", "看按鍵和指令的說明", "See all the keys and commands"},
    {"/quit", "離開，對話會留著", "Leave. The chat stays"}
};
enum { COMMAND_COUNT = sizeof(commands) / sizeof(*commands) };

void menu_free(Menu *menu)
{
    free(menu->typed);
    *menu = (Menu){0};
}

/* Returns how many bytes of white space text starts with. Chinese has a wide space, too. */
static size_t space_length(const char *text)
{
    const char *p = text;
    for (;;) {
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            p++;
        } else if (strncmp(p, "　", strlen("　")) == 0) {
            p += strlen("　");
        } else {
            return (size_t)(p - text);
        }
    }
}

/* Returns the length of the command that text starts with, or 0. */
static size_t command_length(const char *text)
{
    static const char letters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    if (*text != '/') {
        return 0;
    }
    size_t length = 1 + strspn(text + 1, letters);
    /* Chinese needs no space after the command. */
    bool ends = text[length] == '\0' || space_length(text + length) != 0
        || (length > 1 && (unsigned char)text[length] >= 0x80);
    return ends ? length : 0;
}

bool menu_is_command(const char *text)
{
    return command_length(text) != 0;
}

bool menu_split(const char *text, Buffer *command, Buffer *rest)
{
    size_t length = command_length(text);
    for (size_t i = 0; i < length; i++) {
        char letter = text[i] >= 'A' && text[i] <= 'Z' ? (char)(text[i] + ('a' - 'A')) : text[i];
        buffer_add(command, &letter, 1);
    }
    bool space = false;
    for (const char *p = text + length; length != 0 && *p != '\0';) {
        size_t spaces = space_length(p);
        if (spaces != 0) {
            space = rest->size != 0;
            p += spaces;
            continue;
        }
        int bytes = text_glyph(p).bytes;
        buffer_text(rest, space ? " " : "");
        buffer_add(rest, p, (size_t)bytes);
        space = false;
        p += bytes;
    }
    return length != 0;
}

bool menu_has(const char *command)
{
    for (size_t i = 0; i < COMMAND_COUNT; i++) {
        if (strcmp(command, commands[i].name) == 0) {
            return true;
        }
    }
    return false;
}

const char *menu_rest(const char *text, const char *command)
{
    size_t length = strlen(command);
    if (command_length(text) != length || !text_same(text, command, length)
        || text[length] == '\0' || strchr(text, '\n') != NULL) {
        return NULL;
    }
    return text + length + space_length(text + length);
}

static bool starts_with(const char *text, const char *start)
{
    return text_same(text, start, strlen(start));
}

static void add_item(Menu *menu, const char *name, const char *about)
{
    if (menu->count < MAX_ITEMS) {
        menu->items[menu->count++] = (Item){name, about, -1, NULL};
    }
}

/* Somebody who is leaving is not there. A new name already counts for "saved", but everybody
   uses the old one until the speaker has finished. */
static void add_members(Menu *menu, const Room *room, const char *typed, bool saved)
{
    for (size_t i = 0; i < room->team.count; i++) {
        const Member *member = room_member(room, i);
        if (member == NULL) {
            continue;
        }
        member = saved ? member : &room->team.members[i];
        /* "@co" finds the member played by Codex, which is easier to type than Chinese. */
        if (menu->count < MAX_ITEMS
            && (starts_with(member->name, typed) || starts_with(member->ai->id, typed)
                || starts_with(member->ai->name, typed))) {
            menu->items[menu->count++] = (Item){member->name, member->role, (int)i, member->ai};
        }
    }
}

static void find_items(Menu *menu, const Room *room, const char *text, size_t caret)
{
    menu->count = 0;
    menu->to = caret;
    /* A command is the whole message, and nothing comes after the caret. */
    if (*text == '/' && text[caret] == '\0') {
        const char *name = menu_rest(text, "/edit");
        name = name == NULL ? menu_rest(text, "/permission") : name;
        menu->from = 0;
        if (name != NULL) {
            menu->from = (size_t)(name - text);
            add_members(menu, room, name, true);
        } else {
            for (size_t i = 0; i < COMMAND_COUNT; i++) {
                if (starts_with(commands[i].name, text)) {
                    add_item(menu, commands[i].name, T(commands[i].chinese, commands[i].english));
                }
            }
        }
        return;
    }
    /* Look for the @ that the caret is still behind. */
    size_t start = caret;
    while (start > 0 && strchr(" \n", text[start - 1]) == NULL && text[start - 1] != '@'
           && !(start >= 3 && strncmp(text + start - 3, "＠", 3) == 0)) {
        start--;
    }
    if (start == 0 || strchr(" \n", text[start - 1]) != NULL) {
        return;
    }
    menu->from = start - (text[start - 1] == '@' ? 1 : 3);
    char before = menu->from == 0 ? ' ' : text[menu->from - 1];
    if (text_is_letter(before) || before == '.') {
        return;                 /* an e-mail address */
    }
    char *typed = copy_bytes(text + start, caret - start);
    add_members(menu, room, typed, false);
    if (room->team.count > 1 && (starts_with("大家", typed) || starts_with("all", typed)
                                 || starts_with("everyone", typed))) {
        add_item(menu, T("大家", "everyone"), T("每一位都回答", "All of them answer"));
    }
    /* With the whole name there is nothing left to choose. */
    if (menu->count == 1 && strcmp(menu->items[0].name, typed) == 0) {
        menu->count = 0;
    }
    free(typed);
}

void menu_update(Menu *menu, const Room *room, const Editor *editor)
{
    char *typed = copy_bytes(buffer_string(&editor->text), editor->caret);
    if (menu->typed == NULL || strcmp(menu->typed, typed) != 0) {
        menu->picked = 0;
        menu->closed = false;
    }
    free(menu->typed);
    menu->typed = typed;
    find_items(menu, room, buffer_string(&editor->text), editor->caret);
    if (menu->closed) {
        menu->count = 0;
    }
    menu->picked = menu->picked < menu->count ? menu->picked : 0;
}

void menu_move(Menu *menu, int lines)
{
    if (menu->count != 0) {
        size_t down = lines > 0 ? 1 : menu->count - 1;
        menu->picked = (menu->picked + down) % menu->count;
    }
}

void menu_close(Menu *menu)
{
    menu->closed = true;
    menu->count = 0;
}

void menu_complete(Menu *menu, Editor *editor)
{
    const Item *item = &menu->items[menu->picked];
    const char *text = buffer_string(&editor->text);
    Buffer filled = {0};
    if (*text == '/' && menu->from == 0) {
        buffer_text(&filled, item->name);
        /* This command needs to know who. */
        buffer_text(&filled, strcmp(item->name, "/edit") == 0 ? " " : "");
    } else if (*text == '/') {
        buffer_text(&filled, item->name);
    } else {
        buffer_format(&filled, "@%s ", item->name);
    }
    editor_replace(editor, menu->from, menu->to, filled.data);
    buffer_free(&filled);
}

void menu_draw(const Menu *menu, Screen *screen, int x, int top, int bottom, int width)
{
    if (menu->count == 0) {
        return;
    }
    int names = 0;
    int abouts = 0;
    for (size_t i = 0; i < menu->count; i++) {
        const Item *item = &menu->items[i];
        int name = text_width(item->name, strlen(item->name)) + (item->member >= 0 ? 2 : 0);
        int about = text_width(item->about, strlen(item->about));
        if (item->ai != NULL) {
            const char *ai = ai_name(item->ai);
            about += text_width(" · ", strlen(" · ")) + text_width(ai, strlen(ai));
        }
        names = name > names ? name : names;
        abouts = about > abouts ? about : abouts;
    }
    int wanted = names + abouts + 8;
    wanted = wanted < 44 ? 44 : wanted;
    int rows = (int)menu->count < bottom - top - 2 ? (int)menu->count : bottom - top - 2;
    if (rows < 1) {
        return;
    }
    /* When there is not enough room, the chosen line stays visible. */
    int first = (int)menu->picked < rows ? 0 : (int)menu->picked - rows + 1;
    Area box = {x, bottom - rows - 2, wanted < width ? wanted : width, rows + 2};
    screen_fill(screen, box, COLOR_SIDE);
    screen_box(screen, box, COLOR_LINE);
    screen_zone(screen, box, -1);       /* not for what is behind it */
    for (int i = 0; i < rows; i++) {
        const Item *item = &menu->items[first + i];
        bool picked = first + i == (int)menu->picked;
        int y = box.y + 1 + i;
        Area line = {box.x + 1, y, box.width - 2, 1};
        int left = box.x + 2;
        int end = box.x + box.width - 2;
        if (picked) {
            screen_fill(screen, line, COLOR_PICKED);
        }
        if (item->member >= 0) {
            int look = COLOR_MEMBER + item->member;
            screen_text(screen, left, y, draw_dot(), look | LOOK_BOLD);
            draw_fit(screen, left + 2, y, end - left - 2, item->name, look | LOOK_BOLD);
        } else {
            draw_fit(screen, left, y, end - left, item->name,
                     picked ? COLOR_ACCENT | LOOK_BOLD : COLOR_TEXT);
        }
        int column = left + names + 2;
        Buffer about = {0};
        buffer_text(&about, item->about);
        if (item->ai != NULL) {
            buffer_format(&about, " · %s", ai_name(item->ai));
        }
        draw_fit(screen, column, y, end - column, about.data, picked ? COLOR_TEXT : COLOR_DIM);
        buffer_free(&about);
        screen_zone(screen, line, DO_ITEM + first + i);
    }
}
