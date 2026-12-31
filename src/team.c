#include "team.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static const char *const effort_words[] = {"low", "medium", "high"};
static const char *const can_words[] = {
    [CAN_READ] = "read", [CAN_EDIT] = "edit", [CAN_RUN] = "run"
};
static const char *const everyone[] = {"大家", "所有人", "all", "everyone"};

static bool same_word(const char *a, const char *b)
{
    return strlen(a) == strlen(b) && text_same(a, b, strlen(a));
}

const char *team_name_problem(const char *name)
{
    size_t length = strlen(name);
    if (length == 0) {
        return "名字不能是空的";
    }
    if (length > 48) {
        return "名字太長了，最多 16 個中文字";
    }
    for (size_t i = 0; i < length;) {
        Glyph glyph = text_glyph(name + i);
        /* These would make it unclear where a mention or a line of the chat ends. */
        if (glyph.code <= 32 || glyph.code == 127 || glyph.code == 0x3000 || glyph.code == 0xff20
            || glyph.code == 0xfffd || (glyph.code < 128 && strchr("@[]`\"/", (int)glyph.code))) {
            return "名字裡不能有空格，也不能有 @ [ ] / \" ` 這些符號";
        }
        i += (size_t)glyph.bytes;
    }
    for (size_t i = 0; i < sizeof(everyone) / sizeof(*everyone); i++) {
        if (same_word(name, everyone[i])) {
            return "這個字是用來叫所有人的，不能當名字";
        }
    }
    return strcmp(name, "系統") == 0 ? "「系統」是聊天室自己用的，不能當名字" : NULL;
}

bool team_has(const Team *team, const char *name)
{
    bool found = team->me != NULL && same_word(team->me, name);
    for (size_t i = 0; i < team->count; i++) {
        found |= same_word(team->members[i].name, name);
    }
    return found;
}

/* Sets a text once. A second line for the same setting is most likely a mistake. */
static const char *set_once(char **field, const char *value)
{
    if (*field != NULL) {
        return "這個設定重複了";
    }
    *field = copy_text(value);
    return NULL;
}

/* Reads "codex" or "codex gpt-6-astra". */
static const char *set_ai(const Ai **ai, char **model, const char *value)
{
    if (*ai != NULL) {
        return "這個設定重複了";
    }
    size_t length = strcspn(value, " \t");
    char *id = copy_bytes(value, length);
    *ai = ai_find(id);
    free(id);
    if (*ai == NULL) {
        return "不認識這個 AI，只能寫 claude、codex、agy、opencode、grok 或 custom";
    }
    value += length + strspn(value + length, " \t");
    if (*value == '-') {
        return "模型名稱不能用 - 開頭";
    }
    if (*value != '\0') {
        *model = copy_text(value);
    }
    return NULL;
}

static const char *set_number(unsigned *field, const char *value, unsigned most)
{
    unsigned number = 0;
    for (const char *p = value; *p != '\0'; p++) {
        if (*p < '0' || *p > '9' || number > most) {
            return "這裡要寫一個數字，而且不能太大";
        }
        number = number * 10 + (unsigned)(*p - '0');
    }
    if (number < 1 || number > most) {
        return "這裡要寫一個大於 0 的數字，而且不能太大";
    }
    *field = number;
    return NULL;
}

static const char *set_member(Member *member, const char *key, const char *value)
{
    if (strcmp(key, "ai") == 0) {
        return set_ai(&member->ai, &member->model, value);
    }
    if (strcmp(key, "backup") == 0) {
        return set_ai(&member->backup, &member->backup_model, value);
    }
    if (strcmp(key, "role") == 0) {
        return set_once(&member->role, value);
    }
    if (strcmp(key, "persona") == 0) {
        return set_once(&member->persona, value);
    }
    if (strcmp(key, "command") == 0) {
        return set_once(&member->command, value);
    }
    if (strcmp(key, "effort") == 0) {
        for (size_t i = 0; i < 3; i++) {
            if (same_word(value, effort_words[i])) {
                return set_once(&member->effort, effort_words[i]);
            }
        }
        return "effort 只能寫 low、medium 或 high";
    }
    if (strcmp(key, "can") == 0) {
        for (size_t i = 0; i < 3; i++) {
            if (same_word(value, can_words[i])) {
                member->can = (Can)i;
                return NULL;
            }
        }
        return "can 只能寫 read、edit 或 run";
    }
    return "不認識這個設定，請檢查拼字";
}

static const char *set_team(Team *team, const char *key, const char *value)
{
    if (strcmp(key, "me") == 0) {
        const char *wrong = team_name_problem(value);
        return wrong == NULL ? set_once(&team->me, value) : wrong;
    }
    if (strcmp(key, "max_turns") == 0) {
        return set_number(&team->max_turns, value, 100);
    }
    if (strcmp(key, "timeout_minutes") == 0) {
        return set_number(&team->timeout_minutes, value, 600);
    }
    return "不認識這個設定。角色的設定要寫在 [名字] 下面";
}

static const char *add_member(Team *team, const char *name)
{
    if (team->count == MAX_MEMBERS) {
        return "角色太多了，最多 8 個";
    }
    const char *wrong = team_name_problem(name);
    if (wrong != NULL) {
        return wrong;
    }
    if (team_has(team, name)) {
        return "這個名字已經有人用了";
    }
    team->members[team->count++] = (Member){.name = copy_text(name), .can = CAN_READ};
    return NULL;
}

/* Checks what can only be known after the whole section was read. */
static const char *check_member(Member *member, bool can_was_set)
{
    if (member->ai == NULL) {
        return "這個角色還沒有寫 ai = …";
    }
    bool custom = member->ai->program == NULL;
    if (custom && (member->command == NULL || *member->command == '\0')) {
        return "ai = custom 要再寫一行 command = 要執行的程式";
    }
    if (custom && can_was_set) {
        return "custom 只能聊天，不能設定 can";
    }
    if (!custom && member->command != NULL) {
        return "command 只能和 ai = custom 一起用";
    }
    if (member->backup == member->ai || (member->backup != NULL && member->backup->program == NULL)) {
        return "backup 要寫另一個 AI，而且不能是 custom";
    }
    if (member->role == NULL) {
        member->role = copy_text(USUAL_ROLE);
    }
    return NULL;
}

bool team_parse(Team *team, const char *text, Buffer *problem)
{
    *team = (Team){.max_turns = 12, .timeout_minutes = 15};
    if (strncmp(text, "\xef\xbb\xbf", 3) == 0) {
        text += 3;  /* Notepad may put this mark at the start of a file. */
    }
    const char *wrong = NULL;
    unsigned line_number = 0;
    unsigned section_line = 0;
    bool can_was_set = false;
    while (wrong == NULL && *text != '\0') {
        /* A lone carriage return ends a line too. Inside of a value it would become a line
           break, and one command could pass for several members when the human agrees. */
        size_t length = strcspn(text, "\r\n");
        const char *next = text + length;
        next += *next == '\r';
        next += *next == '\n';
        line_number++;
        Buffer clean = {0};
        text_clean(&clean, text, length);
        size_t size = clean.size;
        const char *start = text_trim(buffer_string(&clean), &size);
        char *line = copy_bytes(start, size);
        buffer_free(&clean);
        char *equals = strchr(line, '=');
        if (*line == '\0' || *line == '#' || *line == ';') {
            /* An empty line or a comment. */
        } else if (*line == '[') {
            if (team->count != 0) {
                wrong = check_member(&team->members[team->count - 1], can_was_set);
            }
            if (wrong != NULL) {
                line_number = section_line;
            } else if (line[size - 1] != ']') {
                wrong = "角色名字要寫成 [名字]";
            } else {
                size_t name_length = size - 2;
                const char *name = text_trim(line + 1, &name_length);
                char *copy = copy_bytes(name, name_length);
                wrong = add_member(team, copy);
                free(copy);
                section_line = line_number;
                can_was_set = false;
            }
        } else if (equals == NULL) {
            wrong = "看不懂這一行，設定要寫成 名稱 = 內容";
        } else {
            size_t key_length = (size_t)(equals - line);
            const char *key_start = text_trim(line, &key_length);
            char *key = copy_bytes(key_start, key_length);
            const char *value = equals + 1 + strspn(equals + 1, " \t");
            if (team->count == 0) {
                wrong = set_team(team, key, value);
            } else {
                wrong = set_member(&team->members[team->count - 1], key, value);
                can_was_set |= strcmp(key, "can") == 0;
            }
            free(key);
        }
        free(line);
        text = next;
    }
    if (wrong == NULL && team->count != 0) {
        wrong = check_member(&team->members[team->count - 1], can_was_set);
        line_number = wrong == NULL ? line_number : section_line;
    }
    if (team->me == NULL) {
        team->me = copy_text("使用者");
    }
    for (size_t i = 0; wrong == NULL && i < team->count; i++) {
        if (same_word(team->me, team->members[i].name)) {
            wrong = "me 不能和角色同名";
        }
    }
    if (wrong != NULL) {
        buffer_format(problem, "第 %u 行：%s。", line_number, wrong);
        team_free(team);
        return false;
    }
    return true;
}

void member_free(Member *member)
{
    free(member->name);
    free(member->role);
    free(member->persona);
    free(member->model);
    free(member->backup_model);
    free(member->effort);
    free(member->command);
    *member = (Member){0};
}

void team_free(Team *team)
{
    for (size_t i = 0; i < team->count; i++) {
        member_free(&team->members[i]);
    }
    free(team->me);
    *team = (Team){0};
}

const char *team_can(const Member *member)
{
    if (member->ai->program == NULL) {
        return "只能聊天，看不到檔案";
    }
    if (member->can == CAN_READ) {
        return "只能看檔案";
    }
    if (strcmp(member->ai->id, "codex") == 0) {
        return "可以改檔案，也能在沙箱裡執行指令";
    }
    return member->can == CAN_EDIT ? "可以改檔案" : "可以改檔案，也能執行指令";
}

void team_template(Buffer *out, const char *me)
{
    buffer_format(out,
        "# 這是聊天室的名單。改完存檔，重新執行 crossplay 就會生效。\n"
        "# 用 # 開頭的是註解，要自己寫一行。\n"
        "\n"
        "# 大家怎麼稱呼你\n"
        "me = %s\n"
        "# 你每說一次話，AI 最多接著說幾次。到了會停下來問你，避免一直聊而用光額度\n"
        "max_turns = 12\n"
        "# 每次回答最多可以花幾分鐘\n"
        "timeout_minutes = 15\n"
        "\n"
        "# 下面每個 [名字] 是一個角色，最多 8 個。第一個是隊長，你沒有 @ 任何人時多半由隊長回答。\n"
        "# 在聊天室裡輸入 /add 可以再加角色，也可以直接寫在這裡。\n"
        "#   ai       由哪一家的 AI 扮演：claude、codex、agy（Antigravity）、opencode、grok\n"
        "#            後面可以加模型名稱，例如 ai = claude sonnet\n"
        "#   role     職務\n"
        "#   persona  個性和說話方式，寫得越清楚越像\n"
        "#   can      read 只能看檔案，edit 可以改檔案，run 可以改檔案和執行指令\n"
        "#   effort   思考多久：low、medium、high。不寫就用那個 AI 的預設\n"
        "#   backup   額度用完或不能用的時候，換哪一家的 AI 代打\n"
        "#\n"
        "# 也可以接別的程式，只要它從標準輸入讀文字、把回答印出來。這種角色只能聊天：\n"
        "#   [小歐]\n"
        "#   ai = custom\n"
        "#   command = ollama run gemma3:4b\n",
        me);
}

static void write_setting(Buffer *out, const char *key, const char *value, const char *model)
{
    if (value != NULL) {
        buffer_format(out, "%s = %s%s%s\n", key, value, model == NULL ? "" : " ",
                      model == NULL ? "" : model);
    }
}

void team_write(Buffer *out, const Member *member)
{
    bool custom = member->ai->program == NULL;
    buffer_format(out, "\n[%s]\n", member->name);
    write_setting(out, "ai", member->ai->id, member->model);
    write_setting(out, "command", member->command, NULL);
    write_setting(out, "role", member->role, NULL);
    write_setting(out, "persona", member->persona, NULL);
    write_setting(out, "can", custom ? NULL : can_words[member->can], NULL);
    write_setting(out, "effort", member->effort, NULL);
    write_setting(out, "backup", member->backup == NULL ? NULL : member->backup->id,
                  member->backup_model);
}

static size_t at_sign(const char *text)
{
    return *text == '@' ? 1 : strncmp(text, "＠", 3) == 0 ? 3 : 0;
}

static bool is_letter(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

int team_mention(const Team *team, const char *text, const char *end, char before,
                 size_t *length)
{
    size_t limit = (size_t)(end - text);
    size_t at = at_sign(text);
    int found = MENTION_NOBODY;
    size_t longest = 0;
    if (at == 0 || at > limit || is_letter(before) || before == '.') {
        return found;
    }
    /* Members come first, so their names win over the names of the AIs. */
    size_t names = team->count + 1 + sizeof(everyone) / sizeof(*everyone) + team->count * 2;
    for (size_t i = 0; i < names; i++) {
        size_t j = i;
        const char *name;
        int who;
        if (j < team->count) {
            name = team->members[j].name;
            who = (int)j;
        } else if ((j -= team->count) == 0) {
            name = team->me;
            who = MENTION_ME;
        } else if ((j -= 1) < sizeof(everyone) / sizeof(*everyone)) {
            name = everyone[j];
            who = MENTION_ALL;
        } else {
            j -= sizeof(everyone) / sizeof(*everyone);
            const Ai *ai = team->members[j / 2].ai;
            name = j % 2 == 0 ? ai->id : ai->name;
            who = (int)(j / 2);
        }
        size_t size = strlen(name);
        /* "@Bob" is not in "@Bobby". Chinese text has no spaces, so there the name just ends. */
        if (size > longest && at + size <= limit && text_same(text + at, name, size)
            && !(is_letter(name[size - 1]) && at + size < limit && is_letter(text[at + size]))) {
            longest = size;
            found = who;
        }
    }
    *length = at + longest;
    return found;
}

size_t team_mentions(const Team *team, const char *text, int speaker, size_t found[MAX_MEMBERS])
{
    size_t count = 0;
    Fence fence = {0};
    const char *p = text;
    while (*p != '\0') {
        const char *end = p + strcspn(p, "\n");
        const char *next = end + (*end == '\n');
        if (text_fence(&fence, p, end) || fence.mark != 0) {
            p = next;
            continue;
        }
        char before = '\0';
        while (p < end) {
            size_t length = 1;
            if (*p == '`') {
                size_t ticks = 0;
                size_t span = text_code(p, end, &ticks);
                length = span != 0 ? span : ticks;
            } else {
                int who = team_mention(team, p, end, before, &length);
                if (who != MENTION_NOBODY) {
                    for (size_t i = 0; i < team->count; i++) {
                        bool meant = who == MENTION_ALL || who == (int)i;
                        for (size_t j = 0; j < count; j++) {
                            meant &= found[j] != i;
                        }
                        if (meant && (int)i != speaker) {
                            found[count++] = i;
                        }
                    }
                }
            }
            p += length;
            before = p[-1];
        }
        p = next;
    }
    return count;
}
