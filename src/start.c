#include "start.h"
#include "draw.h"
#include "lang.h"
#include "lineup.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

enum {
    CARD_WIDTH = 30,
    CARD_GAP = 2,
    MAX_BLOCK = 94,
    WHEEL_ROWS = 3
};
enum { TEAM_ZONE = DO_ITEM + 4 + MAX_MEMBERS };

static int width_of(const char *text)
{
    return text_width(text, strlen(text));
}

/* Makes control codes, invisible marks and broken UTF-8 visible as \xNN or \uXXXX. */
static void escape_visible(Buffer *out, const char *text)
{
    if (text == NULL) {
        return;
    }
    const unsigned char *p = (const unsigned char *)text;
    while (*p != '\0') {
        if (*p < 0x20 || *p == 0x7f) {
            buffer_format(out, "\\x%02x", (unsigned)*p);
            p++;
            continue;
        }
        if (*p < 0x80) {
            buffer_add(out, (const char *)p, 1);
            p++;
            continue;
        }
        Glyph glyph = text_glyph((const char *)p);
        bool literal_fffd = glyph.code == 0xfffd && glyph.bytes == 3
            && p[0] == 0xef && p[1] == 0xbf && p[2] == 0xbd;
        if (glyph.code == 0xfffd && !literal_fffd) {
            buffer_format(out, "\\x%02x", (unsigned)*p);
            p++;
            continue;
        }
        if ((glyph.code >= 0x80 && glyph.code < 0xa0) || text_hidden(glyph.code)) {
            if (glyph.code <= 0xffff) {
                buffer_format(out, "\\u%04x", (unsigned)glyph.code);
            } else {
                buffer_format(out, "\\U%08x", (unsigned)glyph.code);
            }
            p += glyph.bytes;
            continue;
        }
        buffer_add(out, (const char *)p, (size_t)glyph.bytes);
        p += glyph.bytes;
    }
}

/* Wraps text into "width" columns and draws it when screen != NULL. Returns row count.
   When keep_spaces is true, every byte stays intact and nothing is stripped at wrap points. */
static int draw_wrapped(Screen *screen, int x, int y, int width, const char *text,
                        int look, bool keep_spaces)
{
    if (text == NULL || *text == '\0') {
        return 0;
    }
    if (width < 2) {
        width = 2;
    }
    int rows = 0;
    const char *p = text;
    while (*p != '\0') {
        const char *hard = keep_spaces ? p + strlen(p) : p + strcspn(p, "\n");
        const char *cur = p;
        do {
            const char *scan = cur;
            const char *best = NULL;
            int used = 0;
            Glyph prev = {0};
            Glyph prev2 = {0};
            while (scan < hard) {
                Glyph glyph = text_glyph(scan);
                int w = glyph.code == '\t' ? 1 : glyph.width;
                if (scan > cur && used + w > width) {
                    break;
                }
                bool slash_cmd = prev.code == '/'
                    && (prev2.code == 0 || prev2.code == ' ');
                if (!keep_spaces && scan > cur && !slash_cmd && text_can_break(prev, glyph)) {
                    best = scan;
                }
                used += w;
                prev2 = prev;
                prev = glyph;
                scan += glyph.bytes;
            }
            const char *end = scan;
            if (scan < hard && best != NULL && best > cur) {
                end = best;
            }
            if (end == cur && scan < hard) {
                end = scan + text_glyph(scan).bytes;
            }
            const char *shown_end = end;
            if (!keep_spaces) {
                while (shown_end > cur && shown_end[-1] == ' ') {
                    shown_end--;
                }
            }
            if (screen != NULL) {
                screen_part(screen, x, y + rows, cur, (size_t)(shown_end - cur), look);
            }
            rows++;
            cur = end;
            if (!keep_spaces && cur < hard) {
                while (cur < hard && *cur == ' ') {
                    cur++;
                }
            }
        } while (cur < hard);
        p = *hard == '\n' ? hard + 1 : hard;
    }
    return rows;
}

/* Draws a labeled untrusted field with a vertical bar on every wrapped line so the text
   never looks like a label or message from Crossplay itself. */
static int draw_agree_field(Screen *screen, int x, int y, int width, const char *label,
                            int label_look, const char *value, int value_look, bool escape)
{
    int label_col = lang_english ? 9 : 6;
    const char *bar = draw_bar();
    int bar_w = width_of(bar);
    int val_x = x + label_col + bar_w + 1;
    int val_w = width - (val_x - x);
    if (val_w < 4) {
        val_x = x + bar_w + 1;
        val_w = width - (val_x - x);
    }
    Buffer shown = {0};
    if (escape) {
        escape_visible(&shown, value);
    } else if (value != NULL) {
        buffer_text(&shown, value);
    }
    const char *text = buffer_string(&shown);
    int rows = *text == '\0' ? 1
        : draw_wrapped(screen, val_x, y, val_w, text, value_look, escape);
    if (screen != NULL) {
        if (val_x > x + bar_w + 1) {
            screen_text(screen, x, y, label, label_look);
        }
        for (int r = 0; r < rows; r++) {
            screen_text(screen, val_x - bar_w - 1, y + r, bar, COLOR_LINE);
        }
    }
    buffer_free(&shown);
    return rows;
}

/* -------------------------------------------------------------------------
   First-run screen (Start)
   ------------------------------------------------------------------------- */

static void add_ai_summary(Buffer *out, const Team *team)
{
    const Ai *distinct[MAX_MEMBERS];
    size_t d = 0;
    for (size_t i = 0; i < team->count; i++) {
        const Ai *ai = team->members[i].ai;
        bool seen = false;
        for (size_t j = 0; j < d; j++) {
            seen |= distinct[j] == ai;
        }
        if (ai != NULL && !seen) {
            distinct[d++] = ai;
        }
    }
    if (d == 0 || d >= team->count) {
        return;
    }
    if (d == 1) {
        const char *name = ai_name(distinct[0]);
        if (team->count == 2) {
            buffer_format(out, T("這台電腦只有 %s，所以由它扮演兩個角色。",
                                 "This computer only has %s, so it plays both characters."), name);
        } else {
            buffer_format(out, T("這台電腦只有 %s，所以由它扮演這 %u 個角色。",
                                 "This computer only has %s, so it plays all %u characters."),
                          name, (unsigned)team->count);
        }
        return;
    }
    Buffer names = {0};
    for (size_t i = 0; i < d; i++) {
        if (i != 0) {
            buffer_text(&names, i + 1 == d ? T(" 和 ", " and ") : T("、", ", "));
        }
        buffer_text(&names, ai_name(distinct[i]));
    }
    buffer_format(out, T("這台電腦有 %s，一起扮演這 %u 個角色。",
                         "This computer has %s, playing these %u characters."),
                  names.data, (unsigned)team->count);
    buffer_free(&names);
}

static int can_color(const Member *member)
{
    return member->can == CAN_READ && lineup_risk(member) == NULL ? COLOR_SOFT : COLOR_WARN;
}

static int measure_wide_card(const Member *member)
{
    int inner = CARD_WIDTH - 4;
    int rows = 4;   /* top border, name/role, AI, blank */
    if (member->persona != NULL && *member->persona != '\0') {
        rows += draw_wrapped(NULL, 0, 0, inner, member->persona, COLOR_TEXT, false);
        rows++;     /* blank before permissions */
    }
    rows += draw_wrapped(NULL, 0, 0, inner, team_can(member), can_color(member), false);
    rows++;         /* bottom border */
    return rows;
}

static void draw_wide_card(Screen *screen, Area box, const Member *member, size_t index,
                           bool picked, int what)
{
    int look = COLOR_MEMBER + (int)(index % MAX_MEMBERS);
    screen_fill(screen, box, COLOR_BASE);
    screen_box(screen, box, picked ? COLOR_ACCENT : COLOR_LINE);
    if (picked) {
        screen_fill(screen, (Area){box.x + 1, box.y + 1, box.width - 2, 1}, COLOR_PICKED);
    }
    int tx = box.x + 2;
    int inner = box.width - 4;
    int y = box.y + 1;
    int after = screen_text(screen, tx, y, picked ? "▸ " : "● ", look | LOOK_BOLD);
    int name_room = inner - (after - tx);
    after = draw_fit(screen, after, y, name_room, member->name, look | LOOK_BOLD);
    int role_room = tx + inner - (after + 2);
    if (role_room >= 4 && member->role != NULL) {
        draw_fit(screen, after + 2, y, role_room, member->role,
                 picked ? COLOR_TEXT | LOOK_BOLD : COLOR_SOFT);
    }
    y++;
    Buffer ai_line = {0};
    buffer_text(&ai_line, ai_name(member->ai));
    if (member->model != NULL) {
        buffer_format(&ai_line, " %s", member->model);
    }
    draw_fit(screen, tx, y++, inner, ai_line.data, COLOR_DIM);
    buffer_free(&ai_line);
    y++;
    if (member->persona != NULL && *member->persona != '\0') {
        y += draw_wrapped(screen, tx, y, inner, member->persona, COLOR_TEXT, false);
        y++;
    }
    draw_wrapped(screen, tx, y, inner, team_can(member), can_color(member), false);
    screen_zone(screen, box, what);
}

static int draw_narrow_member(Screen *screen, int x, int y, int width, const Member *member,
                              size_t index, bool picked, int what)
{
    int look = COLOR_MEMBER + (int)(index % MAX_MEMBERS);
    Buffer head = {0};
    buffer_format(&head, "%s", member->name);
    Buffer meta = {0};
    if (member->role != NULL && *member->role != '\0') {
        buffer_format(&meta, "%s · %s", member->role, ai_name(member->ai));
    } else {
        buffer_text(&meta, ai_name(member->ai));
    }
    if (member->model != NULL) {
        buffer_format(&meta, " %s", member->model);
    }
    const char *can = team_can(member);
    int mark_w = width_of(picked ? "▸ " : "● ");
    int head_w = mark_w + width_of(head.data) + 2 + width_of(meta.data);
    int can_w = width_of(can);
    bool can_inline = head_w + 2 + can_w <= width;

    int can_look = can_color(member);
    int rows = 1;
    if (member->persona != NULL && *member->persona != '\0') {
        rows += draw_wrapped(NULL, 0, 0, width - 2, member->persona, COLOR_TEXT, false);
    }
    if (!can_inline) {
        rows += draw_wrapped(NULL, 0, 0, width - 2, can, can_look, false);
    }

    if (screen != NULL) {
        Area row_area = {x - 1, y, width + 2, 1};
        if (picked) {
            screen_fill(screen, row_area, COLOR_PICKED);
        }
        int after = screen_text(screen, x, y, picked ? "▸ " : "● ", look | LOOK_BOLD);
        int limit = can_inline ? x + width - can_w - 2 : x + width;
        after = draw_fit(screen, after, y, limit - after, head.data, look | LOOK_BOLD);
        if (limit - (after + 2) >= 4) {
            draw_fit(screen, after + 2, y, limit - (after + 2), meta.data,
                     picked ? COLOR_TEXT : COLOR_SOFT);
        }
        if (can_inline) {
            screen_right(screen, x + width, y, can, can_look);
        }
        int cy = y + 1;
        if (member->persona != NULL && *member->persona != '\0') {
            cy += draw_wrapped(screen, x + 2, cy, width - 2, member->persona, COLOR_TEXT, false);
        }
        if (!can_inline) {
            draw_wrapped(screen, x + 2, cy, width - 2, can, can_look, false);
        }
        screen_zone(screen, (Area){x - 1, y, width + 2, rows}, what);
    }
    buffer_free(&head);
    buffer_free(&meta);
    return rows;
}

static void add_main_ais(Buffer *out)
{
    size_t count = 0;
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ais[i].acp == NULL && ais[i].program != NULL) {
            count++;
        }
    }
    size_t seen = 0;
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ais[i].acp != NULL || ais[i].program == NULL) {
            continue;
        }
        if (seen != 0) {
            buffer_text(out, seen + 1 == count ? T(" 或 ", " or ") : T("、", ", "));
        }
        buffer_text(out, ai_name(&ais[i]));
        seen++;
    }
}

static int draw_start_header(Screen *screen, int x0, int y0, int block_w, const char *title,
                             bool compact)
{
    int y = y0;
    if (screen != NULL) {
        screen_text(screen, x0, y, "Crossplay", COLOR_ACCENT | LOOK_BOLD);
    }
    if (compact) {
        int after = x0 + width_of("Crossplay") + 3;
        if (after + width_of(title) <= x0 + block_w) {
            if (screen != NULL) {
                screen_text(screen, after, y, title, COLOR_TEXT | LOOK_BOLD);
            }
            return 1;
        }
        y++;
        y += draw_wrapped(screen, x0, y, block_w, title, COLOR_TEXT | LOOK_BOLD, false);
        return y - y0;
    }
    y += 2;
    y += draw_wrapped(screen, x0, y, block_w, title, COLOR_TEXT | LOOK_BOLD, false);
    return y - y0;
}

static int draw_me_hint(Screen *screen, int x0, int y, int block_w, const Team *team)
{
    const char *me = team->me != NULL && *team->me != '\0' ? team->me : T("使用者", "User");
    Buffer call = {0};
    buffer_format(&call, block_w >= 86
                  ? T("大家會叫你 %s，進去之後點左下角就能改。",
                      "Everybody will call you %s. Click on the name at the bottom left to "
                      "change it later.")
                  : T("大家會叫你 %s，進去之後打 /name 就能改。",
                      "Everybody will call you %s. Type /name later to change it."), me);
    int rows = draw_wrapped(screen, x0, y, block_w, call.data, COLOR_DIM, false);
    buffer_free(&call);
    return rows;
}

static int draw_empty_body(Screen *screen, int x0, int y0, int block_w, const Team *team,
                           const char *folder, bool compact)
{
    int y = y0;
    y += draw_start_header(screen, x0, y, block_w,
                           T("先創一個角色", "Make a character first"), compact);
    y += compact ? 0 : 1;

    Buffer names = {0};
    add_main_ais(&names);
    Buffer intro = {0};
    buffer_format(&intro,
                  T("這台電腦找不到 %s，所以沒有自動配一隊。",
                    "Could not find %s on this computer, so no team was made for you."),
                  buffer_string(&names));
    y += draw_wrapped(screen, x0, y, block_w, intro.data, COLOR_TEXT, false);
    y += draw_wrapped(screen, x0, y, block_w,
                      T("想用它們的話，先安裝並登入其中一家，再重新打開；"
                        "也可以直接創一個角色，用別的 AI 或自己的程式。",
                        "To use one of them, install it, sign in and open Crossplay again. "
                        "Or make a character now with another AI or your own program."),
                      COLOR_SOFT, false);
    y += compact ? 0 : 1;

    Buffer path = {0};
    int path_room = block_w > 26 ? block_w - 16 : block_w / 2;
    draw_path(&path, folder != NULL ? folder : "", path_room < 8 ? 8 : path_room);
    Buffer where = {0};
    buffer_format(&where, T("專案資料夾：%s", "Project folder: %s"), buffer_string(&path));
    y += draw_wrapped(screen, x0, y, block_w, where.data, COLOR_SOFT, false);
    y += draw_me_hint(screen, x0, y, block_w, team);

    buffer_free(&names);
    buffer_free(&intro);
    buffer_free(&path);
    buffer_free(&where);
    return y - y0;
}

/* The ready-made teams next to each other, in as many rows as they need. */
static int draw_teams(Screen *screen, int x0, int y0, int block_w, Lineup which)
{
    int x = x0;
    int y = y0;
    for (int i = 0; i < LINEUP_COUNT; i++) {
        const char *name = lineup_name((Lineup)i);
        int width = width_of(name) + 4;
        if (x > x0 && x + width > x0 + block_w) {
            x = x0;
            y++;
        }
        if (screen != NULL) {
            draw_button(screen, x, y, name, COLOR_SOFT, (Lineup)i == which, TEAM_ZONE + i);
        }
        x += width + 1;
    }
    return y - y0 + 1;
}

static int draw_start_body(Start *start, Screen *screen, int x0, int y0, int block_w,
                           const Team *team, const char *folder, bool wide, bool compact)
{
    if (team->count == 0) {
        return draw_empty_body(screen, x0, y0, block_w, team, folder, compact);
    }
    int y = y0;
    const char *title = start->switching
        ? T("換成哪一隊？", "Which team would you like?")
        : T("想做什麼？選一隊，馬上開始聊",
            "What would you like to do? Pick a team and start");
    y += draw_start_header(screen, x0, y, block_w, title, compact);
    Buffer summary = {0};
    add_ai_summary(&summary, team);
    y += draw_wrapped(screen, x0, y, block_w, buffer_string(&summary), COLOR_DIM, false);
    buffer_free(&summary);
    y += compact ? 0 : 1;
    y += draw_teams(screen, x0, y, block_w, start->which);
    y += compact ? 0 : 1;

    if (wide && team->count > 0) {
        int card_h = 8;
        for (size_t i = 0; i < team->count; i++) {
            int h = measure_wide_card(&team->members[i]);
            if (h > card_h) {
                card_h = h;
            }
        }
        int cards_y = y;
        for (size_t i = 0; i < team->count; i++) {
            if (start != NULL) {
                start->card_y[i] = cards_y - y0;
                start->card_h[i] = card_h;
            }
            if (screen != NULL) {
                int cx = x0 + (int)i * (CARD_WIDTH + CARD_GAP);
                bool picked = !start->switching && start->on_cards && start->member == i;
                int what = start->switching ? -1 : DO_ITEM + 4 + (int)i;
                draw_wide_card(screen, (Area){cx, cards_y, CARD_WIDTH, card_h},
                               &team->members[i], i, picked, what);
            }
        }
        y += card_h;
    } else if (team->count > 0) {
        int box_top = y;
        int inner_w = block_w - 4;
        int gap_rows = compact ? 0 : 1;
        int total_inner = 0;
        for (size_t i = 0; i < team->count; i++) {
            if (i != 0) {
                total_inner += gap_rows;
            }
            int h = draw_narrow_member(NULL, 0, 0, inner_w, &team->members[i], i, false, 0);
            if (start != NULL) {
                start->card_y[i] = (box_top + 1 + total_inner) - y0;
                start->card_h[i] = h;
            }
            total_inner += h;
        }
        Area box = {x0, box_top, block_w, total_inner + 2};
        if (screen != NULL) {
            screen_fill(screen, box, COLOR_BASE);
            screen_box(screen, box, !start->switching && start->on_cards
                       ? COLOR_ACCENT : COLOR_LINE);
            int cy = box_top + 1;
            for (size_t i = 0; i < team->count; i++) {
                if (i != 0) {
                    cy += gap_rows;
                }
                bool picked = !start->switching && start->on_cards && start->member == i;
                int what = start->switching ? -1 : DO_ITEM + 4 + (int)i;
                cy += draw_narrow_member(screen, x0 + 2, cy, inner_w, &team->members[i], i,
                                         picked, what);
            }
        }
        y += box.height;
    }

    y += compact ? 0 : 1;
    Buffer path = {0};
    int path_room = block_w > 26 ? block_w - 22 : block_w / 2;
    draw_path(&path, folder != NULL ? folder : "", path_room < 8 ? 8 : path_room);
    Buffer note = {0};
    buffer_format(&note, T("開始後，他們可以在 %s 裡做卡片上寫的事。",
                           "Once you start, they can do what is on the cards in %s."),
                  buffer_string(&path));
    y += draw_wrapped(screen, x0, y, block_w, note.data, COLOR_WARN, false);
    if (start->switching) {
        y += draw_wrapped(screen, x0, y, block_w,
                          T("現在的對話會收起來，原本的隊伍也會留一份在 .crossplay/old。",
                            "This chat is put away, and a copy of the old team stays in "
                            ".crossplay/old."), COLOR_SOFT, false);
    }
    bool warned = false;
    for (size_t i = 0; i < team->count; i++) {
        Buffer warn = {0};
        lineup_warning(&warn, &team->members[i]);
        if (warn.size != 0) {
            y += draw_wrapped(screen, x0, y, block_w, warn.data, COLOR_WARN, false);
            warned = true;
        }
        buffer_free(&warn);
    }
    if (warned) {
        y += draw_wrapped(screen, x0, y, block_w, start->switching
                          ? T("不放心的話，換完後可以打 /permission 改。",
                              "If you do not want that, type /permission after switching.")
                          : T("不放心的話，選「改一下」，進去之後也能打 /permission 改。",
                              "If you do not want that, choose \"Change it\", or type /permission "
                              "later."), COLOR_DIM, false);
    }
    if (!start->switching) {
        y += draw_me_hint(screen, x0, y, block_w, team);
    }

    buffer_free(&path);
    buffer_free(&note);
    return y - y0;
}

static void start_keep_visible(Start *start)
{
    if (!start->on_cards || start->count == 0 || start->page <= 0) {
        return;
    }
    int cy = start->card_y[start->member];
    int ch = start->card_h[start->member];
    if (cy < start->top) {
        start->top = cy;
    } else if (cy + ch > start->top + start->page) {
        start->top = cy + ch - start->page;
    }
    int max_top = start->content > start->page ? start->content - start->page : 0;
    if (start->top < 0) {
        start->top = 0;
    } else if (start->top > max_top) {
        start->top = max_top;
    }
}

/* Whether a row of key hints fits on one line. */
static bool hints_fit(const KeyHint *hints, size_t count, int width)
{
    int used = 0;
    for (size_t i = 0; i < count; i++) {
        used += width_of(hints[i].key) + 1 + width_of(hints[i].use);
        if (i + 1 < count) {
            used += 3;
        }
    }
    return used <= width;
}

void start_draw(Start *start, Screen *screen, const Team *team, const char *folder,
                const char *problem)
{
    start->count = team->count;
    if (start->count == 0) {
        start->on_cards = false;
        start->button = 0;
        start->member = 0;
    } else if (start->member >= start->count) {
        start->member = start->count - 1;
    }
    if (start->switching) {
        start->on_cards = false;
        if (start->button < 0 || start->button > 1) {
            start->button = 1;
        }
    } else if (start->button < 0 || start->button > 2) {
        start->button = 0;
    }
    bool wide = team->count >= 1 && team->count <= 3 && screen->width >= MAX_BLOCK + 4;
    start->cards_wide = wide;
    int block_w = wide ? MAX_BLOCK : screen->width - 4;
    if (block_w > MAX_BLOCK) {
        block_w = MAX_BLOCK;
    }
    if (block_w < 10) {
        block_w = screen->width;
    }
    int x0 = (screen->width - block_w) / 2;
    bool compact = screen->height <= 18;
    int prob_rows = problem != NULL && *problem != '\0'
        ? draw_wrapped(NULL, 0, 0, block_w, problem, COLOR_BAD, false) : 0;
    int body_rows = draw_start_body(start, NULL, x0, 0, block_w, team, folder, wide, compact);
    int footer_gap = compact ? 0 : 1;
    int hint_gap = compact ? 0 : 1;
    int bottom_rows = prob_rows + (prob_rows > 0 ? 1 : 0) + 1 + hint_gap + 1;
    int total_fit = body_rows + footer_gap + bottom_rows;
    if (!compact && total_fit > screen->height) {
        /* Switch to compact spacing before falling back to scrolling. */
        compact = true;
        body_rows = draw_start_body(start, NULL, x0, 0, block_w, team, folder, wide, compact);
        footer_gap = 0;
        hint_gap = 0;
        bottom_rows = prob_rows + (prob_rows > 0 ? 1 : 0) + 1 + 1;
        total_fit = body_rows + bottom_rows;
    }

    bool scrolls = total_fit > screen->height;
    int top_margin = scrolls ? 0 : (screen->height - total_fit) / 2;
    int scroll_row = scrolls ? 1 : 0;
    int view_h = scrolls ? screen->height - bottom_rows - scroll_row : body_rows;
    if (view_h < 1) {
        view_h = 1;
    }
    start->page = view_h;
    start->content = body_rows;
    int max_top = body_rows > view_h ? body_rows - view_h : 0;
    if (start->top > max_top) {
        start->top = max_top;
    }
    if (start->top < 0) {
        start->top = 0;
    }
    start_keep_visible(start);

    Area view_area = {0, top_margin, screen->width, view_h};
    Area before = screen_clip(screen, view_area);
    draw_start_body(start, screen, x0, top_margin - start->top, block_w, team, folder, wide,
                    compact);
    screen_clip(screen, before);

    int y = top_margin + view_h;
    if (scrolls) {
        const char *more = start->top < max_top
            ? T("↓ 還有更多內容（↑ ↓ / PgDn 捲動）", "↓ More below (↑ ↓ / PgDn to scroll)")
            : T("↑ 上面還有內容（↑ / PgUp 捲動）", "↑ More above (↑ / PgUp to scroll)");
        draw_fit(screen, x0, y++, block_w, more, COLOR_DIM);
    } else {
        y += footer_gap;
    }
    if (prob_rows > 0) {
        y += draw_wrapped(screen, x0, y, block_w, problem, COLOR_BAD, false);
        y++;
    }
    bool roomy = block_w >= 50;
    if (team->count == 0) {
        draw_button(screen, x0, y, T("創一個角色", "Make a character"),
                    COLOR_SOFT, true, DO_ITEM + 2);
        y += 1 + hint_gap;
        const KeyHint hints[] = {
            {"Enter", T("選這個", "choose"), -1},
            {"Esc", roomy ? T("離開，什麼都不會存", "leave without saving")
                          : T("離開", "leave"), DO_ITEM + 3}
        };
        draw_keys(screen, x0, y, x0 + block_w, hints, sizeof(hints) / sizeof(*hints));
        return;
    }
    if (start->switching) {
        int bx = x0;
        bx = draw_button(screen, bx, y, T("換成這一隊", "Use this team"),
                         COLOR_SOFT, start->button == 0, DO_ITEM + 0);
        draw_button(screen, bx + 2, y, T("取消", "Cancel"),
                    COLOR_SOFT, start->button == 1, DO_ITEM + 3);
        y += 1 + hint_gap;
        const KeyHint wide_hints[] = {
            {"Tab", T("換一隊", "next team"), -1},
            {"← →", T("換按鈕", "buttons"), -1},
            {"Enter", T("選這個", "choose"), -1},
            {"Esc", T("取消", "cancel"), DO_ITEM + 3}
        };
        const KeyHint narrow_hints[] = {
            {"Tab", T("換一隊", "next team"), -1},
            {"Enter", T("選這個", "choose"), -1},
            {"Esc", T("取消", "cancel"), DO_ITEM + 3}
        };
        if (hints_fit(wide_hints, sizeof(wide_hints) / sizeof(*wide_hints), block_w)) {
            draw_keys(screen, x0, y, x0 + block_w, wide_hints,
                      sizeof(wide_hints) / sizeof(*wide_hints));
        } else {
            draw_keys(screen, x0, y, x0 + block_w, narrow_hints,
                      sizeof(narrow_hints) / sizeof(*narrow_hints));
        }
        return;
    }
    int bx = x0;
    bx = draw_button(screen, bx, y, roomy ? T("用這一隊開始", "Use this team") : T("開始", "Start"),
                     COLOR_SOFT, !start->on_cards && start->button == 0, DO_ITEM + 0);
    bx = draw_button(screen, bx + 2, y, roomy ? T("改一下", "Change it") : T("改一下", "Change"),
                     COLOR_SOFT, !start->on_cards && start->button == 1, DO_ITEM + 1);
    draw_button(screen, bx + 2, y, roomy ? T("自己從頭創", "Make my own") : T("自己創", "My own"),
                COLOR_SOFT, !start->on_cards && start->button == 2, DO_ITEM + 2);
    y += 1 + hint_gap;

    if (start->on_cards) {
        const KeyHint hints[] = {
            {"Enter", T("改這個", "change this one"), -1},
            {wide ? "← →" : "↑ ↓", T("換一個", "switch"), -1},
            {"Esc", T("回按鈕", "back"), DO_ITEM + 3},
            {"Tab", T("換一隊", "next team"), -1}
        };
        draw_keys(screen, x0, y, x0 + block_w, hints, sizeof(hints) / sizeof(*hints));
    } else {
        const KeyHint wide_hints[] = {
            {"Tab", T("換一隊", "next team"), -1},
            {"← →", T("換按鈕", "buttons"), -1},
            {"Enter", T("選這個", "choose"), -1},
            {"Esc", T("離開，什麼都不會存", "leave without saving"), DO_ITEM + 3}
        };
        const KeyHint narrow_hints[] = {
            {"Tab", T("換一隊", "next team"), -1},
            {"Enter", T("選這個", "choose"), -1},
            {"Esc", T("離開", "leave"), DO_ITEM + 3}
        };
        if (roomy && hints_fit(wide_hints, sizeof(wide_hints) / sizeof(*wide_hints), block_w)) {
            draw_keys(screen, x0, y, x0 + block_w, wide_hints,
                      sizeof(wide_hints) / sizeof(*wide_hints));
        } else {
            draw_keys(screen, x0, y, x0 + block_w, narrow_hints,
                      sizeof(narrow_hints) / sizeof(*narrow_hints));
        }
    }
}

static void start_scroll(Start *start, int delta)
{
    int max_top = start->content > start->page ? start->content - start->page : 0;
    start->top += delta;
    if (start->top < 0) {
        start->top = 0;
    } else if (start->top > max_top) {
        start->top = max_top;
    }
}

static StartChoice show_team(Start *start, int which)
{
    start->which = (Lineup)which;
    start->on_cards = false;
    start->button = 0;
    start->member = 0;
    start->top = 0;
    return START_TEAM;
}

StartChoice start_key(Start *start, const Key *key)
{
    int step = start->page > 1 ? start->page - 1 : 1;
    switch (key->kind) {
    case KEY_WHEEL_UP:
        start_scroll(start, -WHEEL_ROWS);
        return START_NOTHING;
    case KEY_WHEEL_DOWN:
        start_scroll(start, WHEEL_ROWS);
        return START_NOTHING;
    case KEY_PAGE_UP:
        start_scroll(start, -step);
        return START_NOTHING;
    case KEY_PAGE_DOWN:
        start_scroll(start, step);
        return START_NOTHING;
    default:
        break;
    }

    if (start->count == 0) {
        switch (key->kind) {
        case KEY_UP:
            start_scroll(start, -1);
            return START_NOTHING;
        case KEY_DOWN:
            start_scroll(start, 1);
            return START_NOTHING;
        case KEY_ENTER:
            return START_OWN;
        case KEY_ESCAPE:
            return START_LEAVE;
        default:
            return START_NOTHING;
        }
    }

    if (key->kind == KEY_TAB || key->kind == KEY_BACKTAB) {
        int step_team = key->kind == KEY_TAB ? 1 : LINEUP_COUNT - 1;
        return show_team(start, ((int)start->which + step_team) % LINEUP_COUNT);
    }

    if (start->switching) {
        switch (key->kind) {
        case KEY_LEFT:
        case KEY_RIGHT:
            start->button = start->button == 0 ? 1 : 0;
            return START_NOTHING;
        case KEY_UP:
            start_scroll(start, -1);
            return START_NOTHING;
        case KEY_DOWN:
            start_scroll(start, 1);
            return START_NOTHING;
        case KEY_ENTER:
            return start->button == 0 ? START_BEGIN : START_LEAVE;
        case KEY_ESCAPE:
            return START_LEAVE;
        default:
            return START_NOTHING;
        }
    }

    if (!start->on_cards) {
        switch (key->kind) {
        case KEY_LEFT:
            start->button = (start->button + 2) % 3;
            return START_NOTHING;
        case KEY_RIGHT:
            start->button = (start->button + 1) % 3;
            return START_NOTHING;
        case KEY_UP:
            if (start->count > 0) {
                start->on_cards = true;
                start_keep_visible(start);
            }
            return START_NOTHING;
        case KEY_ENTER:
            if (start->button == 0) {
                return START_BEGIN;
            }
            if (start->button == 1) {
                if (start->count > 0) {
                    start->on_cards = true;
                    start_keep_visible(start);
                }
                return START_NOTHING;
            }
            return START_OWN;
        case KEY_ESCAPE:
            return START_LEAVE;
        default:
            return START_NOTHING;
        }
    }

    /* Focus is on the character cards. */
    switch (key->kind) {
    case KEY_LEFT:
        if (start->count > 0) {
            start->member = start->member > 0 ? start->member - 1 : start->count - 1;
            start_keep_visible(start);
        }
        return START_NOTHING;
    case KEY_RIGHT:
        if (start->count > 0) {
            start->member = (start->member + 1) % start->count;
            start_keep_visible(start);
        }
        return START_NOTHING;
    case KEY_UP:
        if (!start->cards_wide && start->member > 0) {
            start->member--;
            start_keep_visible(start);
        } else {
            start_scroll(start, -1);
        }
        return START_NOTHING;
    case KEY_DOWN:
        if (!start->cards_wide && start->member + 1 < start->count) {
            start->member++;
            start_keep_visible(start);
        } else {
            start->on_cards = false;
        }
        return START_NOTHING;
    case KEY_ENTER:
        return start->count > 0 ? START_CHANGE : START_NOTHING;
    case KEY_ESCAPE:
        start->on_cards = false;
        return START_NOTHING;
    default:
        return START_NOTHING;
    }
}

StartChoice start_click(Start *start, int what)
{
    if (start->count == 0) {
        if (what == DO_ITEM + 2) {
            return START_OWN;
        }
        if (what == DO_ITEM + 3) {
            return START_LEAVE;
        }
        return START_NOTHING;
    }
    if (what >= TEAM_ZONE && what < TEAM_ZONE + LINEUP_COUNT) {
        return show_team(start, what - TEAM_ZONE);
    }
    if (start->switching) {
        if (what == DO_ITEM + 0) {
            start->button = 0;
            return START_BEGIN;
        }
        if (what == DO_ITEM + 3) {
            start->button = 1;
            return START_LEAVE;
        }
        return START_NOTHING;
    }
    if (what == DO_ITEM + 0) {
        start->on_cards = false;
        start->button = 0;
        return START_BEGIN;
    }
    if (what == DO_ITEM + 1) {
        start->button = 1;
        if (start->count > 0) {
            start->on_cards = true;
            start_keep_visible(start);
        }
        return START_NOTHING;
    }
    if (what == DO_ITEM + 2) {
        start->on_cards = false;
        start->button = 2;
        return START_OWN;
    }
    if (what == DO_ITEM + 3) {
        if (start->on_cards) {
            start->on_cards = false;
            return START_NOTHING;
        }
        return START_LEAVE;
    }
    if (what >= DO_ITEM + 4 && (size_t)(what - (DO_ITEM + 4)) < start->count) {
        start->on_cards = true;
        start->member = (size_t)(what - (DO_ITEM + 4));
        start_keep_visible(start);
        return START_CHANGE;
    }
    return START_NOTHING;
}

/* -------------------------------------------------------------------------
   Consent screen for an unapproved team.ini (Agree)
   ------------------------------------------------------------------------- */

/* One of the listed ACP AIs whose executable is looked up on PATH. */
static bool is_listed_acp(const Ai *ai)
{
    return ai != NULL && ai->acp != NULL && !ai_own_command(ai);
}

static void format_acp_program(Buffer *out, const Ai *ai)
{
    char *path = process_find(ai->program);
    buffer_text(out, path != NULL ? path : ai->program);
    if (*ai->acp != '\0') {
        buffer_format(out, " %s", ai->acp);
    }
    if (path == NULL) {
        buffer_text(out, T("（這台電腦找不到）", " (not on this computer)"));
    }
    free(path);
}

static void add_common_ai(const Ai **list, size_t *count, const Ai *ai)
{
    if (!is_listed_acp(ai) || !ai->common) {
        return;
    }
    for (size_t i = 0; i < *count; i++) {
        if (list[i] == ai) {
            return;
        }
    }
    list[(*count)++] = ai;
}

static int draw_agree_body(Screen *screen, int x, int y0, int width, const Team *team)
{
    int y = y0;
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        int look = COLOR_MEMBER + (int)(i % MAX_MEMBERS);
        if (i != 0) {
            y++;
        }
        Buffer tag = {0};
        buffer_format(&tag, T("● 角色 %u", "● Character %u"), (unsigned)(i + 1));
        if (screen != NULL) {
            screen_text(screen, x, y, tag.data, look | LOOK_BOLD);
        }
        buffer_free(&tag);
        y++;

        y += draw_agree_field(screen, x + 2, y, width - 2, T("名字", "Name"), COLOR_DIM,
                              member->name, look | LOOK_BOLD, true);
        if (member->role != NULL && *member->role != '\0') {
            y += draw_agree_field(screen, x + 2, y, width - 2, T("職務", "Job"), COLOR_DIM,
                                  member->role, COLOR_TEXT, true);
        }
        Buffer ai_text = {0};
        buffer_text(&ai_text, ai_name(member->ai));
        if (member->model != NULL && *member->model != '\0') {
            buffer_text(&ai_text, " ");
            escape_visible(&ai_text, member->model);
        }
        y += draw_agree_field(screen, x + 2, y, width - 2, "AI", COLOR_DIM,
                              ai_text.data, COLOR_TEXT, false);
        buffer_free(&ai_text);

        if (is_listed_acp(member->ai)) {
            Buffer prog = {0};
            format_acp_program(&prog, member->ai);
            y += draw_agree_field(screen, x + 2, y, width - 2, T("程式", "Program"), COLOR_DIM,
                                  prog.data, COLOR_CODE, true);
            buffer_free(&prog);
        }

        bool custom = ai_own_command(member->ai);
        bool custom_acp = custom && member->ai->acp != NULL;
        int can_look = custom_acp
            ? (member->can == CAN_RUN ? COLOR_BAD | LOOK_BOLD : COLOR_WARN | LOOK_BOLD)
            : custom ? COLOR_WARN | LOOK_BOLD
            : member->can == CAN_RUN ? COLOR_BAD | LOOK_BOLD
            : member->can == CAN_EDIT ? COLOR_WARN : COLOR_SOFT;
        /* Nobody checks what this program does, so do not make it sound harmless. */
        Buffer can_text = {0};
        if (custom_acp) {
            buffer_format(&can_text,
                          T("%s。會直接執行下面的指令，Crossplay 管不到它做什麼",
                            "%s. Runs the command below, and Crossplay cannot limit what it does"),
                          team_can(member));
        } else if (custom) {
            buffer_text(&can_text,
                        T("會直接執行下面的指令，Crossplay 管不到它做什麼",
                          "runs the command below, and Crossplay cannot limit what it does"));
        } else {
            buffer_text(&can_text, team_can(member));
        }
        y += draw_agree_field(screen, x + 2, y, width - 2, T("權限", "Rights"), COLOR_DIM,
                              can_text.data, can_look, false);
        buffer_free(&can_text);

        if (member->backup != NULL) {
            Buffer backup = {0};
            buffer_text(&backup, ai_name(member->backup));
            if (member->backup_model != NULL && *member->backup_model != '\0') {
                buffer_text(&backup, " ");
                escape_visible(&backup, member->backup_model);
            }
            y += draw_agree_field(screen, x + 2, y, width - 2, T("代打", "Backup"), COLOR_DIM,
                                  backup.data, COLOR_TEXT, false);
            buffer_free(&backup);
            if (is_listed_acp(member->backup)) {
                Buffer prog = {0};
                format_acp_program(&prog, member->backup);
                y += draw_agree_field(screen, x + 2, y, width - 2, "", COLOR_DIM,
                                      prog.data, COLOR_CODE, true);
                buffer_free(&prog);
            }
        }
        if (member->command != NULL && *member->command != '\0') {
            y += draw_agree_field(screen, x + 2, y, width - 2, T("指令", "Command"),
                                  COLOR_BAD | LOOK_BOLD, member->command, COLOR_CODE, true);
        }
        if (member->persona != NULL && *member->persona != '\0') {
            y += draw_agree_field(screen, x + 2, y, width - 2, T("個性", "Style"), COLOR_DIM,
                                  member->persona, COLOR_TEXT, true);
        }
    }

    if (team->count > 0) {
        y++;
    }
    y += draw_wrapped(screen, x, y, width,
                      T("同意後，它們就能照上面寫的權限，讀寫這個資料夾或執行指令。",
                        "If you agree, they can read and write this folder or run commands, as "
                        "far as it says above."),
                      COLOR_SOFT, false);
    const Ai *common_ais[MAX_MEMBERS * 2];
    size_t common_count = 0;
    for (size_t i = 0; i < team->count; i++) {
        add_common_ai(common_ais, &common_count, team->members[i].ai);
        add_common_ai(common_ais, &common_count, team->members[i].backup);
        Buffer safe_name = {0};
        escape_visible(&safe_name, team->members[i].name);
        Member safe = team->members[i];
        safe.name = safe_name.data;
        Buffer warn = {0};
        lineup_warning(&warn, &safe);
        if (warn.size != 0) {
            y += draw_wrapped(screen, x, y, width, warn.data, COLOR_WARN, false);
        }
        buffer_free(&warn);
        buffer_free(&safe_name);
    }
    for (size_t i = 0; i < common_count; i++) {
        Buffer warn = {0};
        buffer_format(&warn,
                      T("提醒：別的工具也可能叫 %s，"
                        "請確認上面的路徑是你要的 %s。",
                        "Careful: other tools are also called %s. Check that the path above is "
                        "the %s you want."),
                      common_ais[i]->program, ai_name(common_ais[i]));
        y += draw_wrapped(screen, x, y, width, warn.data, COLOR_WARN, false);
        buffer_free(&warn);
    }
    return y - y0;
}

void agree_draw(Agree *agree, Screen *screen, const Team *team, const char *folder)
{
    int block_w = screen->width - 4;
    if (block_w > MAX_BLOCK) {
        block_w = MAX_BLOCK;
    }
    if (block_w < 10) {
        block_w = screen->width;
    }
    int x0 = (screen->width - block_w) / 2;
    bool compact = screen->height <= 18;
    int y = compact ? 0 : 1;

    /* Fixed header: title and folder path, with every control character made visible. */
    y += draw_wrapped(screen, x0, y, block_w,
                      T("這份名單裡的程式或權限，你還沒有同意過",
                        "You have not agreed to the programs or rights of this team yet"),
                      COLOR_WARN | LOOK_BOLD, false);
    Buffer path = {0};
    escape_visible(&path, folder != NULL ? folder : "");
    /* A very long path must not push the buttons out of the window. Its end says the most. */
    const char *shown = buffer_string(&path);
    int path_rows = compact ? 2 : 6;
    while (width_of(shown) > path_rows * (block_w - 1)) {
        shown += text_glyph(shown).bytes;
    }
    if (shown != buffer_string(&path)) {
        draw_fit(screen, x0, y++, block_w, T("（前面省略）", "(the start is left out)"), COLOR_DIM);
    }
    y += draw_wrapped(screen, x0, y, block_w, shown, COLOR_TEXT, true);
    buffer_free(&path);
    int head_end = y + (compact ? 0 : 1);

    /* Reserve bottom rows: on tall windows keep one fixed row between box and buttons for
       either the scroll notice or breathing room; on short windows add a row only if needed. */
    int hint_gap = compact ? 0 : 1;
    int foot_rows = (compact ? 0 : 1) + 1 + hint_gap + 1 + (compact ? 0 : 1);
    int box_avail = screen->height - head_end - foot_rows;
    int inner_w = block_w - 4;
    int content = draw_agree_body(NULL, 0, 0, inner_w, team);
    bool needs_notice = content > box_avail - 2 || agree->need_more;
    if (compact && needs_notice) {
        box_avail--;
    }
    int box_h = box_avail;
    if (content + 2 < box_h && !needs_notice) {
        box_h = content + 2;
    }
    if (box_h < 3) {
        box_h = 3;
    }
    int page = box_h - 2;
    if (page < 1) {
        page = 1;
    }

    bool resized = agree->last_width != screen->width || agree->last_height != screen->height;
    agree->last_width = screen->width;
    agree->last_height = screen->height;
    agree->page = page;
    agree->content = content;
    int max_top = content > page ? content - page : 0;
    if (agree->top > max_top) {
        agree->top = max_top;
    }
    if (agree->top < 0) {
        agree->top = 0;
    }
    if (resized) {
        agree->seen = agree->top >= max_top;
        if (agree->seen) {
            agree->need_more = false;
        }
    } else if (agree->top >= max_top) {
        agree->seen = true;
        agree->need_more = false;
    }

    Area box = {x0, head_end, block_w, box_h};
    screen_fill(screen, box, COLOR_SIDE);
    screen_box(screen, box, COLOR_LINE);
    Area inner = {box.x + 1, box.y + 1, box.width - 2, page};
    Area before = screen_clip(screen, inner);
    draw_agree_body(screen, box.x + 2, inner.y - agree->top, inner_w, team);
    screen_clip(screen, before);

    int fy = box.y + box.height;
    if (needs_notice) {
        if (!agree->seen && agree->need_more) {
            const char *msg = T("↓ 還有更多內容，看到最後才能同意",
                                "↓ More below. Scroll to the end before agreeing");
            draw_fit(screen, x0, fy, block_w, msg, COLOR_WARN | LOOK_BOLD);
            screen_zone(screen, (Area){x0, fy, block_w, 1}, DO_ITEM + 3);
        } else if (!agree->seen) {
            const char *msg = T("↓ 還有更多內容，請往下捲", "↓ More below, scroll down");
            draw_fit(screen, x0, fy, block_w, msg, COLOR_WARN);
            screen_zone(screen, (Area){x0, fy, block_w, 1}, DO_ITEM + 3);
        } else if (agree->top < max_top) {
            const char *msg = T("↓ 還有更多內容", "↓ More below");
            draw_fit(screen, x0, fy, block_w, msg, COLOR_DIM);
            screen_zone(screen, (Area){x0, fy, block_w, 1}, DO_ITEM + 3);
        }
        fy++;
    } else if (!compact) {
        fy++;
    }

    int bx = x0;
    bx = draw_button(screen, bx, fy, T("離開", "Leave"), COLOR_SOFT, !agree->yes, DO_ITEM + 0);
    draw_button(screen, bx + 2, fy, T("同意，開始聊", "Agree and start"), COLOR_TEXT,
                agree->yes, DO_ITEM + 1);
    fy += 1 + hint_gap;

    if (max_top > 0) {
        const KeyHint hints[] = {
            {"↑ ↓", T("捲動", "scroll"), -1},
            {"← →", T("換按鈕", "switch"), -1},
            {"Enter", T("確認", "confirm"), -1},
            {"Esc", T("離開", "leave"), DO_ITEM + 2},
            {"PgUp PgDn", T("換頁", "page"), -1}
        };
        draw_keys(screen, x0, fy, x0 + block_w, hints, sizeof(hints) / sizeof(*hints));
    } else {
        const KeyHint hints[] = {
            {"← →", T("換按鈕", "switch"), -1},
            {"Enter", T("確認", "confirm"), -1},
            {"Esc", T("離開", "leave"), DO_ITEM + 2}
        };
        draw_keys(screen, x0, fy, x0 + block_w, hints, sizeof(hints) / sizeof(*hints));
    }
}

static void agree_scroll(Agree *agree, int delta)
{
    int max_top = agree->content > agree->page ? agree->content - agree->page : 0;
    agree->top += delta;
    if (agree->top < 0) {
        agree->top = 0;
    } else if (agree->top > max_top) {
        agree->top = max_top;
    }
}

static AgreeChoice try_agree(Agree *agree)
{
    if (agree->seen) {
        return AGREE_YES;
    }
    int step = agree->page > 1 ? agree->page - 1 : 1;
    agree_scroll(agree, step);
    agree->need_more = true;
    return AGREE_NOTHING;
}

AgreeChoice agree_key(Agree *agree, const Key *key)
{
    int step = agree->page > 1 ? agree->page - 1 : 1;
    int max_top = agree->content > agree->page ? agree->content - agree->page : 0;
    switch (key->kind) {
    case KEY_LEFT:
    case KEY_RIGHT:
    case KEY_TAB:
    case KEY_BACKTAB:
        agree->yes = !agree->yes;
        return AGREE_NOTHING;
    case KEY_UP:
        agree_scroll(agree, -1);
        return AGREE_NOTHING;
    case KEY_DOWN:
        agree_scroll(agree, 1);
        return AGREE_NOTHING;
    case KEY_WHEEL_UP:
        agree_scroll(agree, -WHEEL_ROWS);
        return AGREE_NOTHING;
    case KEY_WHEEL_DOWN:
        agree_scroll(agree, WHEEL_ROWS);
        return AGREE_NOTHING;
    case KEY_PAGE_UP:
        agree_scroll(agree, -step);
        return AGREE_NOTHING;
    case KEY_PAGE_DOWN:
        agree_scroll(agree, step);
        return AGREE_NOTHING;
    case KEY_HOME:
        agree->top = 0;
        return AGREE_NOTHING;
    case KEY_END:
        agree->top = max_top;
        return AGREE_NOTHING;
    case KEY_ESCAPE:
        return AGREE_NO;
    case KEY_ENTER:
        return agree->yes ? try_agree(agree) : AGREE_NO;
    default:
        return AGREE_NOTHING;
    }
}

AgreeChoice agree_click(Agree *agree, int what)
{
    if (what == DO_ITEM + 0 || what == DO_ITEM + 2) {
        agree->yes = false;
        return AGREE_NO;
    }
    if (what == DO_ITEM + 1) {
        agree->yes = true;
        return try_agree(agree);
    }
    if (what == DO_ITEM + 3) {
        int step = agree->page > 1 ? agree->page - 1 : 1;
        agree_scroll(agree, step);
        return AGREE_NOTHING;
    }
    return AGREE_NOTHING;
}
