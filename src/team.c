#include "team.h"
#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const effort_words[] = {"low", "medium", "high"};
static const char *const can_words[] = {
    [CAN_READ] = "read", [CAN_EDIT] = "edit", [CAN_RUN] = "run"
};
static const char *const everyone[] = {"大家", "所有人", "all", "everyone"};

/* The parser also marks the parts that can be changed in place. A section ends at its
   last setting, before any comments that introduce the next character. */
typedef struct {
    const char *start;
    const char *end;
    const char *last_can;
} Section;

enum { KEY_AI, KEY_COMMAND, KEY_ROLE, KEY_PERSONA, KEY_CAN, KEY_EFFORT, KEY_BACKUP, MEMBER_KEYS };
static const char *const member_keys[MEMBER_KEYS] = {
    [KEY_AI] = "ai", [KEY_COMMAND] = "command", [KEY_ROLE] = "role", [KEY_PERSONA] = "persona",
    [KEY_CAN] = "can", [KEY_EFFORT] = "effort", [KEY_BACKUP] = "backup"
};

static bool same_word(const char *a, const char *b)
{
    return strlen(a) == strlen(b) && text_same(a, b, strlen(a));
}

const char *team_name_problem(const char *name)
{
    size_t length = strlen(name);
    if (length == 0) {
        return T("名字不能是空的", "A name cannot be empty");
    }
    if (length > 48) {
        return T("名字太長了，最多 16 個中文字", "This name is too long. Up to 48 letters fit, fewer if they have accents");
    }
    for (size_t i = 0; i < length;) {
        Glyph glyph = text_glyph(name + i);
        /* These would make it unclear where a mention or a line of the chat ends. */
        if (glyph.code <= 32 || glyph.code == 127 || glyph.code == 0x3000 || glyph.code == 0xff20
            || glyph.code == 0xfffd || (glyph.code < 128 && strchr("@[]`\"/", (int)glyph.code))) {
            return T("名字裡不能有空格或換行，也不能有 @ [ ] / \" ` 這些符號",
                     "A name cannot have spaces, line breaks or the symbols @ [ ] / \" `");
        }
        /* Two names must not look the same. */
        if ((glyph.code >= 128 && glyph.code < 160) || text_hidden(glyph.code)) {
            return T("名字裡有看不見的字，請重新打一次",
                     "This name has letters that cannot be seen. Please type it again");
        }
        i += (size_t)glyph.bytes;
    }
    for (size_t i = 0; i < sizeof(everyone) / sizeof(*everyone); i++) {
        if (same_word(name, everyone[i])) {
            return T("這個字是用來叫所有人的，不能當名字",
                     "This word calls everybody, so it cannot be a name");
        }
    }
    return strcmp(name, "系統") != 0 ? NULL
        : T("「系統」是聊天室自己用的，不能當名字",
            "The chat room uses 系統 for itself, so it cannot be a name");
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
        return T("這個設定重複了", "This setting is there twice");
    }
    *field = copy_text(value);
    return NULL;
}

/* Reads "codex" or "codex gpt-6-astra". */
static const char *set_ai(const Ai **ai, char **model, const char *value)
{
    if (*ai != NULL) {
        return T("這個設定重複了", "This setting is there twice");
    }
    size_t length = strcspn(value, " \t");
    char *id = copy_bytes(value, length);
    *ai = ai_find(id);
    free(id);
    if (*ai == NULL) {
        return T("不認識這個 AI。可以寫 claude、codex、agy、opencode、grok，其他家的寫法在 README",
                 "This is not a known AI. Use claude, codex, agy, opencode, grok or one of those in "
                 "the README");
    }
    value += length + strspn(value + length, " \t");
    if (*value == '-') {
        return T("模型名稱不能用 - 開頭", "The name of a model cannot start with -");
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
            return T("這裡要寫一個數字，而且不能太大", "This has to be a number that is not too big");
        }
        number = number * 10 + (unsigned)(*p - '0');
    }
    if (number < 1 || number > most) {
        return T("這裡要寫一個大於 0 的數字，而且不能太大",
                 "This has to be a number above 0 that is not too big");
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
        return T("effort 只能寫 low、medium 或 high", "effort can be low, medium or high");
    }
    if (strcmp(key, "can") == 0) {
        for (size_t i = 0; i < 3; i++) {
            if (same_word(value, can_words[i])) {
                member->can = (Can)i;
                return NULL;
            }
        }
        return T("can 只能寫 read、edit 或 run", "can has to be read, edit or run");
    }
    return T("不認識這個設定，請檢查拼字", "This setting is not known. Please check the spelling");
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
    return T("不認識這個設定。角色的設定要寫在 [名字] 下面",
             "This setting is not known. Settings of a character belong below its [name]");
}

static const char *add_member(Team *team, const char *name)
{
    if (team->count == MAX_MEMBERS) {
        return T("角色太多了，最多 8 個", "There are too many characters. Up to 8 are possible");
    }
    const char *wrong = team_name_problem(name);
    if (wrong != NULL) {
        return wrong;
    }
    if (team->me != NULL && same_word(team->me, name)) {
        return T("這是你自己的名字（上面的 me），角色要取別的名字",
                 "This is your own name (me, further up). A character needs another one");
    }
    if (team_has(team, name)) {
        return T("這個名字已經有人用了", "Somebody already has this name");
    }
    team->members[team->count++] = (Member){.name = copy_text(name), .can = CAN_READ};
    return NULL;
}

/* Checks what can only be known after the whole section was read. */
static const char *check_member(Member *member, bool can_was_set)
{
    if (member->ai == NULL) {
        return T("這個角色還沒有寫 ai = …", "This character has no line with ai = … yet");
    }
    bool own = ai_own_command(member->ai);
    if (own && (member->command == NULL || *member->command == '\0')) {
        return T("ai = custom 和 ai = acp 要再寫一行 command = 要執行的程式",
                 "ai = custom and ai = acp also need a line with command = the program to run");
    }
    if (!ai_can_work(member->ai) && can_was_set) {
        return T("custom 只能聊天，不能設定 can", "custom can only chat, so it has no setting can");
    }
    if (!own && member->command != NULL) {
        return T("command 只能和 ai = custom 或 ai = acp 一起用",
                 "command only works with ai = custom or ai = acp");
    }
    if (member->backup == member->ai
        || (member->backup != NULL && ai_own_command(member->backup))) {
        return T("backup 要寫另一個 AI，而且不能是 custom 或 acp",
                 "backup has to be another AI, and not custom or acp");
    }
    if (member->role == NULL) {
        member->role = copy_text(USUAL_ROLE);
    }
    return NULL;
}

static const char *after_line(const char *end)
{
    end += *end == '\r';
    end += *end == '\n';
    return end;
}

static char *clean_line(const char *text, size_t length)
{
    Buffer clean = {0};
    text_clean(&clean, text, length);
    size_t size = clean.size;
    const char *start = text_trim(buffer_string(&clean), &size);
    char *line = copy_bytes(start, size);
    buffer_free(&clean);
    return line;
}

static bool parse(Team *team, const char *text, Buffer *problem, Section *sections)
{
    *team = (Team){.max_turns = 12, .timeout_minutes = 15};
    if (strncmp(text, "\xef\xbb\xbf", 3) == 0) {
        text += 3;  /* Notepad may put this mark at the start of a file. */
    }
    if (sections != NULL) {
        sections[0] = (Section){.start = text, .end = text};
    }
    const char *wrong = NULL;
    unsigned line_number = 0;
    unsigned section_line = 0;
    bool can_was_set = false;
    while (wrong == NULL && *text != '\0') {
        /* A lone carriage return ends a line too. Inside of a value it would become a line
           break, and one command could pass for several members when the human agrees. */
        size_t length = strcspn(text, "\r\n");
        const char *next = after_line(text + length);
        line_number++;
        char *line = clean_line(text, length);
        size_t size = strlen(line);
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
                wrong = T("角色名字要寫成 [名字]", "The name of a character has to look like [name]");
            } else {
                size_t name_length = size - 2;
                const char *name = text_trim(line + 1, &name_length);
                char *copy = copy_bytes(name, name_length);
                wrong = add_member(team, copy);
                free(copy);
                if (sections != NULL && wrong == NULL) {
                    sections[team->count] = (Section){.start = text, .end = next};
                }
                section_line = line_number;
                can_was_set = false;
            }
        } else if (equals == NULL) {
            wrong = T("看不懂這一行，設定要寫成 名稱 = 內容",
                      "This line is not clear. A setting looks like name = value");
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
            if (sections != NULL) {
                sections[team->count].end = next;
                if (strcmp(key, "can") == 0) {
                    sections[team->count].last_can = text;
                }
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
        team->me = copy_text(T("使用者", "User"));
    }
    for (size_t i = 0; wrong == NULL && i < team->count; i++) {
        if (same_word(team->me, team->members[i].name)) {
            wrong = T("me 不能和角色同名", "me cannot be the name of a character too");
        }
    }
    if (wrong != NULL) {
        buffer_format(problem, T("第 %u 行：%s。", "line %u: %s."), line_number, wrong);
        team_free(team);
        return false;
    }
    return true;
}

bool team_parse(Team *team, const char *text, Buffer *problem)
{
    return parse(team, text, problem, NULL);
}

Member member_copy(const Member *member)
{
    Member copy = *member;
    copy.name = copy_text(member->name);
    copy.role = copy_text(member->role);
    copy.persona = copy_text(member->persona);
    copy.model = copy_text(member->model);
    copy.backup_model = copy_text(member->backup_model);
    copy.effort = copy_text(member->effort);
    copy.command = copy_text(member->command);
    return copy;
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

const char *team_can_word(Can can)
{
    return can_words[can];
}

const char *team_can(const Member *member)
{
    if (!ai_can_work(member->ai)) {
        return T("只能聊天，不會拿到檔案", "can only chat, without any files");
    }
    if (member->can == CAN_READ) {
        return T("只能看檔案", "can only read files");
    }
    if (strcmp(member->ai->id, "codex") == 0) {
        return T("可以改檔案，也能在沙箱裡執行指令",
                 "can change files and run commands in a sandbox");
    }
    return member->can == CAN_EDIT ? T("可以改檔案", "can change files")
        : T("可以改檔案，也能執行指令", "can change files and run commands");
}

const char *team_choice(Can can, bool alone)
{
    switch (can) {
    case CAN_READ: return alone ? T("只能看檔案", "only read files") : T("只能看檔案", "only read");
    case CAN_EDIT: return T("可以改檔案", "change files");
    case CAN_RUN: break;
    }
    return alone ? T("可以改檔案和執行指令", "change files and run commands")
        : T("可以改檔案和執行指令", "also run commands");
}

void team_template(Buffer *out, const char *me)
{
    buffer_format(out, T(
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
        "#            其他家的寫法在 README 的「更多 AI」\n"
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
        "#   command = ollama run gemma3:4b\n"
        "# 會說 ACP 的程式寫 ai = acp，就能和其他 AI 一樣看檔案、改檔案\n",

        "# This is the team of the chat room. Save your changes and start crossplay again.\n"
        "# A line that starts with # is a comment.\n"
        "\n"
        "# What everybody calls you\n"
        "me = %s\n"
        "# How many times the AIs may answer each other after you said something. Then they stop\n"
        "# and wait for you, so that they do not use up your quota\n"
        "max_turns = 12\n"
        "# How many minutes one answer may take\n"
        "timeout_minutes = 15\n"
        "\n"
        "# Every [name] below is a character. There can be 8. The first one leads the team and\n"
        "# usually answers when you do not @ anybody.\n"
        "# Type /add in the chat room for another character, or write one here yourself.\n"
        "#   ai       who plays it: claude, codex, agy (Antigravity), opencode or grok\n"
        "#            the README lists the others, under \"More AIs\"\n"
        "#            a model can follow, for example ai = claude sonnet\n"
        "#   role     the job\n"
        "#   persona  personality and way of speaking. The more you say, the better\n"
        "#   can      read: only read files, edit: change files, run: also run commands\n"
        "#   effort   how long to think: low, medium or high. Without it the AI decides\n"
        "#   backup   the AI that steps in when the first one has no quota or does not work\n"
        "#\n"
        "# Another program works too, if it reads text from standard input and prints the answer.\n"
        "# Such a character can only chat:\n"
        "#   [Olly]\n"
        "#   ai = custom\n"
        "#   command = ollama run gemma3:4b\n"
        "# With ai = acp, a program that speaks ACP can work with files like the other AIs\n"),
        me);
}

typedef struct {
    const char *text;
    const char *model;     /* the second part of ai and backup */
} Value;

static void member_values(Value values[MEMBER_KEYS], const Member *member)
{
    values[KEY_AI] = (Value){member->ai->id, member->model};
    values[KEY_COMMAND] = (Value){.text = member->command};
    values[KEY_ROLE] = (Value){.text = member->role};
    values[KEY_PERSONA] = (Value){.text = member->persona};
    values[KEY_CAN] = (Value){.text = ai_can_work(member->ai) ? can_words[member->can] : NULL};
    values[KEY_EFFORT] = (Value){.text = member->effort};
    values[KEY_BACKUP] = (Value){member->backup == NULL ? NULL : member->backup->id,
                                 member->backup_model};
}

static void write_value(Buffer *out, Value value)
{
    buffer_text(out, value.text);
    if (value.model != NULL) {
        buffer_format(out, " %s", value.model);
    }
}

static void write_member(Buffer *out, const Member *member, const char *newline)
{
    Value values[MEMBER_KEYS];
    member_values(values, member);
    buffer_format(out, "%s[%s]%s", newline, member->name, newline);
    for (size_t i = 0; i < MEMBER_KEYS; i++) {
        if (values[i].text != NULL) {
            buffer_format(out, "%s = ", member_keys[i]);
            write_value(out, values[i]);
            buffer_text(out, newline);
        }
    }
}

void team_write(Buffer *out, const Member *member)
{
    write_member(out, member, "\n");
}

static bool same_text(const char *a, const char *b)
{
    return a == NULL || b == NULL ? a == b : strcmp(a, b) == 0;
}

static bool same_value(Value a, Value b)
{
    return same_text(a.text, b.text) && same_text(a.model, b.model);
}

static bool same_team(const Team *a, const Team *b)
{
    if (a->count != b->count || !same_text(a->me, b->me)
        || a->max_turns != b->max_turns || a->timeout_minutes != b->timeout_minutes) {
        return false;
    }
    for (size_t i = 0; i < a->count; i++) {
        const Member *first = &a->members[i];
        const Member *second = &b->members[i];
        if (!same_text(first->name, second->name) || first->ai != second->ai
            || first->backup != second->backup || first->can != second->can
            || !same_text(first->model, second->model) || !same_text(first->role, second->role)
            || !same_text(first->persona, second->persona) || !same_text(first->effort, second->effort)
            || !same_text(first->backup_model, second->backup_model)
            || !same_text(first->command, second->command)) {
            return false;
        }
    }
    return true;
}

typedef struct {
    const char *name;                 /* a new section name, or NULL */
    const char *const *keys;
    size_t count;
    Value before[MEMBER_KEYS];
    Value after[MEMBER_KEYS];
} Changes;

static const char *line_break(const char *end)
{
    return *end != '\r' ? "\n" : end[1] == '\n' ? "\r\n" : "\r";
}

/* Keep the indentation, spaces on both sides of the value and the line ending. */
static void replace_value(Buffer *out, const char *line, const char *end, bool heading, Value value)
{
    const char *start = memchr(line, heading ? '[' : '=', (size_t)(end - line));
    if (start == NULL) {
        return;     /* the check after writing will catch this */
    }
    start++;
    while (start < end && (*start == ' ' || *start == '\t')) {
        start++;
    }
    const char *last = end;
    while (last > start && (last[-1] == ' ' || last[-1] == '\t')) {
        last--;
    }
    if (heading && last > start && last[-1] == ']') {
        last--;
        while (last > start && (last[-1] == ' ' || last[-1] == '\t')) {
            last--;
        }
    }
    buffer_add(out, line, (size_t)(start - line));
    write_value(out, value);
    buffer_add(out, last, (size_t)(end - last));
}

/* Most lines can go straight from the old file to the new one. In particular, a missing
   setting keeps its default without acquiring a line just because another setting changed. */
static void patch_section(Buffer *out, Section section, const Changes *changes, const char *newline)
{
    bool written[MEMBER_KEYS] = {false};
    bool ended = true;
    for (const char *p = section.start; p < section.end;) {
        const char *end = p + strcspn(p, "\r\n");
        const char *next = after_line(end);
        ended = next != end;
        if (ended) {
            newline = line_break(end);
        }
        char *line = clean_line(p, (size_t)(end - p));
        size_t key = changes->count;
        if (strchr("#;[", *line) == NULL) {
            size_t length = strcspn(line, "=");
            const char *start = text_trim(line, &length);
            for (size_t i = 0; i < changes->count; i++) {
                if (length == strlen(changes->keys[i]) && memcmp(start, changes->keys[i], length) == 0) {
                    key = i;
                    break;
                }
            }
        }
        if (*line == '[' && changes->name != NULL) {
            replace_value(out, p, end, true, (Value){.text = changes->name});
        } else if (key == changes->count || same_value(changes->before[key], changes->after[key])
                   || (key == KEY_CAN && p != section.last_can && changes->after[key].text != NULL)) {
            buffer_add(out, p, (size_t)(end - p));
        } else if (changes->after[key].text != NULL) {
            replace_value(out, p, end, false, changes->after[key]);
            written[key] = true;
        } else {
            /* Remove the whole line, including its line ending. For custom, remove every can. */
            end = next;
        }
        buffer_add(out, end, (size_t)(next - end));
        free(line);
        p = next;
    }
    for (size_t i = 0; i < changes->count; i++) {
        Value value = changes->after[i];
        if (!written[i] && value.text != NULL && !same_value(changes->before[i], value)) {
            if (!ended) {
                buffer_text(out, newline);
            }
            buffer_format(out, "%s = ", changes->keys[i]);
            write_value(out, value);
            if (ended) {
                buffer_text(out, newline);
            }
        }
    }
}

static void patch_settings(Buffer *out, Section section, const Team *before, const Team *after,
                           const char *newline)
{
    static const char *const keys[] = {"me", "max_turns", "timeout_minutes"};
    char turns[2][16], minutes[2][16];
    snprintf(turns[0], sizeof(turns[0]), "%u", before->max_turns);
    snprintf(turns[1], sizeof(turns[1]), "%u", after->max_turns);
    snprintf(minutes[0], sizeof(minutes[0]), "%u", before->timeout_minutes);
    snprintf(minutes[1], sizeof(minutes[1]), "%u", after->timeout_minutes);
    Changes changes = {
        .keys = keys, .count = 3,
        .before = {{.text = before->me}, {.text = turns[0]}, {.text = minutes[0]}},
        .after = {{.text = after->me}, {.text = turns[1]}, {.text = minutes[1]}}
    };
    patch_section(out, section, &changes, newline);
}

static void patch_members(Buffer *out, const char *text, const Section *sections,
                          const Team *before, const Team *after)
{
    const char *newline = line_break(text + strcspn(text, "\r\n"));
    buffer_add(out, text, (size_t)(sections[0].start - text));    /* the BOM */
    patch_settings(out, sections[0], before, after, newline);
    const char *p = sections[0].end;
    size_t kept = 0;
    for (size_t i = 0; i < before->count; i++) {
        Section section = sections[i + 1];
        const Member *old = &before->members[i];
        buffer_add(out, p, (size_t)(section.start - p));
        p = section.end;
        /* When somebody leaves, the others keep their names and order. */
        if (kept == after->count || (after->count < before->count
            && strcmp(old->name, after->members[kept].name) != 0)) {
            continue;
        }
        const Member *next = &after->members[kept++];
        Changes changes = {.keys = member_keys, .count = MEMBER_KEYS};
        if (strcmp(old->name, next->name) != 0) {
            changes.name = next->name;
        }
        member_values(changes.before, old);
        member_values(changes.after, next);
        patch_section(out, section, &changes, newline);
    }
    buffer_text(out, p);
    if (kept < after->count && out->size != 0 && !strchr("\r\n", out->data[out->size - 1])) {
        buffer_text(out, newline);
    }
    for (; kept < after->count; kept++) {
        write_member(out, &after->members[kept], newline);
    }
}

bool team_patch(Buffer *out, const Buffer *ini, const Team *before, const Team *after, Buffer *problem)
{
    Team read = {0};
    Buffer reason = {0};
    Section sections[MAX_MEMBERS + 1];
    const char *text = buffer_string(ini);
    bool match = strlen(text) == ini->size && parse(&read, text, &reason, sections)
        && same_team(&read, before);
    team_free(&read);
    buffer_free(&reason);
    if (!match) {
        buffer_text(problem, T(".crossplay/team.ini 剛剛被改過，請重新打開 crossplay。",
                               ".crossplay/team.ini just changed. Please reopen crossplay."));
        return false;
    }
    bool ok = after->me != NULL && after->count <= MAX_MEMBERS;
    for (size_t i = 0; ok && i < after->count; i++) {
        const Member *member = &after->members[i];
        ok = member->name != NULL && member->ai != NULL && (unsigned)member->can <= CAN_RUN;
    }
    /* Read the result as the next run of crossplay will. In particular, a line break or
       another setting inside a value must never change what the human agreed to. */
    Buffer result = {0};
    if (ok) {
        patch_members(&result, text, sections, before, after);
        ok = team_parse(&read, buffer_string(&result), problem) && same_team(&read, after);
        team_free(&read);
    }
    if (ok) {
        buffer_add(out, result.data, result.size);
    } else if (problem->size == 0) {
        buffer_text(problem, T("這些設定無法完整存進 team.ini，請檢查欄位。",
                               "These settings cannot be saved in team.ini. Please check the fields."));
    }
    buffer_free(&result);
    return ok;
}

static size_t at_sign(const char *text)
{
    return *text == '@' ? 1 : strncmp(text, "＠", 3) == 0 ? 3 : 0;
}

int team_mention(const Team *team, const char *text, const char *end, char before,
                 size_t *length)
{
    size_t limit = (size_t)(end - text);
    size_t at = at_sign(text);
    int found = MENTION_NOBODY;
    size_t longest = 0;
    if (at == 0 || at > limit || text_is_letter(before) || before == '.') {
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
            && !(text_is_letter(name[size - 1]) && at + size < limit && text_is_letter(text[at + size]))) {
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
