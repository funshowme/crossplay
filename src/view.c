#include "view.h"
#include "lang.h"
#include "text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* The style of one character: flags, and in the higher bits a member plus one. */
enum { BOLD = 1, CODE = 2, DIM = 4, WARNING = 8, MEMBER = 16 };
enum { MAX_ROLE = 20 };     /* columns for a job in the list of members */
enum { MIN_WRAP = 10 };     /* leave at least this much room for text after an indent */

const char view_bold[] = "\x1b[1m";
const char view_dim[] = "\x1b[2m";
const char view_warning[] = "\x1b[33m";
const char view_plain[] = "\x1b[0m";

/* Colors that are readable on dark and on light backgrounds. */
static const char *const member_colors[MAX_MEMBERS] = {"36", "35", "32", "33", "94", "31", "96", "95"};

typedef struct {
    const char *text;
    Glyph glyph;
    int style;
} Letter;

typedef struct {
    Letter *items;
    size_t count;
    size_t capacity;
} Letters;

/* Where text goes: with color codes into a buffer, or into the window. Without both of them the
   rows are only counted. */
typedef struct {
    Buffer *out;
    bool color;
    int width;          /* lines are wrapped to fit into this, or not at all when it is 0 */
    Screen *screen;
    int x;
    int y;              /* the row that comes next */
    int look;           /* of text without a style */
    bool block;         /* the row belongs to a code block */
} Target;

void view_color(Buffer *out, size_t member, bool color)
{
    if (color) {
        buffer_format(out, "\x1b[1;%sm", member_colors[member % MAX_MEMBERS]);
    }
}

static void set_style(Buffer *out, int style)
{
    buffer_text(out, view_plain);
    if (style >= MEMBER) {
        view_color(out, (size_t)(style / MEMBER) - 1, true);
    } else if (style & CODE) {
        buffer_text(out, "\x1b[36m");
    }
    if (style & WARNING && style < MEMBER) {
        buffer_text(out, view_warning);
    }
    if (style & BOLD) {
        buffer_text(out, view_bold);
    }
    if (style & DIM) {
        buffer_text(out, view_dim);
    }
}

static void add_letter(Letters *letters, const char *text, Glyph glyph, int style)
{
    if (letters->count == letters->capacity) {
        letters->capacity = letters->capacity == 0 ? 256 : letters->capacity * 2;
        letters->items = must_realloc(letters->items, letters->capacity * sizeof(*letters->items));
    }
    letters->items[letters->count++] = (Letter){text, glyph, style};
}

static void add_plain(Letters *letters, const char *text, size_t length, int style)
{
    for (size_t i = 0; i < length;) {
        Glyph glyph = text_glyph(text + i);
        if (glyph.code == '\t') {
            for (int j = 0; j < 4; j++) {
                add_letter(letters, " ", (Glyph){' ', 1, 1}, style);
            }
        } else {
            add_letter(letters, text + i, glyph, style);
        }
        i += (size_t)glyph.bytes;
    }
}

static const char *find(const char *text, const char *end, const char *what)
{
    size_t size = strlen(what);
    for (const char *p = text; p + size <= end; p++) {
        if (memcmp(p, what, size) == 0) {
            return p;
        }
    }
    return NULL;
}

/* Understands **bold**, `code`, [links](address) and @mentions. */
static void add_inline(Letters *letters, const Team *team, const char *text, const char *end, int style)
{
    const char *p = text;
    while (p < end) {
        const char *close;
        if (*p == '\\' && p + 1 < end && strchr("*`_[]\\#", p[1]) != NULL) {
            add_plain(letters, p + 1, 1, style);
            p += 2;
        } else if (*p == '`') {
            size_t ticks = 0;
            size_t span = text_code(p, end, &ticks);
            if (span != 0) {
                add_plain(letters, p + ticks, span - ticks * 2, CODE);
                p += span;
            } else {
                add_plain(letters, p, ticks, style);
                p += ticks;
            }
        } else if (*p == '*' && p + 1 < end && p[1] == '*'
                   && (close = find(p + 2, end, "**")) != NULL && close > p + 2) {
            add_inline(letters, team, p + 2, close, style | BOLD);
            p = close + 2;
        } else if (*p == '[' && (close = find(p + 1, end, "](")) != NULL
                   && find(p + 1, close, "[") == NULL && find(close, end, ")") != NULL) {
            const char *address = close + 2;
            const char *stop = find(address, end, ")");
            add_inline(letters, team, p + 1, close, style);
            add_plain(letters, " (", 2, DIM);
            add_plain(letters, address, (size_t)(stop - address), DIM);
            add_plain(letters, ")", 1, DIM);
            p = stop + 1;
        } else {
            size_t length = 0;
            char before = p == text ? '\0' : p[-1];
            int who = team_mention(team, p, end, before, &length);
            if (who == MENTION_NOBODY) {
                Glyph glyph = text_glyph(p);
                length = (size_t)glyph.bytes;
            }
            add_plain(letters, p, length, who >= 0 ? MEMBER * (who + 1)
                      : who == MENTION_NOBODY ? style : style | BOLD);
            p += length;
        }
    }
}

static int look_of(const Target *target, int style)
{
    int look = style >= MEMBER ? COLOR_MEMBER + style / MEMBER - 1
        : style & CODE ? COLOR_CODE
        : style & WARNING ? COLOR_WARN
        : style & DIM ? COLOR_DIM : target->look;
    return style >= MEMBER || style & BOLD ? look | LOOK_BOLD : look;
}

/* Draws one row into the window, one piece for every style. */
static void draw_letters(const Target *target, int x, const Letter *letters, size_t count)
{
    if (target->block) {
        screen_fill(target->screen, (Area){target->x, target->y, target->width, 1}, COLOR_SIDE);
    }
    Buffer piece = {0};
    for (size_t i = 0; i < count; i++) {
        buffer_add(&piece, letters[i].text, (size_t)letters[i].glyph.bytes);
        if (i + 1 == count || letters[i + 1].style != letters[i].style) {
            x = screen_text(target->screen, x, target->y, piece.data,
                            look_of(target, letters[i].style));
            buffer_clear(&piece);
        }
    }
    buffer_free(&piece);
}

static void print_letters(Buffer *out, const Letter *letters, size_t count, bool color)
{
    int style = 0;
    for (size_t i = 0; i < count; i++) {
        if (color && letters[i].style != style) {
            style = letters[i].style;
            set_style(out, style);
        }
        buffer_add(out, letters[i].text, (size_t)letters[i].glyph.bytes);
    }
    if (style != 0) {
        buffer_text(out, view_plain);
    }
}

/* Finishes one row that starts after this many empty columns. */
static void put_row(Target *target, int indent, const Letter *letters, size_t count)
{
    if (target->screen != NULL) {
        draw_letters(target, target->x + indent, letters, count);
    } else if (target->out != NULL) {
        for (int i = 0; i < indent; i++) {
            buffer_text(target->out, " ");
        }
        print_letters(target->out, letters, count, target->color);
        buffer_text(target->out, "\n");
    }
    target->y++;
}

/* Writes one paragraph. All lines after the first start further right by "hang" columns. */
static void put_paragraph(Target *target, Letters *letters, int indent, int hang)
{
    if (target->out == NULL && target->width - indent - hang < MIN_WRAP) {
        /* Nothing may stick out of its place in the window. */
        indent = target->width - hang - MIN_WRAP < 0 ? 0 : target->width - hang - MIN_WRAP;
        hang = target->width - hang < MIN_WRAP ? 0 : hang;
    }
    size_t start = 0;
    do {
        int room = target->width == 0 ? INT_MAX
            : target->width - indent - (start == 0 ? 0 : hang);
        room = room < MIN_WRAP && target->out != NULL ? MIN_WRAP : room;
        size_t end = start;
        int used = 0;
        while (end < letters->count && used + letters->items[end].glyph.width <= room) {
            used += letters->items[end++].glyph.width;
        }
        /* A wide character that does not even fit alone must not stop everything. */
        end += end == start && end < letters->count;
        if (end < letters->count) {
            size_t cut = end;
            while (cut > start + 1
                   && !text_can_break(letters->items[cut - 1].glyph, letters->items[cut].glyph)
                   && letters->items[cut].glyph.code != ' ') {
                cut--;
            }
            /* A very long word has no good place, so it is cut where the line is full. */
            end = cut > start + 1 ? cut : end;
        }
        size_t shown = end;
        while (shown > start && letters->items[shown - 1].glyph.code == ' ') {
            shown--;
        }
        put_row(target, indent + (start == 0 ? 0 : hang), letters->items + start, shown - start);
        start = end;
        while (start < letters->count && letters->items[start].glyph.code == ' ') {
            start++;
        }
    } while (start < letters->count);
    letters->count = 0;
}

/* Returns the length of "- ", "* " or "12. " at the start of a list item, or 0. */
static size_t list_mark(const char *text, const char *end)
{
    const char *p = text;
    if (p + 1 < end && strchr("-*+", *p) != NULL && p[1] == ' ') {
        return 2;
    }
    while (p < end && *p >= '0' && *p <= '9') {
        p++;
    }
    return p > text && p - text <= 3 && p + 1 < end && (*p == '.' || *p == ')') && p[1] == ' '
        ? (size_t)(p - text) + 2 : 0;
}

/* Writes text with simple Markdown. All of it starts after "indent" columns. */
static void put_text(Target *target, const Team *team, const char *text, int indent)
{
    Letters letters = {0};
    Fence fence = {0};
    while (*text != '\0') {
        const char *end = text + strcspn(text, "\n");
        const char *next = *end == '\n' ? end + 1 : end;
        if (text_fence(&fence, text, end)) {
            text = next;
            continue;
        }
        const char *body = text + strspn(text, " ");
        int spaces = body - text > 8 ? 8 : (int)(body - text);
        size_t mark = list_mark(body, end);
        size_t hashes = strspn(body, "#");
        if (fence.mark != 0) {
            add_plain(&letters, text, (size_t)(end - text), CODE);
            target->block = true;
            put_paragraph(target, &letters, indent + 2, 0);
            target->block = false;
        } else if (hashes >= 1 && hashes <= 6 && body[hashes] == ' ') {
            add_inline(&letters, team, body + hashes + 1, end, BOLD);
            put_paragraph(target, &letters, indent, 0);
        } else if (mark != 0) {
            bool bullet = strchr("-*+", *body) != NULL;
            const char *shown = bullet ? "• " : body;
            size_t length = bullet ? strlen(shown) : mark;
            add_plain(&letters, shown, length, 0);
            add_inline(&letters, team, body + mark, end, 0);
            put_paragraph(target, &letters, indent + spaces, text_width(shown, length));
        } else {
            add_inline(&letters, team, body, end, 0);
            put_paragraph(target, &letters, indent + spaces, 0);
        }
        text = next;
    }
    free(letters.items);
}

/* A long command is cut, but never the words that it failed. They are in the language of now,
   even when somebody else ran the command in another one. */
static void add_command(Buffer *out, const char *command)
{
    size_t mark = ran_failed(command);
    char *text = copy_bytes(command, strlen(command) - mark);
    text_fit(out, text, 60);
    buffer_text(out, mark == 0 ? "" : T("（沒有成功）", " (failed)"));
    free(text);
}

/* Adds what the AI really did, which is not always what it says it did. */
static void add_work(Buffer *out, const List *read, const Message *message)
{
    if (read != NULL && read->count != 0) {
        size_t count = read->count;
        if (count == 1) {
            buffer_text(out, T("看了 ", "read "));
        } else {
            buffer_format(out, T("看了 %u 個檔案，最後是 ", "read %u files, the last one: "),
                          (unsigned)count);
        }
        buffer_text(out, read->items[count - 1]);
    }
    if (message->changed.count != 0) {
        buffer_text(out, out->size != 0 ? T("；", "; ") : "");
        buffer_text(out, T("改了 ", "changed "));
        for (size_t i = 0; i < message->changed.count; i++) {
            buffer_format(out, "%s%s", i == 0 ? "" : T("、", ", "), message->changed.items[i]);
        }
    }
    if (message->ran.count != 0) {
        buffer_text(out, out->size != 0 ? T("；", "; ") : "");
        size_t count = message->ran.count;
        if (count == 1) {
            buffer_text(out, T("執行了 ", "ran "));
        } else {
            buffer_format(out, T("執行了 %u 個指令，最後是 ",
                                 "ran %u commands, the last one: "), (unsigned)count);
        }
        add_command(out, message->ran.items[count - 1]);
    }
}

static int find_member(const Team *team, const char *name)
{
    for (size_t i = 0; name != NULL && i < team->count; i++) {
        if (strcmp(team->members[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void put_name(Buffer *out, const Team *team, const Message *message, View view)
{
    int index = message->ai == NULL ? -1 : find_member(team, message->name);
    if (view.color && index < 0) {
        buffer_text(out, view_bold);
    } else if (index >= 0) {
        view_color(out, (size_t)index, view.color);
    }
    buffer_text(out, message->name);
    buffer_text(out, view.color ? view_plain : "");
    buffer_text(out, view.color ? view_dim : "");
    const Ai *ai = message->ai == NULL ? NULL : ai_find(message->ai);
    if (index >= 0) {
        buffer_format(out, " · %s", team->members[index].role);
    }
    if (ai != NULL) {
        buffer_format(out, T("（%s%s）", " (%s%s)"), ai_name(ai),
                      index >= 0 && ai != team->members[index].ai ? T(" 代打", ", backup") : "");
    }
    if (view.time) {
        buffer_format(out, "  %s", message->time == NULL ? "" : message->time);
    }
    buffer_text(out, view.color ? view_plain : "");
}

void view_message(Buffer *out, const Team *team, const Message *message, View view)
{
    Target target = {.out = out, .color = view.color, .width = view.width};
    Buffer work = {0};
    Letters letters = {0};
    add_work(&work, NULL, message);
    if (view.width == 0) {
        if (view.time && message->time != NULL) {
            buffer_format(out, "%s  ", message->time);
        }
        buffer_format(out, T("%s：%s\n", "%s: %s\n"),
                      message->name == NULL ? T("系統", "[System]") : message->name, message->text);
        if (work.size != 0) {
            buffer_format(out, T("（%s）\n", "(%s)\n"), work.data);
        }
    } else if (message->name == NULL) {
        for (const char *line = message->text; *line != '\0';) {
            size_t length = strcspn(line, "\n");
            add_plain(&letters, line == message->text ? "※ " : "  ",
                      line == message->text ? strlen("※ ") : 2, WARNING);
            add_plain(&letters, line, length, WARNING);
            put_paragraph(&target, &letters, 0, 2);
            line += length + (line[length] == '\n');
        }
    } else {
        put_name(out, team, message, view);
        buffer_text(out, "\n");
        put_text(&target, team, message->text, 2);
    }
    if (view.width != 0 && work.size != 0) {
        add_plain(&letters, "↳ ", strlen("↳ "), DIM);
        add_plain(&letters, work.data, work.size, DIM);
        put_paragraph(&target, &letters, 2, 2);
    }
    buffer_text(out, "\n");
    free(letters.items);
    buffer_free(&work);
}

static void put_lines(Target *target, const char *text)
{
    Letters letters = {0};
    while (*text != '\0') {
        size_t length = strcspn(text, "\n");
        size_t indent = strspn(text, " ");
        int hang = (int)indent;
        /* Two spaces or more inside an indented line start its second column. */
        for (size_t i = indent; indent != 0 && i + 1 < length; i++) {
            if (text[i] == ' ' && text[i + 1] == ' ') {
                hang = text_width(text, i + strspn(text + i, " "));
                break;
            }
        }
        if (target->width != 0 && target->width < hang + MIN_WRAP) {
            hang = (int)indent;
        }
        add_plain(&letters, text, length, 0);
        put_paragraph(target, &letters, 0, hang);
        text += length + (text[length] == '\n');
    }
    free(letters.items);
}

void view_text(Buffer *out, const char *text, View view)
{
    Target target = {.out = out, .color = view.color, .width = view.width};
    put_lines(&target, text);
}

int view_draw_text(Screen *screen, int x, int y, int width, const char *text, int look)
{
    Target target = {.screen = screen, .x = x, .y = y, .width = width, .look = look};
    put_lines(&target, text);
    return target.y - y;
}

int view_draw_words(Screen *screen, int x, int y, int width, const Team *team, const char *text)
{
    Target target = {.screen = screen, .x = x, .y = y, .width = width, .look = COLOR_TEXT};
    put_text(&target, team, text, 0);
    return target.y - y;
}

int view_draw_work(Screen *screen, int x, int y, int width, const List *read,
                   const Message *message)
{
    Target target = {.screen = screen, .x = x, .y = y, .width = width, .look = COLOR_DIM};
    Buffer work = {0};
    Letters letters = {0};
    add_work(&work, read, message);
    if (work.size != 0) {
        add_plain(&letters, "↳ ", strlen("↳ "), 0);
        add_plain(&letters, work.data, work.size, 0);
        put_paragraph(&target, &letters, 0, text_width("↳ ", strlen("↳ ")));
    }
    free(letters.items);
    buffer_free(&work);
    return target.y - y;
}

static void add_column(Letters *letters, const char *text, int width, int style)
{
    size_t length = strlen(text);
    add_plain(letters, text, length, style);
    for (int i = text_width(text, length); i < width + 2; i++) {
        add_plain(letters, " ", 1, 0);
    }
}

typedef struct {
    size_t replies;
    size_t counted;     /* replies for which the AI reported both counts */
    Tokens total;
} Usage;

static void count_replies(Usage usage[MAX_MEMBERS], const Team *team, const Chat *chat)
{
    for (size_t i = 0; i < chat->count; i++) {
        const Message *message = &chat->messages[i];
        /* A backup answers under the same character's name. */
        int index = message->ai == NULL ? -1 : find_member(team, message->name);
        if (index < 0) {
            continue;
        }
        Usage *member = &usage[index];
        member->replies++;
        if (message->tokens.known) {
            member->total = member->counted == 0 ? message->tokens
                : tokens_sum(member->total, message->tokens);
            member->counted++;
        }
    }
}

/* Put a comma before each group of three digits, in any locale. */
static void add_number(Buffer *out, uint64_t number)
{
    if (number < 1000) {
        buffer_format(out, "%u", (unsigned)number);
    } else {
        add_number(out, number / 1000);
        buffer_format(out, ",%03u", (unsigned)(number % 1000));
    }
}

static void add_usage(Buffer *out, const Usage *usage)
{
    if (usage->replies == 0) {
        buffer_text(out, T("還沒回答", "no answers yet"));
        return;
    }
    buffer_format(out, usage->replies == 1 ? T("回答了 %u 次", "%u answer")
                  : T("回答了 %u 次", "%u answers"), (unsigned)usage->replies);
    if (usage->counted == 0) {
        return;
    }
    if (usage->total.known) {
        buffer_text(out, T(" · 輸入 ", " · input "));
        add_number(out, usage->total.input);
        buffer_text(out, T("、輸出 ", ", output "));
        add_number(out, usage->total.output);
        buffer_text(out, T(" token", " tokens"));
    } else {
        buffer_text(out, T(" · 用量總和過大，無法顯示", " · the total is too big to show"));
    }
    if (usage->counted < usage->replies) {
        buffer_format(out, T("（只計其中 %u 次）", " (from %u of them)"), (unsigned)usage->counted);
    }
}

void view_player(Buffer *out, const Member *member)
{
    buffer_text(out, ai_name(member->ai));
    if (member->model != NULL) {
        buffer_format(out, " %s", member->model);
    }
    if (member->command != NULL) {
        buffer_format(out, T("：%s", ": %s"), member->command);
    }
    buffer_format(out, T("，%s", ", %s"), team_can(member));
    if (member->backup != NULL) {
        buffer_format(out, T("（%s 代打）", " (backup: %s)"), ai_name(member->backup));
    }
}

void view_usage(Buffer *out, const Team *team, const Chat *chat, size_t index)
{
    Usage usage[MAX_MEMBERS] = {0};
    count_replies(usage, team, chat);
    add_usage(out, &usage[index]);
}

static void put_members(Target *target, const Team *team, const Chat *chat)
{
    Usage usage[MAX_MEMBERS] = {0};
    if (chat != NULL) {
        count_replies(usage, team, chat);
    }
    Buffer jobs[MAX_MEMBERS] = {{0}};
    int names = 0;
    int roles = 0;
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        text_fit(&jobs[i], member->role, MAX_ROLE);
        int name = text_width(member->name, strlen(member->name));
        int role = text_width(buffer_string(&jobs[i]), jobs[i].size);
        names = name > names ? name : names;
        roles = role > roles ? role : roles;
    }
    int hang = names + roles + 4;
    if (target->width != 0 && target->width < 2 + hang + MIN_WRAP) {
        hang = 2;   /* In a narrow window, line up with the counts instead of the AI column. */
    }
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        Buffer text = {0};
        view_player(&text, member);
        Letters letters = {0};
        add_column(&letters, member->name, names, MEMBER * ((int)i + 1));
        add_column(&letters, buffer_string(&jobs[i]), roles, 0);
        add_plain(&letters, text.data, text.size, DIM);
        put_paragraph(target, &letters, 2, hang);
        if (chat != NULL) {
            buffer_clear(&text);
            add_usage(&text, &usage[i]);
            add_plain(&letters, text.data, text.size, 0);
            put_paragraph(target, &letters, 4, 0);
        }
        free(letters.items);
        buffer_free(&text);
        buffer_free(&jobs[i]);
    }
}

void view_members(Buffer *out, const Team *team, View view)
{
    view_who(out, team, NULL, view);
}

void view_who(Buffer *out, const Team *team, const Chat *chat, View view)
{
    Target target = {.out = out, .color = view.color, .width = view.width};
    put_members(&target, team, chat);
}

