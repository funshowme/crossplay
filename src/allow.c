#include "allow.h"
#include "draw.h"
#include "lang.h"
#include "lineup.h"
#include "text.h"

#include <limits.h>
#include <string.h>

enum {
    TABLE_WIDTH = 66,
    MOST_NAME = 20,
    CAN_COUNT = CAN_RUN + 1,
    BUTTON_COUNT = 2,
    LEAST_LINES = 3,
    /* What can be clicked. */
    CLICK_LINE = DO_ITEM,
    CLICK_BUTTON = CLICK_LINE + MAX_MEMBERS + 2,
    CLICK_CHOICE = CLICK_BUTTON + BUTTON_COUNT
};

/* Crossplay cannot limit what any other program does, and who is leaving needs no rights. */
static bool has_rights(const Room *room, size_t index)
{
    const Member *member = room_member(room, index);
    return member != NULL && ai_can_work(member->ai);
}

/* What all of them may do, or CAN_COUNT when that is not the same. */
static size_t everybody(const Allow *allow, const Room *room)
{
    size_t can = CAN_COUNT;
    bool first = true;
    for (size_t i = 0; i < allow->count; i++) {
        if (has_rights(room, i)) {
            can = first || can == allow->can[i] ? allow->can[i] : CAN_COUNT;
            first = false;
        }
    }
    return can;
}

static size_t picked_can(const Allow *allow, const Room *room)
{
    return allow->line == 0 ? everybody(allow, room) : allow->can[allow->line - 1];
}

void allow_open(Allow *allow, const Room *room)
{
    allow_free(allow);
    allow->count = room->team.count;
    for (size_t i = 0; i < allow->count; i++) {
        const Member *member = room_member(room, i);
        allow->can[i] = member == NULL ? CAN_READ : member->can;
    }
}

void allow_free(Allow *allow)
{
    buffer_free(&allow->problem);
    *allow = (Allow){0};
}

static void choose(Allow *allow, const Room *room, size_t can)
{
    for (size_t i = 0; i < allow->count; i++) {
        if (can < CAN_COUNT && (allow->line == 0 || allow->line == i + 1) && has_rights(room, i)) {
            allow->can[i] = (Can)can;
        }
    }
}

AllowChoice allow_key(Allow *allow, const Room *room, KeyKind key)
{
    size_t buttons = allow->count + 1;
    size_t now = allow->line < buttons ? picked_can(allow, room) : 0;
    buffer_clear(&allow->problem);
    switch (key) {
    case KEY_ESCAPE:
    case KEY_INTERRUPT:
        return ALLOW_CANCEL;
    case KEY_ENTER:
        return allow->line == buttons && allow->button == 1 ? ALLOW_CANCEL : ALLOW_SAVE;
    case KEY_UP:
    case KEY_BACKTAB:
    case KEY_WHEEL_UP:
        allow->line = allow->line == 0 ? buttons : allow->line - 1;
        allow->button = 0;
        break;
    case KEY_DOWN:
    case KEY_TAB:
    case KEY_WHEEL_DOWN:
        allow->line = allow->line == buttons ? 0 : allow->line + 1;
        allow->button = 0;
        break;
    case KEY_LEFT:
    case KEY_RIGHT:
        if (allow->line == buttons) {
            allow->button = key == KEY_RIGHT;
        } else if (now == CAN_COUNT) {
            choose(allow, room, key == KEY_RIGHT ? CAN_RUN : CAN_READ);
        } else {
            choose(allow, room, key == KEY_RIGHT ? now + 1 : now - 1);
        }
        break;
    default:
        break;
    }
    return ALLOW_NOTHING;
}

AllowChoice allow_click(Allow *allow, const Room *room, int what)
{
    buffer_clear(&allow->problem);
    if (what >= CLICK_CHOICE) {
        choose(allow, room, (size_t)(what - CLICK_CHOICE));
    } else if (what >= CLICK_BUTTON) {
        return what == CLICK_BUTTON ? ALLOW_SAVE : ALLOW_CANCEL;
    } else if (what >= CLICK_LINE) {
        allow->line = (size_t)(what - CLICK_LINE);
        allow->button = 0;
    }
    return ALLOW_NOTHING;
}

/* Names everybody whose AI or backup may run commands unchecked, or else do more than it may.
   When there are more than "most", the others are only counted. */
static void add_risks(Buffer *out, const Allow *allow, const Room *room, bool commands,
                      size_t most)
{
    Buffer names = {0};
    size_t count = 0;
    for (size_t i = 0; i < allow->count; i++) {
        const Member *member = room_member(room, i);
        if (member == NULL) {
            continue;
        }
        Member next = *member;
        next.can = allow->can[i];
        if ((next.can == CAN_RUN) == commands && lineup_risk(&next) != NULL) {
            if (count < most) {
                buffer_format(&names, "%s%s", count == 0 ? "" : T("、", ", "), member->name);
            }
            count++;
        }
    }
    if (count != 0) {
        buffer_text(out, commands
                    ? T("提醒：執行指令前可能不會檢查，會直接改掉或刪掉檔案：",
                        "Careful: commands may run without a check and change or delete files: ")
                    : T("提醒：沒辦法保證會照這個權限做：", "Careful: nobody can guarantee this for "));
        buffer_text(out, buffer_string(&names));
        if (count > most && most == 0) {
            buffer_format(out, T("%u 位", count == 1 ? "%u character" : "%u characters"),
                          (unsigned)count);
        } else if (count > most) {
            buffer_format(out, T("等 %u 位", " and %u more"),
                          (unsigned)(lang_english ? count - most : count));
        }
        buffer_text(out, T("。", "."));
    }
    buffer_free(&names);
}

/* Writes what the human has to know, and returns how many rows that took. When that would be
   more than "most", the warnings come first, and no warning is ever missing. */
static int draw_note(const Allow *allow, Screen *screen, int x, int y, int width, const Room *room,
                     int most)
{
    if (allow->problem.size != 0) {
        return draw_words(screen, x, y, width, allow->problem.data, COLOR_BAD);
    }
    Buffer text = {0};
    Buffer commands = {0};
    Buffer others = {0};
    if (allow->line >= 1 && allow->line <= allow->count && has_rights(room, allow->line - 1)) {
        Member member = *room_member(room, allow->line - 1);
        member.can = allow->can[allow->line - 1];
        buffer_format(&text, T("%s%s。", "%s %s. "), member.name, team_can(&member));
    }
    buffer_text(&text, T("從下一次回答開始照新的權限，之後打開這個資料夾也一樣。",
                         "This counts from the next answer on, also when you open this folder "
                         "again."));
    Paragraph note[3] = {{text.data, COLOR_WARN}};
    size_t names = allow->count + 1;
    do {
        names--;
        buffer_clear(&commands);
        buffer_clear(&others);
        add_risks(&commands, allow, room, true, names);
        add_risks(&others, allow, room, false, names);
        note[1] = (Paragraph){buffer_string(&commands), COLOR_WARN};
        note[2] = (Paragraph){buffer_string(&others), COLOR_WARN};
    } while (names != 0 && draw_paragraphs(NULL, 0, 0, width, INT_MAX, note + 1, 2) > most);
    if (draw_paragraphs(NULL, 0, 0, width, INT_MAX, note, 3) > most) {
        Paragraph last = note[0];
        note[0] = note[1];
        note[1] = note[2];
        note[2] = last;
    }
    int rows = draw_paragraphs(screen, x, y, width, most, note, 3);
    buffer_free(&text);
    buffer_free(&commands);
    buffer_free(&others);
    return rows;
}

static void draw_line(const Allow *allow, Screen *screen, Area area, const Room *room, size_t line,
                      int names)
{
    bool picked = allow->line == line;
    int x = area.x + 2;
    int value = x + names + 3;
    int end = area.x + area.width - 2;
    if (picked) {
        screen_fill(screen, area, COLOR_PICKED);
    }
    screen_zone(screen, area, CLICK_LINE + (int)line);
    if (line == 0) {
        screen_text(screen, x, area.y, T("全部的人", "Everybody"),
                    picked ? COLOR_ACCENT | LOOK_BOLD : COLOR_DIM);
        bool any = false;
        for (size_t i = 0; i < allow->count; i++) {
            any |= has_rights(room, i);
        }
        if (!any) {
            draw_fit(screen, value, area.y, end - value,
                     T("由各自的指令決定", "depends on their commands"), COLOR_DIM);
            return;
        }
    } else {
        const Member *member = room_member(room, line - 1);
        int look = (COLOR_MEMBER + (int)line - 1) | LOOK_BOLD;
        screen_text(screen, x, area.y, draw_dot(), look);
        draw_fit(screen, x + 2, area.y, names - 2,
                 member == NULL ? room->team.members[line - 1].name : member->name, look);
        if (!has_rights(room, line - 1)) {
            draw_fit(screen, value, area.y, end - value,
                     member == NULL ? T("正在離開", "is leaving")
                     : T("由它的指令決定", "depends on its command"), COLOR_DIM);
            return;
        }
    }
    const char *const labels[] = {team_choice(CAN_READ, !picked), team_choice(CAN_EDIT, !picked),
                                  team_choice(CAN_RUN, !picked), T("各自不同", "not the same")};
    size_t can = line == 0 ? everybody(allow, room) : allow->can[line - 1];
    if (picked) {
        draw_choices(screen, value - 1, area.y, end, labels, CAN_COUNT, can, CLICK_CHOICE);
    } else {
        draw_fit(screen, value, area.y, end - value, labels[can], line == 0 ? COLOR_SOFT
                 : COLOR_TEXT);
    }
}

void allow_draw(const Allow *allow, Screen *screen, const Room *room)
{
    int width = screen->width - 4 < TABLE_WIDTH ? screen->width - 4 : TABLE_WIDTH;
    int inside = width - 6;
    int count = (int)allow->count + 1;
    int names = text_width(T("全部的人", "Everybody"), strlen(T("全部的人", "Everybody")));
    for (size_t i = 0; i < allow->count; i++) {
        const Member *member = room_member(room, i);
        const char *name = member == NULL ? room->team.members[i].name : member->name;
        int columns = text_width(name, strlen(name)) + 2;
        names = columns > names ? columns : names;
    }
    int most = width / 3 < MOST_NAME ? width / 3 : MOST_NAME;
    names = names < most ? names : most;

    int note = draw_note(allow, NULL, 0, 0, inside, room, INT_MAX);
    int notes = note < 2 ? 2 : note;
    int gap = 1;
    if (count + notes + 9 > screen->height) {
        gap = 0;
        notes = note;
    }
    /* In a very low window some of the notes are missing, and never all of the lines. */
    int least = count < LEAST_LINES ? count : LEAST_LINES;
    int notes_most = screen->height - least - 4 - 5 * gap;
    if (notes > notes_most) {
        notes = draw_note(allow, NULL, 0, 0, inside, room, notes_most);
        notes = notes < notes_most ? notes : notes_most;
    }
    int room_left = screen->height - notes - 4 - 5 * gap;
    int shown = count < room_left ? count : room_left;
    int height = shown + notes + 4 + 5 * gap;
    Area box = {(screen->width - width) / 2, (screen->height - height) / 2, width, height};
    draw_popup(screen, box, T("每個角色的權限", "What everybody may do"));

    int picked = (int)allow->line;
    int first = picked < shown ? 0 : picked == count ? count - shown : picked - shown + 1;
    int y = box.y + 1 + gap;
    for (int i = 0; i < shown; i++) {
        /* An empty row sets everybody apart from the single characters. */
        draw_line(allow, screen, (Area){box.x + 1, y, width - 2, 1}, room, (size_t)(first + i),
                  names);
        y += first + i == 0 ? 1 + gap : 1;
    }
    y = box.y + height - 3 - notes - 2 * gap;
    Area before = screen_clip(screen, (Area){box.x + 3, y, inside, notes});
    draw_note(allow, screen, box.x + 3, y, inside, room, notes);
    screen_clip(screen, before);
    y += notes + gap;
    bool on_buttons = allow->line == allow->count + 1;
    int x = draw_button(screen, box.x + 3, y, T("存檔", "Save"), COLOR_SOFT, allow->button == 0,
                        CLICK_BUTTON);
    draw_button(screen, x + 2, y, T("取消", "Cancel"), COLOR_SOFT, allow->button == 1,
                CLICK_BUTTON + 1);
    const KeyHint hints[] = {
        {"↑ ↓", T("換角色", "who"), -1},
        {"← →", on_buttons ? T("換按鈕", "choose") : T("換權限", "what"), -1},
        {"Enter", on_buttons ? T("確定", "confirm") : T("存檔", "save"), -1},
        {"Esc", T("取消", "cancel"), -1}
    };
    draw_keys(screen, box.x + 3, y + 1 + gap, box.x + width - 2, hints, 4);
}
