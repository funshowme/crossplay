#include "side.h"
#include "draw.h"
#include "lang.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

enum {
    HEAD_ROWS = 6,      /* above the first member */
    FOOT_ROWS = 3       /* below everything */
};

static void forget_files(Side *side)
{
    for (size_t i = 0; i < side->count; i++) {
        free(side->files[i].path);
        free(side->files[i].who);
    }
    side->count = 0;
    side->messages = 0;
    side->live = 0;
}

void side_free(Side *side)
{
    forget_files(side);
    free(side->files);
    *side = (Side){0};
}

static void add_file(Side *side, const char *path, const char *who)
{
    for (size_t i = 0; i < side->count; i++) {
        Changed *file = &side->files[i];
        if (strcmp(file->path, path) == 0) {
            free(file->who);
            file->who = copy_text(who);
            return;
        }
    }
    side->files = must_realloc(side->files, (side->count + 1) * sizeof(*side->files));
    side->files[side->count++] = (Changed){copy_text(path), copy_text(who)};
}

/* Looks only at what is new since the last time. */
static void find_files(Side *side, const Room *room)
{
    const Chat *chat = &room->chat;
    if (side->messages > chat->count) {
        forget_files(side);
    }
    for (; side->messages < chat->count; side->messages++) {
        const Message *message = &chat->messages[side->messages];
        const char *who = message->name != NULL ? message->name : message->about;
        for (size_t i = 0; i < message->changed.count; i++) {
            add_file(side, message->changed.items[i], who == NULL ? "" : who);
        }
    }
    const List *changed = &room->turn.reply.changed;
    if (room->speaker < 0 || room->speaker != side->speaker || side->live > changed->count) {
        side->live = 0;
    }
    side->speaker = room->speaker;
    for (; room->speaker >= 0 && side->live < changed->count; side->live++) {
        add_file(side, changed->items[side->live], room->team.members[room->speaker].name);
    }
}

/* The place in the queue, counted from 1, or 0. */
static unsigned place_in_queue(const Room *room, size_t member)
{
    for (size_t i = 0; i < room->waiting; i++) {
        if (room->queue[i] == member) {
            return (unsigned)i + 1;
        }
    }
    return 0;
}

static const char *short_trouble(Failure failure)
{
    switch (failure) {
    case FAIL_MISSING:
        return T(" 還沒有安裝", ": not installed");
    case FAIL_LOGIN:
        return T(" 還沒有登入", ": not signed in");
    case FAIL_QUOTA:
        return T(" 用量到上限了", ": at its limit");
    case FAIL_MODEL:
        return T(" 不能用這個模型", ": wrong model");
    case FAIL_TIMEOUT:
        return T(" 太久沒有回答", ": took too long");
    default:
        return T(" 沒辦法回答", ": no answer");
    }
}

static bool in_trouble(const Room *room, size_t member)
{
    return (int)member != room->speaker
        && (room->on_backup[member] || room->trouble[member].failure != FAIL_NONE);
}

/* One line about what a member is doing. Returns its color. */
static int add_note(Buffer *out, const Room *room, size_t index)
{
    const Member *member = &room->team.members[index];
    unsigned place = place_in_queue(room, index);
    if ((int)index == room->speaker) {
        const Buffer *status = &room->turn.reply.status;
        buffer_text(out, status->size == 0 ? T("正在想…", "thinking…") : status->data);
        return COLOR_WARN;
    }
    if (place != 0) {
        buffer_format(out, T("排隊中，第 %u 個", "waiting, number %u"), place);
        return COLOR_SOFT;
    }
    if (room->on_backup[index] && member->backup != NULL) {
        buffer_format(out, T("改由 %s 代打", "played by %s"), ai_name(member->backup));
        return COLOR_WARN;
    }
    const Trouble *trouble = &room->trouble[index];
    if (trouble->failure != FAIL_NONE) {
        buffer_format(out, "%s%s", ai_name(trouble->ai), short_trouble(trouble->failure));
        return COLOR_WARN;
    }
    unsigned said = 0;
    for (size_t i = 0; i < room->chat.count; i++) {
        const Message *message = &room->chat.messages[i];
        said += message->ai != NULL && strcmp(message->name, member->name) == 0;
    }
    buffer_text(out, ai_name(member->ai));
    if (said != 0) {
        buffer_format(out, said == 1 ? T(" · 說了 %u 次", " · %u answer")
                      : T(" · 說了 %u 次", " · %u answers"), said);
    }
    return COLOR_DIM;
}

static const char *sign_of(const Room *room, size_t member, unsigned step)
{
    return (int)member == room->speaker ? draw_busy(step)
        : in_trouble(room, member) ? "!" : draw_dot();
}

/* How many rows every member gets: with an empty one in between when there is enough room. */
static int rows_each(const Room *room, int height)
{
    int left = height - HEAD_ROWS - FOOT_ROWS - 1;      /* one is for the new character */
    int count = (int)room->team.count;
    return left >= count * 3 ? 3 : left >= count * 2 ? 2 : 1;
}

bool side_fits(const Room *room, int height)
{
    return height >= HEAD_ROWS + FOOT_ROWS + 1 + (int)room->team.count;
}

static void draw_member(Screen *screen, Area area, const Room *room, size_t index, bool chosen,
                        unsigned step)
{
    const Member *member = &room->team.members[index];
    int look = COLOR_MEMBER + (int)index;
    int end = area.x + area.width - 2;
    bool busy = (int)index == room->speaker;
    Buffer note = {0};
    Buffer right = {0};
    int note_look = add_note(&note, room, index);
    if (chosen) {
        screen_fill(screen, area, COLOR_PICKED);
    }
    if (busy) {
        draw_duration(&right, process_now_ms() - room->turn.started);
    } else {
        /* The name comes first. The job gets what is left, but always enough to recognize it. */
        int left = end - area.x - 6 - text_width(member->name, strlen(member->name));
        text_fit(&right, area.height > 1 ? member->role : note.data, left < 10 ? 10 : left);
    }
    screen_text(screen, area.x + 2, area.y, sign_of(room, index, step), look | LOOK_BOLD);
    screen_right(screen, end, area.y, right.data,
                 busy ? COLOR_WARN : area.height > 1 ? COLOR_SOFT : note_look);
    draw_fit(screen, area.x + 4, area.y, end - area.x - 5 - text_width(right.data, right.size),
             member->name, look | LOOK_BOLD);
    if (area.height > 1) {
        draw_fit(screen, area.x + 4, area.y + 1, end - area.x - 4, note.data, note_look);
    }
    screen_zone(screen, area, DO_MEMBER + (int)index);
    buffer_free(&note);
    buffer_free(&right);
}

static void draw_files(const Side *side, Screen *screen, Area area, const Room *room)
{
    if (side->count == 0 || area.height < 3) {
        return;
    }
    int y = area.y;
    int end = area.x + area.width - 2;
    size_t room_for = (size_t)area.height - 2;
    size_t first = side->count > room_for ? side->count - room_for : 0;
    screen_text(screen, area.x + 2, y, T("改過的檔案", "Changed files"), COLOR_SOFT | LOOK_BOLD);
    y += 2;
    if (first != 0) {
        /* The newest ones are at the end, so what is missing is the start. */
        Buffer more = {0};
        first++;
        buffer_format(&more, T("前面還有 %u 個", "%u more before these"), (unsigned)first);
        draw_fit(screen, area.x + 2, y++, end - area.x - 2, more.data, COLOR_DIM);
        buffer_free(&more);
    }
    for (size_t i = first; i < side->count; i++, y++) {
        int index = room_find(room, side->files[i].who);
        Buffer who = {0};
        Buffer path = {0};
        text_fit(&who, side->files[i].who, 10);
        screen_right(screen, end, y, buffer_string(&who),
                     index < 0 ? COLOR_SOFT : COLOR_MEMBER + index);
        draw_path(&path, side->files[i].path,
                  end - area.x - 3 - text_width(buffer_string(&who), who.size));
        screen_text(screen, area.x + 2, y, buffer_string(&path), COLOR_TEXT);
        buffer_free(&who);
        buffer_free(&path);
    }
}

/* The ways to a new character, and to the settings of the one who gets the message. */
static void draw_links(Screen *screen, int x, int y, int end, const Room *room,
                       const bool chosen[MAX_MEMBERS])
{
    if (room->team.count < MAX_MEMBERS) {
        int after = screen_text(screen, x, y, T("＋ 新角色", "+ New character"), COLOR_ACCENT);
        screen_zone(screen, (Area){x - 2, y, after - x + 2, 1}, DO_ADD);
        x = after + 2;
    }
    size_t index = 0;
    while (index + 1 < room->team.count && !chosen[index]) {
        index++;
    }
    Buffer text = {0};
    Buffer spaced = {0};
    Buffer label = {0};
    buffer_format(&text, T("改%s", "Edit %s"), room->team.members[index].name);
    text_space(&spaced, text.data);
    text_fit(&label, spaced.data, end - x);
    int width = text_width(label.data, label.size);
    screen_right(screen, end, y, label.data, COLOR_DIM);
    screen_zone(screen, (Area){end - width, y, width, 1}, DO_EDIT);
    buffer_free(&text);
    buffer_free(&spaced);
    buffer_free(&label);
}

void side_draw(Side *side, Screen *screen, Area area, const Room *room,
               const bool chosen[MAX_MEMBERS], unsigned step)
{
    int x = area.x + 2;
    int inside = area.width - 4;
    int bottom = area.y + area.height;
    screen_fill(screen, area, COLOR_SIDE);
    if (screen->colors == COLORS_NONE) {
        for (int y = area.y; y < bottom; y++) {
            screen_text(screen, area.x + area.width - 1, y, draw_bar(), COLOR_LINE);
        }
        area.width--;
    }
    Buffer path = {0};
    draw_path(&path, room->folder, inside);
    screen_text(screen, x, area.y + 1, "Crossplay", COLOR_TEXT | LOOK_BOLD);
    screen_text(screen, x, area.y + 2, buffer_string(&path), COLOR_DIM);
    screen_text(screen, x, area.y + 4, T("角色", "Characters"), COLOR_SOFT | LOOK_BOLD);
    buffer_free(&path);

    int y = area.y + HEAD_ROWS;
    int rows = rows_each(room, area.height);
    for (size_t i = 0; i < room->team.count; i++) {
        draw_member(screen, (Area){area.x, y, area.width, rows == 1 ? 1 : 2}, room, i, chosen[i],
                    step);
        y += rows;
    }
    draw_links(screen, x, y, x + inside, room, chosen);
    y += rows;
    find_files(side, room);
    draw_files(side, screen, (Area){area.x, y, area.width, bottom - FOOT_ROWS - y}, room);

    Buffer me = {0};
    const char *help = T("F1 說明", "F1 Help");
    int help_width = text_width(help, strlen(help));
    buffer_format(&me, T("你是 %s", "You are %s"), room->team.me);
    int end = draw_fit(screen, x, bottom - 2, inside - help_width - 2, me.data, COLOR_DIM);
    screen_zone(screen, (Area){x, bottom - 2, end - x, 1}, DO_NAME);
    screen_right(screen, x + inside, bottom - 2, help, COLOR_DIM);
    screen_zone(screen, (Area){x + inside - help_width, bottom - 2, help_width, 1}, DO_HELP);
    buffer_free(&me);
}

/* Adds what the line says about one member, for example " ● 小艾 ". */
static void add_short(Buffer *out, const Room *room, size_t index, unsigned step)
{
    buffer_format(out, " %s %s ", sign_of(room, index, step), room->team.members[index].name);
}

static void add_short_note(Buffer *out, const Room *room, size_t index)
{
    unsigned place = place_in_queue(room, index);
    if ((int)index == room->speaker) {
        draw_duration(out, process_now_ms() - room->turn.started);
        buffer_text(out, " ");
    } else if (place != 0) {
        buffer_format(out, T("排第 %u ", "no. %u "), place);
    }
}

void side_draw_line(Screen *screen, Area area, const Room *room,
                    const bool chosen[MAX_MEMBERS], unsigned step)
{
    const Team *team = &room->team;
    const char *add = T("＋ 新角色", "+ New character");
    int add_width = text_width(add, strlen(add));
    int end = area.x + area.width - 1;
    screen_fill(screen, area, COLOR_SIDE);
    if (team->count < MAX_MEMBERS) {
        screen_right(screen, end - 1, area.y, add, COLOR_ACCENT);
        screen_zone(screen, (Area){end - 1 - add_width, area.y, add_width, 1}, DO_ADD);
        end -= add_width + 2;
    }
    int widths[MAX_MEMBERS];
    Buffer names[MAX_MEMBERS] = {{0}};
    Buffer notes[MAX_MEMBERS] = {{0}};
    size_t last = 0;            /* the one who has to be visible */
    for (size_t i = 0; i < team->count; i++) {
        add_short(&names[i], room, i, step);
        add_short_note(&notes[i], room, i);
        widths[i] = text_width(names[i].data, names[i].size)
            + text_width(buffer_string(&notes[i]), notes[i].size) + 1;
        last = chosen[i] ? i : last;
    }
    /* When not everybody fits, the ones at the start are left out first. */
    size_t first = 0;
    int used = 0;
    for (size_t i = 0; i <= last; i++) {
        used += widths[i];
    }
    int more = last + 1 < team->count ? 2 : 0;      /* columns for "…" */
    while (first < last && area.x + 1 + used + more > end) {
        used -= widths[first++];
    }
    int x = area.x + 1;
    for (size_t i = first; i < team->count && x < end; i++) {
        int look = COLOR_MEMBER + (int)i;
        int width = widths[i] - 1 < end - x ? widths[i] - 1 : end - x;
        Area place = {x, area.y, width, 1};
        more = i + 1 < team->count ? 2 : 0;
        if (i > last && x + widths[i] - 1 + more > end) {
            screen_text(screen, x, area.y, "…", COLOR_DIM);     /* there are more */
            break;
        }
        Area before = screen_clip(screen, place);
        if (chosen[i]) {
            screen_fill(screen, place, COLOR_PICKED);
        }
        int after = screen_text(screen, x, area.y, names[i].data, look | LOOK_BOLD);
        screen_text(screen, after, area.y, buffer_string(&notes[i]),
                    (int)i == room->speaker ? COLOR_WARN : COLOR_SOFT);
        screen_zone(screen, place, DO_MEMBER + (int)i);
        screen_clip(screen, before);
        x += widths[i];
    }
    for (size_t i = 0; i < team->count; i++) {
        buffer_free(&names[i]);
        buffer_free(&notes[i]);
    }
}
