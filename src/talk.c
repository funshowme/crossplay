#include "talk.h"
#include "draw.h"
#include "lang.h"
#include "text.h"
#include "view.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

void talk_free(Talk *talk)
{
    free(talk->rows);
    *talk = (Talk){0};
}

void talk_restart(Talk *talk)
{
    talk->count = 0;
    talk_end(talk);
}

/* The time of day is enough for today. */
static void add_time(Buffer *out, const char *when)
{
    char today[16] = "";
    time_t now = time(NULL);
    const struct tm *local = localtime(&now);
    if (local != NULL) {
        strftime(today, sizeof(today), "%Y-%m-%d", local);
    }
    /* 2026-12-24 22:30:05 */
    if (when == NULL || strlen(when) != 19) {
        return;
    }
    if (strncmp(when, today, 10) != 0) {
        buffer_format(out, "%.2s/%.2s ", when + 5, when + 8);
    }
    buffer_add(out, when + 11, 5);
}

/* The line above the words: who it is, what they do, and something short at the right end. */
static void draw_head(Screen *screen, Area area, int y, const char *name, int name_look,
                      const char *role, int role_look, const char *end, int end_look)
{
    int stop = area.x + area.width;
    screen_right(screen, stop, y, end, end_look);
    stop -= text_width(end, strlen(end)) + 2;
    int x = area.x + 2;
    x = draw_fit(screen, x, y, stop - x, name, name_look) + 2;
    if (stop - x >= 4) {
        draw_fit(screen, x, y, stop - x, role, role_look);
    }
}

static int draw_notice(Screen *screen, Area area, int y, const Message *message)
{
    /* What is about one member went wrong or was stopped. The rest is only good to know. */
    int look = message->about != NULL ? COLOR_WARN : COLOR_DIM;
    int sign = text_width("※ ", strlen("※ "));
    if (screen != NULL) {
        screen_text(screen, area.x, y, "※", look);
    }
    int rows = view_draw_text(screen, area.x + sign, y, area.width - sign, message->text, look);
    return rows + view_draw_work(screen, area.x + sign, y + rows, area.width - sign, NULL,
                                 message);
}

/* Draws one message and returns how many rows it takes. Without a screen it only counts. */
static int draw_message(Screen *screen, Area area, int y, const Room *room, const Message *message)
{
    if (message->name == NULL) {
        return draw_notice(screen, area, y, message);
    }
    const Team *team = &room->team;
    bool human = message->ai == NULL;
    Area inside = {area.x + 2, y + 1, area.width - 4, 0};
    if (screen != NULL) {
        Buffer when = {0};
        add_time(&when, message->time);
        int index = human ? -1 : room_find(room, message->name);
        const Ai *ai = human ? NULL : ai_find(message->ai);
        Buffer role = {0};
        int look = index >= 0 ? COLOR_MEMBER + index : COLOR_SOFT;
        if (human) {
            int rows = 1 + view_draw_words(NULL, 0, 0, inside.width, team, message->text);
            screen_fill(screen, (Area){area.x - 1, y, area.width + 2, rows}, COLOR_RAISED);
            if (screen->colors == COLORS_NONE) {
                screen_text(screen, area.x, y, "›", COLOR_SOFT);
            }
        } else {
            screen_text(screen, area.x, y, draw_dot(), look | LOOK_BOLD);
            buffer_text(&role, index >= 0 ? team->members[index].role : "");
            if (ai != NULL && index >= 0 && ai != team->members[index].ai) {
                buffer_format(&role, T(" · %s 代打", " · played by %s"), ai_name(ai));
            }
        }
        draw_head(screen, area, y, message->name, look | LOOK_BOLD, buffer_string(&role), COLOR_DIM,
                  buffer_string(&when), COLOR_DIM);
        buffer_free(&role);
        buffer_free(&when);
    }
    int rows = 1 + view_draw_words(screen, inside.x, inside.y, inside.width, team, message->text);
    return rows + view_draw_work(screen, inside.x, y + rows, inside.width, NULL, message);
}

/* Somebody who is answering is already in the conversation, with what they are doing. */
static int draw_speaker(Screen *screen, Area area, int y, const Room *room, unsigned step)
{
    const Member *member = &room->team.members[room->speaker];
    const Reply *reply = &room->turn.reply;
    if (screen != NULL) {
        int look = COLOR_MEMBER + room->speaker;
        Buffer since = {0};
        Buffer role = {0};
        draw_duration(&since, process_now_ms() - room->turn.started);
        buffer_text(&role, member->role);
        if (room->by_backup) {
            buffer_format(&role, T(" · %s 代打", " · played by %s"), ai_name(member->backup));
        }
        screen_text(screen, area.x, y, draw_busy(step), look | LOOK_BOLD);
        draw_head(screen, area, y, member->name, look | LOOK_BOLD, role.data, COLOR_DIM,
                  since.data, COLOR_WARN);
        draw_fit(screen, area.x + 2, y + 1, area.width - 4,
                 reply->status.size == 0 ? T("正在想…", "thinking…") : reply->status.data,
                 COLOR_WARN);
        buffer_free(&role);
        buffer_free(&since);
    }
    const Message done = {.changed = reply->changed, .ran = reply->ran};
    return 2 + view_draw_work(screen, area.x + 2, y + 2, area.width - 4, &reply->read, &done);
}

/* Counts the rows of messages that are new, or of all of them after the width changed. */
static void measure(Talk *talk, Area area, const Room *room)
{
    bool other_width = talk->width != area.width;
    bool keep = other_width && talk->away;
    size_t first = 0;           /* the message at the top, which should stay there */
    long above = keep ? talk->top : 0;      /* its rows that are above the top */
    long rows = 1;              /* and all of its rows */
    if (keep) {
        while (first < talk->count && above > talk->rows[first]) {
            above -= talk->rows[first++] + 1;
        }
        rows = first < talk->count ? talk->rows[first] : talk->all - talk->top + above;
    }
    if (other_width || talk->count > room->chat.count) {
        talk->count = 0;
        talk->width = area.width;
    }
    talk->rows = must_realloc(talk->rows, (room->chat.count + 1) * sizeof(*talk->rows));
    while (talk->count < room->chat.count) {
        talk->rows[talk->count] = draw_message(NULL, area, 0, room,
                                               &room->chat.messages[talk->count]);
        talk->count++;
    }
    /* Somebody who is answering comes after all the messages. */
    talk->rows[talk->count] = room->speaker >= 0 ? draw_speaker(NULL, area, 0, room, 0) : -1;
    talk->all = 0;
    for (size_t i = 0; i <= talk->count; i++) {
        if (keep && i == first) {
            /* When it has twice as many rows now, there are also twice as many above the top. */
            talk->top = talk->all + above * talk->rows[i] / rows;
        }
        talk->all += talk->rows[i] + 1;
    }
    talk->all -= talk->all != 0;    /* no empty row after the last one */
}

/* The human is not at the end. Say so, and how much they did not see yet. This is in the empty
   row below the conversation, so that it covers nothing. */
static void draw_way_back(const Talk *talk, Screen *screen, Area area, int what)
{
    Buffer text = {0};
    size_t news = talk->count > talk->seen ? talk->count - talk->seen : 0;
    if (news == 0) {
        buffer_text(&text, T(" ↓ 回到最新 ", " ↓ Back to the end "));
    } else {
        buffer_format(&text, T(" ↓ 有 %u 則新的 ", " ↓ %u new "), (unsigned)news);
    }
    int width = text_width(text.data, text.size);
    Area place = {area.x + area.width - width, area.y + area.height, width, 1};
    screen_fill(screen, place, news == 0 ? COLOR_RAISED : COLOR_ACCENT);
    screen_text(screen, place.x, place.y, text.data, news == 0 ? COLOR_SOFT
                : COLOR_BASE | LOOK_BOLD);
    screen_zone(screen, place, what);
    buffer_free(&text);
}

void talk_draw(Talk *talk, Screen *screen, Area area, const Room *room, unsigned step, int what)
{
    talk->height = area.height;
    measure(talk, area, room);
    long end = talk->all > area.height ? talk->all - area.height : 0;
    if (!talk->away || talk->top >= end) {
        talk->away = false;
        talk->top = end;
        talk->seen = talk->count;
    }
    /* The words of the human have a background that is a bit wider. */
    Area before = screen_clip(screen, (Area){area.x - 1, area.y, area.width + 2, area.height});
    long y = area.y - talk->top;
    for (size_t i = 0; i < talk->count && y < area.y + area.height; i++) {
        if (y + talk->rows[i] > area.y) {
            draw_message(screen, area, (int)y, room, &room->chat.messages[i]);
        }
        y += talk->rows[i] + 1;
    }
    if (room->speaker >= 0 && y < area.y + area.height) {
        draw_speaker(screen, area, (int)y, room, step);
    }
    screen_clip(screen, before);
    if (talk->away) {
        draw_way_back(talk, screen, area, what);
    }
}

void talk_scroll(Talk *talk, int rows)
{
    long end = talk->all > talk->height ? talk->all - talk->height : 0;
    if (!talk->away) {
        talk->seen = talk->count;
    }
    talk->top += rows;
    talk->top = talk->top < 0 ? 0 : talk->top > end ? end : talk->top;
    talk->away = talk->top < end;
}

void talk_page(Talk *talk, bool up)
{
    /* Two rows stay visible, so that it is easy to go on reading. */
    int rows = talk->height > 3 ? talk->height - 2 : 1;
    talk_scroll(talk, up ? -rows : rows);
}

void talk_end(Talk *talk)
{
    talk->away = false;
}

bool talk_has_more(const Talk *talk)
{
    return talk->top > 0;
}
