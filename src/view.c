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
} Cell;

typedef struct {
    Cell *items;
    size_t count;
    size_t capacity;
} Cells;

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

static void add_cell(Cells *cells, const char *text, Glyph glyph, int style)
{
    if (cells->count == cells->capacity) {
        cells->capacity = cells->capacity == 0 ? 256 : cells->capacity * 2;
        cells->items = must_realloc(cells->items, cells->capacity * sizeof(*cells->items));
    }
    cells->items[cells->count++] = (Cell){text, glyph, style};
}

static void add_plain(Cells *cells, const char *text, size_t length, int style)
{
    for (size_t i = 0; i < length;) {
        Glyph glyph = text_glyph(text + i);
        if (glyph.code == '\t') {
            for (int j = 0; j < 4; j++) {
                add_cell(cells, " ", (Glyph){' ', 1, 1}, style);
            }
        } else {
            add_cell(cells, text + i, glyph, style);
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
static void add_inline(Cells *cells, const Team *team, const char *text, const char *end, int style)
{
    const char *p = text;
    while (p < end) {
        const char *close;
        if (*p == '\\' && p + 1 < end && strchr("*`_[]\\#", p[1]) != NULL) {
            add_plain(cells, p + 1, 1, style);
            p += 2;
        } else if (*p == '`') {
            size_t ticks = 0;
            size_t span = text_code(p, end, &ticks);
            if (span != 0) {
                add_plain(cells, p + ticks, span - ticks * 2, CODE);
                p += span;
            } else {
                add_plain(cells, p, ticks, style);
                p += ticks;
            }
        } else if (*p == '*' && p + 1 < end && p[1] == '*'
                   && (close = find(p + 2, end, "**")) != NULL && close > p + 2) {
            add_inline(cells, team, p + 2, close, style | BOLD);
            p = close + 2;
        } else if (*p == '[' && (close = find(p + 1, end, "](")) != NULL
                   && find(p + 1, close, "[") == NULL && find(close, end, ")") != NULL) {
            const char *address = close + 2;
            const char *stop = find(address, end, ")");
            add_inline(cells, team, p + 1, close, style);
            add_plain(cells, " (", 2, DIM);
            add_plain(cells, address, (size_t)(stop - address), DIM);
            add_plain(cells, ")", 1, DIM);
            p = stop + 1;
        } else {
            size_t length = 0;
            char before = p == text ? '\0' : p[-1];
            int who = team_mention(team, p, end, before, &length);
            if (who == MENTION_NOBODY) {
                Glyph glyph = text_glyph(p);
                length = (size_t)glyph.bytes;
            }
            add_plain(cells, p, length, who >= 0 ? MEMBER * (who + 1)
                      : who == MENTION_NOBODY ? style : style | BOLD);
            p += length;
        }
    }
}

static void put_cells(Buffer *out, const Cell *cells, size_t count, bool color)
{
    int style = 0;
    for (size_t i = 0; i < count; i++) {
        if (color && cells[i].style != style) {
            style = cells[i].style;
            set_style(out, style);
        }
        buffer_add(out, cells[i].text, (size_t)cells[i].glyph.bytes);
    }
    if (style != 0) {
        buffer_text(out, view_plain);
    }
}

static void put_indent(Buffer *out, int columns)
{
    for (int i = 0; i < columns; i++) {
        buffer_text(out, " ");
    }
}

/* Writes one paragraph. All lines after the first start further right by "hang" columns. */
static void put_paragraph(Buffer *out, Cells *cells, int indent, int hang, View view)
{
    size_t start = 0;
    do {
        int room = view.width == 0 ? INT_MAX : view.width - indent - (start == 0 ? 0 : hang);
        room = room < MIN_WRAP ? MIN_WRAP : room;
        size_t end = start;
        int used = 0;
        while (end < cells->count && used + cells->items[end].glyph.width <= room) {
            used += cells->items[end++].glyph.width;
        }
        if (end < cells->count) {
            size_t cut = end;
            while (cut > start + 1
                   && !text_can_break(cells->items[cut - 1].glyph, cells->items[cut].glyph)
                   && cells->items[cut].glyph.code != ' ') {
                cut--;
            }
            /* A very long word has no good place, so it is cut where the line is full. */
            end = cut > start + 1 ? cut : end;
        }
        put_indent(out, indent + (start == 0 ? 0 : hang));
        size_t shown = end;
        while (shown > start && cells->items[shown - 1].glyph.code == ' ') {
            shown--;
        }
        put_cells(out, cells->items + start, shown - start, view.color);
        buffer_text(out, "\n");
        start = end;
        while (start < cells->count && cells->items[start].glyph.code == ' ') {
            start++;
        }
    } while (start < cells->count);
    cells->count = 0;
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

static void put_text(Buffer *out, const Team *team, const char *text, View view)
{
    Cells cells = {0};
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
            add_plain(&cells, text, (size_t)(end - text), CODE);
            put_paragraph(out, &cells, 4, 0, view);
        } else if (hashes >= 1 && hashes <= 6 && body[hashes] == ' ') {
            add_inline(&cells, team, body + hashes + 1, end, BOLD);
            put_paragraph(out, &cells, 2, 0, view);
        } else if (mark != 0) {
            bool bullet = strchr("-*+", *body) != NULL;
            const char *shown = bullet ? "• " : body;
            size_t length = bullet ? strlen(shown) : mark;
            add_plain(&cells, shown, length, 0);
            add_inline(&cells, team, body + mark, end, 0);
            put_paragraph(out, &cells, 2 + spaces, text_width(shown, length), view);
        } else {
            add_inline(&cells, team, body, end, 0);
            put_paragraph(out, &cells, 2 + spaces, 0, view);
        }
        text = next;
    }
    free(cells.items);
}

/* Adds what the AI really did, which is not always what it says it did. */
static void add_work(Buffer *out, const Message *message)
{
    if (message->changed.count != 0) {
        buffer_text(out, T("改了 ", "changed "));
        for (size_t i = 0; i < message->changed.count; i++) {
            buffer_format(out, "%s%s", i == 0 ? "" : T("、", ", "), message->changed.items[i]);
        }
    }
    if (message->ran.count != 0) {
        buffer_text(out, message->changed.count != 0 ? T("；", "; ") : "");
        size_t count = message->ran.count;
        if (count == 1) {
            buffer_text(out, T("執行了 ", "ran "));
        } else {
            buffer_format(out, T("執行了 %u 個指令，最後是 ",
                                 "ran %u commands, the last one: "), (unsigned)count);
        }
        text_fit(out, message->ran.items[count - 1], 60);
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
    Buffer work = {0};
    Cells cells = {0};
    add_work(&work, message);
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
            add_plain(&cells, line == message->text ? "※ " : "  ",
                      line == message->text ? strlen("※ ") : 2, WARNING);
            add_plain(&cells, line, length, WARNING);
            put_paragraph(out, &cells, 0, 2, view);
            line += length + (line[length] == '\n');
        }
    } else {
        put_name(out, team, message, view);
        buffer_text(out, "\n");
        put_text(out, team, message->text, view);
    }
    if (view.width != 0 && work.size != 0) {
        add_plain(&cells, "↳ ", strlen("↳ "), DIM);
        add_plain(&cells, work.data, work.size, DIM);
        put_paragraph(out, &cells, 2, 2, view);
    }
    buffer_text(out, "\n");
    free(cells.items);
    buffer_free(&work);
}

void view_text(Buffer *out, const char *text, View view)
{
    Cells cells = {0};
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
        if (view.width != 0 && view.width < hang + MIN_WRAP) {
            hang = (int)indent;
        }
        add_plain(&cells, text, length, 0);
        put_paragraph(out, &cells, 0, hang, view);
        text += length + (text[length] == '\n');
    }
    free(cells.items);
}

static void add_column(Cells *cells, const char *text, int width, int style)
{
    size_t length = strlen(text);
    add_plain(cells, text, length, style);
    for (int i = text_width(text, length); i < width + 2; i++) {
        add_plain(cells, " ", 1, 0);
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

void view_members(Buffer *out, const Team *team, View view)
{
    view_who(out, team, NULL, view);
}

void view_who(Buffer *out, const Team *team, const Chat *chat, View view)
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
    if (view.width != 0 && view.width < 2 + hang + MIN_WRAP) {
        hang = 2;   /* In a narrow window, line up with the counts instead of the AI column. */
    }
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        Buffer text = {0};
        buffer_text(&text, ai_name(member->ai));
        if (member->model != NULL) {
            buffer_format(&text, " %s", member->model);
        }
        if (member->command != NULL) {
            buffer_format(&text, T("：%s", ": %s"), member->command);
        }
        buffer_format(&text, T("，%s", ", %s"), team_can(member));
        if (member->backup != NULL) {
            buffer_format(&text, T("（%s 代打）", " (backup: %s)"), ai_name(member->backup));
        }
        Cells cells = {0};
        add_column(&cells, member->name, names, MEMBER * ((int)i + 1));
        add_column(&cells, buffer_string(&jobs[i]), roles, 0);
        add_plain(&cells, text.data, text.size, DIM);
        put_paragraph(out, &cells, 2, hang, view);
        if (chat != NULL) {
            buffer_clear(&text);
            add_usage(&text, &usage[i]);
            add_plain(&cells, text.data, text.size, 0);
            put_paragraph(out, &cells, 4, 0, view);
        }
        free(cells.items);
        buffer_free(&text);
        buffer_free(&jobs[i]);
    }
}
