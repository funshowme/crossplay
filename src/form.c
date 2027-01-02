#include "form.h"
#include "draw.h"
#include "lang.h"
#include "lineup.h"
#include "text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum {
    FORM_WIDTH = 74,        /* wide enough for the names of four AIs and the other ways */
    LABEL_WIDTH = 8,
    NOTE_ROWS = 3,          /* the buttons stay in the same place when less is written there */
    LIST_ROWS = 8,
    LEAST_LINES = 3,
    LINE_COUNT = LINE_BUTTONS + 1,
    MAX_CHOICES = AI_COUNT + 1,
    /* What can be clicked. */
    CLICK_LINE = DO_ITEM,
    CLICK_BUTTON = CLICK_LINE + LINE_COUNT,
    CLICK_CHOICE = CLICK_BUTTON + 3,
    CLICK_LIST = CLICK_CHOICE + MAX_CHOICES
};

/* What can be chosen in one line. */
typedef struct {
    const char *labels[MAX_CHOICES];
    const Ai *ais[MAX_CHOICES];     /* NULL when it is not an AI */
    size_t count;
    size_t picked;
} Choices;

static const char *text_of(const Form *form, Line line)
{
    return buffer_string(&form->texts[line].text);
}

void form_free(Form *form)
{
    for (int i = 0; i < TEXT_LINES; i++) {
        editor_free(&form->texts[i]);
    }
    editor_free(&form->wanted);
    member_free(&form->member);
    buffer_free(&form->problem);
    *form = (Form){0};
}

static void find_ais(Form *form)
{
    form->ai_count = 0;
    for (size_t i = 0; i < AI_COUNT; i++) {
        const Ai *ai = &ais[i];
        if (ai_own_command(ai) || ai_installed(ai) || ai == form->member.ai
            || ai == form->member.backup) {
            form->ais[form->ai_count++] = ai;
        }
    }
}

void form_open(Form *form, FormKind kind, const Team *team, size_t index, const Member *member)
{
    *form = (Form){.kind = kind, .team = team, .index = index};
    if (kind == FORM_ME) {
        editor_set(&form->texts[LINE_NAME], team->me);
        return;
    }
    const char *const texts[TEXT_LINES] = {member->name, member->role, member->command,
                                           member->model, member->persona};
    for (int i = 0; i < TEXT_LINES; i++) {
        editor_set(&form->texts[i], texts[i] == NULL ? "" : texts[i]);
    }
    form->member = member_copy(member);
    form->own_backup = kind == FORM_CHANGE;
    find_ais(form);
}

void form_left(Form *form, size_t index)
{
    if (form->index > index) {
        form->index--;
    }
    form->sure = false;
    if (form->team->count == 1 && form->button == 2) {
        form->button = 1;       /* "cancel" is there now, because the last one cannot be removed */
    }
}

/* Which lines there are, from top to bottom. */
static size_t lines_of(const Form *form, Line lines[LINE_COUNT])
{
    size_t count = 0;
    lines[count++] = LINE_NAME;
    if (form->kind != FORM_ME) {
        bool works = ai_can_work(form->member.ai);
        lines[count++] = LINE_ROLE;
        lines[count++] = LINE_AI;
        if (ai_own_command(form->member.ai)) {
            lines[count++] = LINE_COMMAND;
        }
        if (works) {
            lines[count++] = LINE_MODEL;
        }
        lines[count++] = LINE_PERSONA;
        if (works) {
            lines[count++] = LINE_CAN;
        }
        lines[count++] = LINE_BACKUP;
    }
    lines[count++] = LINE_BUTTONS;
    return count;
}

static size_t buttons_of(const Form *form, FormChoice buttons[3])
{
    size_t count = 0;
    buttons[count++] = FORM_SAVE;
    if (form->kind == FORM_CHANGE && form->team->count > 1) {
        buttons[count++] = FORM_REMOVE;     /* somebody has to stay */
    }
    buttons[count++] = FORM_CANCEL;
    return count;
}

static const char *ai_label(const Ai *ai)
{
    return !ai_own_command(ai) ? ai_name(ai)
        : ai_can_work(ai) ? T("其他 AI", "other AI") : T("其他", "other");
}

/* The names are longer when the others are not next to the picked one. */
static Choices choices_of(const Form *form, Line line)
{
    Choices all = {.count = 0};
    if (line == LINE_CAN) {
        for (Can can = CAN_READ; can <= CAN_RUN; can++) {
            all.labels[all.count++] = team_choice(can, form->line != line);
        }
        all.picked = form->member.can;
        return all;
    }
    if (line == LINE_BACKUP) {
        all.labels[all.count++] = T("不用代打", "nobody");
    }
    for (size_t i = 0; i < form->ai_count; i++) {
        const Ai *ai = form->ais[i];
        if (line == LINE_BACKUP && (ai == form->member.ai || ai_own_command(ai))) {
            continue;
        }
        if (ai == (line == LINE_AI ? form->member.ai : form->member.backup)) {
            all.picked = all.count;
        }
        all.ais[all.count] = ai;
        all.labels[all.count++] = ai_label(ai);
    }
    return all;
}

static void set_backup(Form *form, const Ai *backup)
{
    if (form->member.backup != backup) {
        form->member.backup = backup;
        free(form->member.backup_model);
        form->member.backup_model = NULL;
    }
}

static void choose(Form *form, size_t number)
{
    Choices all = choices_of(form, form->line);
    Member *member = &form->member;
    if (number >= all.count || number == all.picked) {
        return;
    }
    if (form->line == LINE_BACKUP) {
        set_backup(form, all.ais[number]);
        form->own_backup = true;
        return;
    }
    if (form->line == LINE_CAN) {
        member->can = (Can)number;
    } else {
        member->ai = all.ais[number];
        editor_set(&form->texts[LINE_MODEL], "");   /* every AI has other models */
    }
    if (!form->own_backup || member->backup == member->ai) {
        /* Nobody expects that a program of their own hands the chat to a company. */
        set_backup(form, ai_own_command(member->ai) ? NULL
                   : lineup_backup(member->ai, member->can));
    }
}

/* Whether this part of a name was typed. It does not have to be the start. */
static bool has_part(const char *name, const char *part)
{
    size_t length = strlen(part);
    for (size_t left = strlen(name); left >= length; left--, name++) {
        if (text_same(name, part, length)) {
            return true;
        }
        if (left == 0) {
            break;
        }
    }
    return false;
}

/* The choices that fit to what was typed. The ways to use any other program are always there. */
static size_t find_choices(const Form *form, const Choices *all, size_t found[MAX_CHOICES])
{
    const char *wanted = buffer_string(&form->wanted.text);
    size_t count = 0;
    for (size_t i = 0; i < all->count; i++) {
        const Ai *ai = all->ais[i];
        if (has_part(all->labels[i], wanted) || (ai != NULL && has_part(ai->id, wanted))
            || (ai != NULL && ai_own_command(ai))) {
            found[count++] = i;
        }
    }
    return count;
}

static void open_list(Form *form)
{
    form->listing = true;
    editor_set(&form->wanted, "");
    form->found = choices_of(form, form->line).picked;
}

static void close_list(Form *form, bool take)
{
    Choices all = choices_of(form, form->line);
    size_t found[MAX_CHOICES];
    size_t count = find_choices(form, &all, found);
    form->listing = false;
    if (take && form->found < count) {
        choose(form, found[form->found]);
    }
}

static void list_key(Form *form, const Key *key)
{
    Choices all = choices_of(form, form->line);
    size_t found[MAX_CHOICES];
    size_t count = find_choices(form, &all, found);
    switch (key->kind) {
    case KEY_UP:
    case KEY_WHEEL_UP:
    case KEY_BACKTAB:
        form->found = form->found != 0 ? form->found - 1 : count == 0 ? 0 : count - 1;
        break;
    case KEY_DOWN:
    case KEY_WHEEL_DOWN:
    case KEY_TAB:
        form->found = form->found + 1 < count ? form->found + 1 : 0;
        break;
    case KEY_PAGE_UP:
        form->found -= form->found < LIST_ROWS ? form->found : LIST_ROWS;
        break;
    case KEY_PAGE_DOWN:
        form->found = form->found + LIST_ROWS < count ? form->found + LIST_ROWS
            : count == 0 ? 0 : count - 1;
        break;
    case KEY_ENTER:
        close_list(form, true);
        break;
    case KEY_ESCAPE:
    case KEY_INTERRUPT:
        close_list(form, false);
        break;
    case KEY_TEXT:
        if (form->wanted.text.size != 0 || *key->text != ' ') {
            editor_insert(&form->wanted, key->text, key->length);
            form->found = 0;
        }
        break;
    default:
        if (editor_key(&form->wanted, key->kind, INT_MAX)) {
            form->found = 0;
        }
        break;
    }
}

static void move(Form *form, bool down)
{
    Line lines[LINE_COUNT];
    size_t count = lines_of(form, lines);
    size_t now = 0;
    while (now + 1 < count && lines[now] != form->line) {
        now++;
    }
    form->line = lines[(now + (down ? 1 : count - 1)) % count];
    form->button = 0;
}

static FormChoice press(Form *form, FormChoice button)
{
    if (button == FORM_REMOVE && !form->sure) {
        form->sure = true;
        return FORM_NOTHING;
    }
    return button;
}

FormChoice form_key(Form *form, const Key *key, bool pasted)
{
    FormChoice buttons[3];
    size_t button_count = buttons_of(form, buttons);
    bool sure = form->sure;
    bool typing = form->line < TEXT_LINES;
    Editor *editor = typing ? &form->texts[form->line] : NULL;
    buffer_clear(&form->problem);
    form->sure = false;
    if (form->listing) {
        if (!pasted) {
            list_key(form, key);
        }
        return FORM_NOTHING;
    }
    switch (key->kind) {
    case KEY_ESCAPE:
    case KEY_INTERRUPT:
        return sure ? FORM_NOTHING : FORM_CANCEL;
    case KEY_ENTER:
    case KEY_NEW_LINE:
        if (pasted || key->kind == KEY_NEW_LINE) {
            break;          /* there is only one line to type in */
        }
        form->sure = sure;
        return press(form, form->line == LINE_BUTTONS ? buttons[form->button] : FORM_SAVE);
    case KEY_UP:
    case KEY_DOWN:
    case KEY_BACKTAB:
        move(form, key->kind == KEY_DOWN);
        return FORM_NOTHING;
    case KEY_TAB:
        if (!pasted) {
            move(form, true);
            return FORM_NOTHING;
        }
        break;
    case KEY_LEFT:
    case KEY_RIGHT:
        if (form->line == LINE_BUTTONS) {
            size_t last = button_count - 1;
            form->button = key->kind == KEY_RIGHT ? (form->button < last ? form->button + 1 : last)
                : form->button != 0 ? form->button - 1 : 0;
        } else if (!typing) {
            size_t picked = choices_of(form, form->line).picked;
            /* Before the first one there is nothing, and "choose" ignores that. */
            choose(form, key->kind == KEY_RIGHT ? picked + 1 : picked - 1);
        } else {
            editor_key(editor, key->kind, INT_MAX);
        }
        return FORM_NOTHING;
    case KEY_TEXT:
        if (typing) {
            editor_insert(editor, key->text, key->length);
        } else if (form->line == LINE_AI || form->line == LINE_BACKUP) {
            open_list(form);
            list_key(form, key);
        }
        return FORM_NOTHING;
    default:
        if (typing) {
            editor_key(editor, key->kind, INT_MAX);
        }
        return FORM_NOTHING;
    }
    if (typing && editor->caret != 0 && editor->text.data[editor->caret - 1] != ' ') {
        editor_insert(editor, " ", 1);
    }
    return FORM_NOTHING;
}

FormChoice form_click(Form *form, int what)
{
    FormChoice buttons[3];
    size_t button_count = buttons_of(form, buttons);
    bool sure = form->sure;
    buffer_clear(&form->problem);
    form->sure = false;
    if (form->listing) {
        if (what >= CLICK_LIST) {
            form->found = (size_t)(what - CLICK_LIST);
        }
        close_list(form, what >= CLICK_LIST);
    } else if (what >= CLICK_CHOICE && what < CLICK_LIST) {
        size_t number = (size_t)(what - CLICK_CHOICE);
        if (number == choices_of(form, form->line).picked && form->line != LINE_CAN) {
            open_list(form);
        }
        choose(form, number);
    } else if (what >= CLICK_BUTTON && what < CLICK_BUTTON + (int)button_count) {
        form->line = LINE_BUTTONS;
        form->button = (size_t)(what - CLICK_BUTTON);
        form->sure = sure;
        return press(form, buttons[form->button]);
    } else if (what >= CLICK_LINE && what < CLICK_LINE + LINE_BUTTONS) {
        form->line = (Line)(what - CLICK_LINE);
    }
    return FORM_NOTHING;
}

static bool same_name(const char *a, const char *b)
{
    return a != NULL && strlen(a) == strlen(b) && text_same(a, b, strlen(b));
}

static const char *wrong_name(const Form *form, const char *name)
{
    const Team *team = form->team;
    const char *wrong = team_name_problem(name);
    if (wrong == NULL && form->kind != FORM_ME && same_name(team->me, name)) {
        wrong = T("這是你自己的名字，角色要取別的名字",
                  "This is your own name, so the character needs another one");
    }
    for (size_t i = 0; wrong == NULL && i < team->count; i++) {
        if ((form->kind != FORM_CHANGE || i != form->index)
            && same_name(team->members[i].name, name)) {
            wrong = T("這個名字已經有人用了，請換一個",
                      "Somebody already has this name, please choose another one");
        }
    }
    return wrong;
}

/* In team.ini every setting has one line. Letters that cannot be seen only belong into a
   sentence, for example inside of an emoji. Names and commands must be what they look like. */
static char *clean(const Form *form, Line line)
{
    bool sentence = line == LINE_ROLE || line == LINE_PERSONA;
    Buffer text = {0};
    for (const char *typed = text_of(form, line); *typed != '\0';) {
        Glyph glyph = text_glyph(typed);
        if (glyph.code < 32 || (glyph.code >= 127 && glyph.code < 160)) {
            buffer_text(&text, " ");
        } else if (sentence || !text_hidden(glyph.code)) {
            buffer_add(&text, typed, (size_t)glyph.bytes);
        }
        typed += glyph.bytes;
    }
    size_t length = text.size;
    const char *start = text_trim(buffer_string(&text), &length);
    char *result = copy_bytes(start, length);
    buffer_free(&text);
    return result;
}

/* Empty means that the setting is not in team.ini, unless it was there before without a value. */
static char *clean_setting(const Form *form, Line line, const char *before)
{
    char *text = clean(form, line);
    if (*text == '\0' && (before == NULL || *before != '\0')) {
        free(text);
        return NULL;
    }
    return text;
}

bool form_finish(Form *form, Member *member)
{
    *member = (Member){.name = clean(form, LINE_NAME)};
    const char *wrong = wrong_name(form, member->name);
    Line line = LINE_NAME;
    if (form->kind != FORM_ME) {
        bool own = ai_own_command(form->member.ai);
        bool works = ai_can_work(form->member.ai);
        member->ai = form->member.ai;
        member->can = works ? form->member.can : CAN_READ;
        member->role = clean(form, LINE_ROLE);
        member->persona = clean_setting(form, LINE_PERSONA, form->member.persona);
        member->model = works ? clean_setting(form, LINE_MODEL, form->member.model) : NULL;
        member->command = own ? clean_setting(form, LINE_COMMAND, form->member.command) : NULL;
        member->backup = form->member.backup;
        member->backup_model = copy_text(form->member.backup_model);
        member->effort = copy_text(form->member.effort);
        if (*member->role == '\0') {
            free(member->role);
            member->role = copy_text(USUAL_ROLE);
        }
        if (wrong == NULL && own && (member->command == NULL || *member->command == '\0')) {
            wrong = T("請寫要執行的指令", "Please write the command that runs the program");
            line = LINE_COMMAND;
        } else if (wrong == NULL && member->model != NULL && *member->model == '-') {
            wrong = T("模型名稱不能用 - 開頭", "The name of a model cannot start with -");
            line = LINE_MODEL;
        }
    }
    if (wrong != NULL) {
        buffer_clear(&form->problem);
        buffer_format(&form->problem, T("%s。", "%s."), wrong);
        form->line = line;
        member_free(member);
        *member = (Member){0};
    }
    return wrong == NULL;
}

static const char *label_of(Line line)
{
    switch (line) {
    case LINE_NAME: return T("名字", "Name");
    case LINE_ROLE: return T("職務", "Job");
    case LINE_COMMAND: return T("指令", "Command");
    case LINE_MODEL: return T("模型", "Model");
    case LINE_PERSONA: return T("個性", "Style");
    case LINE_AI: return "AI";
    case LINE_CAN: return T("權限", "Rights");
    case LINE_BACKUP: return T("代打", "Backup");
    default: return "";
    }
}

/* What stands in a line while nothing is typed there. */
static void add_empty(Buffer *out, const Form *form, Line line)
{
    if (line == LINE_ROLE) {
        buffer_text(out, USUAL_ROLE);
    } else if (line == LINE_MODEL) {
        buffer_format(out, T("%s 自己的預設", "the default of %s"), ai_name(form->member.ai));
    } else if (line == LINE_PERSONA) {
        buffer_text(out, T("沒有特別設定", "nothing special"));
    } else if (line == LINE_COMMAND) {
        buffer_format(out, T("例如 %s", "for example %s"),
                      ai_can_work(form->member.ai) ? "mybot --acp" : "ollama run gemma3:4b");
    }
}

static const char *help_for(const Form *form)
{
    switch (form->line) {
    case LINE_NAME:
        return form->kind == FORM_ME
            ? T("大家會這樣叫你，之後的新專案也會用這個名字。",
                "Everybody calls you this, also in new projects.")
            : T("聊天時用 @名字 找這個角色。", "In the chat, @name calls this character.");
    case LINE_ROLE:
        return T("大家會看職務分工，例如工程師、設計師。",
                 "The others see this job, for example engineer or designer.");
    case LINE_COMMAND:
        return ai_can_work(form->member.ai)
            ? T("這個程式要會說 ACP（Agent Client Protocol）。參數也寫在這裡。",
                "The program has to speak ACP, the Agent Client Protocol. Write its options here "
                "too.")
            : T("對話會從標準輸入傳給這個程式，它印出來的字就是回答。",
                "The program gets the chat on its standard input. What it prints is the answer.");
    case LINE_MODEL:
        return T("留空就用它自己的預設。", "Leave this empty for the default.");
    case LINE_PERSONA:
        return T("怎麼說話、怎麼做事。", "How this character talks and works.");
    case LINE_AI:
        return !ai_own_command(form->member.ai)
            ? T("同一家 AI 可以扮演好幾個角色。", "One AI can play several characters.")
            : ai_can_work(form->member.ai)
            ? T("「其他 AI」是會說 ACP 的程式，可以改檔案。下一格寫它的指令。",
                "\"other AI\" is a program that speaks ACP and can change files. Its command goes "
                "into the next line.")
            : T("「其他」是只能聊天的程式。下一格寫它的指令。",
                "\"other\" is a program that can only chat. Its command goes into the next line.");
    case LINE_BACKUP:
        return T("原本的 AI 不能用的時候，由代打接手。",
                 "The backup steps in when the first AI does not work.");
    default:
        return NULL;
    }
}

/* Writes what the human has to know, and returns how many rows that took. When that would be
   more than "most", the warning comes first. */
static int draw_note(const Form *form, Screen *screen, int x, int y, int width, const char *folder,
                     int most)
{
    const Member *member = &form->member;
    Buffer text = {0};
    Buffer warning = {0};
    if (form->problem.size != 0) {
        buffer_text(&text, form->problem.data);
    } else if (form->sure) {
        buffer_format(&text, T("要讓%s離開聊天室嗎？說過的話會留著。再選一次就移除。",
                               "Should %s leave the chat room? Everything that was said stays. "
                               "Choose it again to remove."), member->name);
    } else if (form->kind != FORM_ME) {
        if (ai_own_command(member->ai)) {
            buffer_text(&text, T("存檔後會直接執行上面的指令，Crossplay 管不到它做什麼。",
                                 "Once you save, Crossplay runs the command above. It cannot limit "
                                 "what that does."));
        } else {
            Buffer path = {0};
            draw_path(&path, folder, width / 2);
            buffer_format(&text, T("存檔後，這個角色在 %s 裡%s。",
                                   "Once you save, in %s this character %s."),
                          path.data, team_can(member));
            buffer_free(&path);
        }
        Member now = *member;
        now.name = NULL;            /* it can still change */
        lineup_warning(&warning, &now);
    }
    bool bad = form->problem.size != 0 || form->sure;
    Paragraph note[] = {
        {buffer_string(&text), bad ? COLOR_BAD : COLOR_WARN}, {buffer_string(&warning), COLOR_WARN},
        {form->sure || help_for(form) == NULL ? "" : help_for(form), COLOR_DIM}
    };
    /* What is said about a command of their own is the stronger warning already. */
    if (warning.size != 0 && !ai_own_command(member->ai)
        && draw_paragraphs(NULL, 0, 0, width, INT_MAX, note, 3) > most) {
        Paragraph second = note[0];
        note[0] = note[1];
        note[1] = second;
    }
    int rows = draw_paragraphs(screen, x, y, width, most, note, 3);
    buffer_free(&text);
    buffer_free(&warning);
    return rows;
}

/* Draws a text that can be longer than the line. It moves so that the caret stays visible. */
static void draw_typed(Screen *screen, int x, int y, int width, const Editor *editor,
                       const char *empty)
{
    const char *text = buffer_string(&editor->text);
    size_t from = 0;
    while (text_width(text + from, editor->caret - from) >= width) {
        from += (size_t)text_glyph(text + from).bytes;
    }
    if (*text == '\0') {
        draw_fit(screen, x, y, width, empty, COLOR_DIM);
    }
    Area before = screen_clip(screen, (Area){x, y, width, 1});
    screen_text(screen, x, y, text + from, COLOR_TEXT);
    screen_clip(screen, before);
    screen_caret(screen, x + text_width(text + from, editor->caret - from), y);
}

static void draw_line(const Form *form, Screen *screen, Area area, Line line)
{
    bool picked = form->line == line;
    int x = area.x + 2;
    int value = x + LABEL_WIDTH;
    int end = area.x + area.width - 2;
    if (picked) {
        screen_fill(screen, area, COLOR_PICKED);
    }
    screen_zone(screen, area, CLICK_LINE + (int)line);
    screen_text(screen, x, area.y, label_of(line), picked ? COLOR_ACCENT | LOOK_BOLD : COLOR_DIM);
    if (line < TEXT_LINES) {
        const char *text = text_of(form, line);
        Buffer empty = {0};
        add_empty(&empty, form, line);
        if (picked) {
            draw_typed(screen, value, area.y, end - value, &form->texts[line],
                       buffer_string(&empty));
        } else {
            draw_fit(screen, value, area.y, end - value,
                     *text != '\0' ? text : buffer_string(&empty),
                     *text != '\0' ? COLOR_TEXT : COLOR_DIM);
        }
        buffer_free(&empty);
        return;
    }
    Choices all = choices_of(form, line);
    if (picked && form->listing) {
        draw_typed(screen, value, area.y, end - value, &form->wanted,
                   T("打字可以找一家", "type to find one"));
    } else if (picked) {
        draw_choices(screen, value - 1, area.y, end, all.labels, all.count, all.picked,
                     CLICK_CHOICE);
    } else {
        draw_fit(screen, value, area.y, end - value, all.labels[all.picked], COLOR_TEXT);
    }
}

/* All choices of a line, below it. Returns the row after them. */
static int draw_list(const Form *form, Screen *screen, int x, int y, int width, int bottom)
{
    Choices all = choices_of(form, form->line);
    size_t found[MAX_CHOICES];
    int count = (int)find_choices(form, &all, found);
    int most = bottom - y - 2 < LIST_ROWS ? bottom - y - 2 : LIST_ROWS;
    int rows = count < most ? count : most;
    int first = (int)form->found < rows ? 0 : (int)form->found - rows + 1;
    Area box = {x, y, width, (count == 0 ? 1 : rows) + 2};
    screen_fill(screen, box, COLOR_SIDE);
    screen_box(screen, box, COLOR_LINE);
    if (count == 0) {
        draw_fit(screen, x + 1 + LABEL_WIDTH, y + 1, width - 2 - LABEL_WIDTH,
                 T("找不到這個名字", "Nothing has this name"), COLOR_DIM);
    }
    for (int i = 0; i < rows; i++) {
        Area line = {x + 1, y + 1 + i, width - 2, 1};
        bool picked = first + i == (int)form->found;
        const Ai *ai = all.ais[found[first + i]];
        if (picked) {
            screen_fill(screen, line, COLOR_PICKED);
        }
        int after = draw_fit(screen, x + 1 + LABEL_WIDTH, line.y, width - 2 - LABEL_WIDTH,
                             all.labels[found[first + i]],
                             picked ? COLOR_ACCENT | LOOK_BOLD : COLOR_TEXT);
        if (ai != NULL && ai_own_command(ai)) {
            draw_fit(screen, after + 2, line.y, x + width - 2 - after - 2, ai_can_work(ai)
                     ? T("會說 ACP 的程式，自己寫指令", "speaks ACP")
                     : T("只能聊天的程式，自己寫指令", "only chats"), COLOR_DIM);
        }
        screen_zone(screen, line, CLICK_LIST + first + i);
    }
    if (count > rows) {
        Buffer place = {0};
        buffer_format(&place, " %d/%d ", (int)form->found + 1, count);
        screen_right(screen, x + width - 1, box.y + box.height - 1, place.data, COLOR_DIM);
        buffer_free(&place);
    }
    return box.y + box.height;
}

static void draw_form_keys(const Form *form, Screen *screen, int x, int y, int end)
{
    bool choice = form->line >= TEXT_LINES && form->line != LINE_BUTTONS;
    KeyHint hints[5];
    size_t count = 0;
    if (form->listing) {
        hints[count++] = (KeyHint){"Enter", T("選這個", "take this one"), -1};
        hints[count++] = (KeyHint){"↑ ↓", T("換一個", "choose"), -1};
        hints[count++] = (KeyHint){"Esc", T("關掉", "close"), -1};
        draw_keys(screen, x, y, end, hints, count);
        return;
    }
    if (form->kind != FORM_ME) {
        hints[count++] = (KeyHint){"↑ ↓", T("換一格", "line"), -1};
    }
    if (choice) {
        hints[count++] = (KeyHint){"← →", T("換選項", "choose"), -1};
        if (form->line != LINE_CAN) {
            hints[count++] = (KeyHint){T("空白鍵", "Space"), T("清單", "list"), -1};
        }
    } else if (form->line == LINE_BUTTONS) {
        hints[count++] = (KeyHint){"← →", T("換按鈕", "choose"), -1};
    }
    hints[count++] = (KeyHint){"Enter", form->line == LINE_BUTTONS ? T("確定", "confirm")
                               : T("存檔", "save"), -1};
    hints[count++] = (KeyHint){"Esc", T("取消", "cancel"), -1};
    draw_keys(screen, x, y, end, hints, count);
}

void form_draw(const Form *form, Screen *screen, const char *folder)
{
    Line lines[LINE_COUNT];
    int count = (int)lines_of(form, lines) - 1;     /* the buttons have their own place */
    int width = screen->width - 4 < FORM_WIDTH ? screen->width - 4 : FORM_WIDTH;
    int inside = width - 6;
    int note = draw_note(form, NULL, 0, 0, inside, folder, INT_MAX);
    int least = form->kind == FORM_ME ? 1 : NOTE_ROWS;
    int notes = note > least ? note : least;
    int gap = 1;
    if (count + notes + 8 > screen->height) {
        /* Without the empty rows, and if that is not enough, without some of the lines. */
        gap = 0;
        notes = note;
    }
    /* In a very low window some of the notes are missing, and never all of the lines. */
    int most = screen->height - (count < LEAST_LINES ? count : LEAST_LINES) - 4 - 4 * gap;
    if (notes > most) {
        notes = draw_note(form, NULL, 0, 0, inside, folder, most);
        notes = notes < most ? notes : most;
    }
    int room = screen->height - notes - 4 - 4 * gap;
    int shown = count < room ? count : room;
    int height = shown + notes + 4 + 4 * gap;
    Area box = {(screen->width - width) / 2, (screen->height - height) / 2, width, height};
    draw_popup(screen, box, form->kind == FORM_NEW ? T("新角色", "New character")
               : form->kind == FORM_CHANGE ? T("改角色", "Change a character")
               : T("你的名字", "Your name"));

    int picked = 0;
    while (picked < count && lines[picked] != form->line) {
        picked++;
    }
    int first = picked < shown ? 0 : picked - shown + 1;
    first = picked == count ? count - shown : first;
    int y = box.y + 1 + gap;
    for (int i = 0; i < shown; i++) {
        draw_line(form, screen, (Area){box.x + 1, y + i, width - 2, 1}, lines[first + i]);
    }
    /* An open list hides what does not fit below it, so that nothing is cut in the middle. */
    int list = 0;
    int bottom = y + shown + gap;
    int keys = bottom + notes + 2 * gap + 1;
    if (form->listing) {
        list = draw_list(form, screen, box.x + 2, y + picked - first + 1, width - 4, keys);
    }
    if (bottom >= list) {
        Area before = screen_clip(screen, (Area){box.x + 3, bottom, inside, notes});
        draw_note(form, screen, box.x + 3, bottom, inside, folder, notes);
        screen_clip(screen, before);
    }
    bottom += notes + gap;
    FormChoice buttons[3];
    size_t button_count = bottom < list ? 0 : buttons_of(form, buttons);
    int x = box.x + 3;
    for (size_t i = 0; i < button_count; i++) {
        const char *label = buttons[i] == FORM_SAVE ? T("存檔", "Save")
            : buttons[i] == FORM_CANCEL ? T("取消", "Cancel")
            : !form->sure ? T("移除", "Remove")
            : inside < 40 ? T("確定", "Yes") : T("確定移除", "Yes, remove");
        x = draw_button(screen, x, bottom, label,
                        buttons[i] == FORM_REMOVE ? COLOR_BAD : COLOR_SOFT, i == form->button,
                        CLICK_BUTTON + (int)i) + 2;
    }
    draw_form_keys(form, screen, box.x + 3, keys, box.x + width - 2);
}
