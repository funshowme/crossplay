#include "ai.h"
#include "lang.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

enum { MAX_LISTED = 100, MAX_COMMAND = 200, MAX_ERROR = 600 };   /* the last two in columns */

static void custom_prepare(Launch *launch, const Ask *ask);

/* How the human signs in, in both languages. */
#define RUN(command) {"執行 " command, "run " command}
#define SEE_ITS_HELP {"照它的說明登入", "sign in the way it explains"}

const Ai ais[AI_COUNT] = {
    {.id = "claude", .name = "Claude", .program = "claude", .variable = "CROSSPLAY_CLAUDE",
     .login = {"執行 claude，再輸入 /login", "run claude, then type /login"},
     .guarded = true, .prepare = claude_prepare, .event = claude_event},
    {.id = "codex", .name = "Codex", .program = "codex", .variable = "CROSSPLAY_CODEX",
     .login = {"執行 codex login", "run codex login"},
     .totals = true, .guarded = true, .prepare = codex_prepare, .event = codex_event},
    {.id = "agy", .name = "Antigravity", .program = "agy", .variable = "CROSSPLAY_AGY",
     .login = {"執行一次 agy，照畫面登入", "run agy once and follow the steps"},
     .guarded = true, .no_commands = "--mode auto is not available",
     .prepare = agy_prepare, .event = agy_event},
    {.id = "opencode", .name = "OpenCode", .program = "opencode", .variable = "CROSSPLAY_OPENCODE",
     .login = {"執行 opencode auth login", "run opencode auth login"},
     .prepare = opencode_prepare, .event = opencode_event},
    {.id = "grok", .name = "Grok", .program = "grok", .variable = "CROSSPLAY_GROK",
     .login = {"執行 grok login", "run grok login"},
     .guarded = true, .prepare = grok_prepare, .event = claude_event},
    /* These speak the Agent Client Protocol (acp.c). One line for each, with the options that
       start it. */
    {.id = "amp-acp", .name = "Amp", .program = "amp-acp", .acp = "", .login = RUN("amp login")},
    {.id = "auggie", .name = "Auggie CLI", .program = "auggie", .acp = "--acp",
     .login = RUN("auggie login")},
    {.id = "autohand", .name = "Autohand Code", .program = "autohand", .acp = "--acp",
     .login = RUN("autohand --login")},
    {.id = "bob", .name = "Bob", .program = "bob", .acp = "acp", .common = true,
     .login = RUN("bob")},
    {.id = "cline", .name = "Cline", .program = "cline", .acp = "--acp",
     .login = RUN("cline auth")},
    {.id = "codebuddy-code", .name = "Codebuddy Code", .program = "codebuddy", .acp = "--acp",
     .login = RUN("codebuddy")},
    {.id = "cortex-code", .name = "Cortex Code", .program = "cortex", .acp = "acp serve",
     .common = true, .login = RUN("cortex auth login")},
    {.id = "crow-cli", .name = "crow-cli", .program = "crow-cli", .acp = "acp",
     .login = RUN("crow-cli init")},
    {.id = "cursor", .name = "Cursor", .program = "cursor-agent", .acp = "acp",
     .login = RUN("cursor-agent login")},
    {.id = "deepagents", .name = "DeepAgents", .program = "deepagents-acp", .acp = "",
     .login = SEE_ITS_HELP},
    {.id = "devin", .name = "Devin", .program = "devin", .acp = "acp",
     .login = RUN("devin auth login")},
    {.id = "dimcode", .name = "DimCode", .program = "dimcode", .acp = "acp", .login = SEE_ITS_HELP},
    {.id = "dirac", .name = "Dirac", .program = "dirac", .acp = "--acp",
     .login = RUN("dirac auth")},
    {.id = "gemini", .name = "Gemini CLI", .program = "gemini", .acp = "--acp",
     .login = RUN("gemini")},
    {.id = "github-copilot-cli", .name = "GitHub Copilot", .program = "copilot", .acp = "--acp",
     .common = true, .login = RUN("copilot login")},
    {.id = "gitlab-duo", .name = "GitLab Duo", .program = "duo", .acp = "acp", .common = true,
     .login = RUN("glab auth login")},
    {.id = "glm-acp-agent", .name = "GLM Agent", .program = "glm-acp-agent", .acp = "",
     .login = RUN("glm-acp-agent --setup")},
    {.id = "goose", .name = "goose", .program = "goose", .acp = "acp", .common = true,
     .login = RUN("goose configure")},
    {.id = "harn", .name = "Harn", .program = "harn", .acp = "serve acp", .login = SEE_ITS_HELP},
    {.id = "junie", .name = "Junie", .program = "junie", .acp = "--acp=true",
     .login = RUN("junie")},
    {.id = "kilo", .name = "Kilo", .program = "kilo", .acp = "acp", .common = true,
     .login = RUN("kilo auth")},
    {.id = "kimchi", .name = "Kimchi", .program = "kimchi", .acp = "--mode acp",
     .login = RUN("kimchi login")},
    {.id = "kimi-code", .name = "Kimi Code", .program = "kimi", .acp = "acp", .login = RUN("kimi")},
    {.id = "kiro", .name = "Kiro CLI", .program = "kiro-cli", .acp = "acp",
     .login = RUN("kiro-cli login")},
    {.id = "minimax-code", .name = "MiniMax Code", .program = "mcode", .acp = "acp", .common = true,
     .login = RUN("mcode login")},
    {.id = "minion-code", .name = "Minion Code", .program = "minion-code", .acp = "acp",
     .login = SEE_ITS_HELP},
    {.id = "mistral-vibe", .name = "Mistral Vibe", .program = "vibe-acp", .acp = "",
     .login = RUN("vibe")},
    {.id = "muse-code", .name = "Muse Code", .program = "muse", .acp = "acp", .common = true,
     .login = RUN("muse")},
    {.id = "nova", .name = "Nova", .program = "nova", .acp = "acp", .common = true,
     .login = RUN("nova setup")},
    {.id = "pi-acp", .name = "pi ACP", .program = "pi-acp", .acp = "", .login = SEE_ITS_HELP},
    {.id = "poolside", .name = "Poolside", .program = "pool", .acp = "acp", .common = true,
     .login = RUN("pool login")},
    {.id = "qwen-code", .name = "Qwen Code", .program = "qwen", .acp = "--acp",
     .login = RUN("qwen")},
    {.id = "stakpak", .name = "Stakpak", .program = "stakpak", .acp = "acp",
     .login = RUN("stakpak auth login")},
    /* Any other program, which the human writes the command for. The first one speaks ACP too. */
    {.id = "acp", .name = "自訂的 AI", .acp = "", .login = SEE_ITS_HELP},
    {.id = "custom", .name = "自訂程式", .login = SEE_ITS_HELP, .prepare = custom_prepare}
};

const Ai *ai_find(const char *id)
{
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (text_same(id, ais[i].id, strlen(id) + 1) || text_same(id, ais[i].name, strlen(id) + 1)) {
            return &ais[i];
        }
    }
    return NULL;
}

const char *ai_name(const Ai *ai)
{
    return ai->program != NULL ? ai->name
        : ai->acp != NULL ? T("自訂的 AI", "Custom AI") : T("自訂程式", "Custom program");
}

bool ai_own_command(const Ai *ai)
{
    return ai->program == NULL;
}

bool ai_can_work(const Ai *ai)
{
    return ai->program != NULL || ai->acp != NULL;
}

const char *ai_login(const Ai *ai)
{
    return ai->login[lang_english];
}

static char *program_of(const Ai *ai)
{
    char *program = ai->variable == NULL ? NULL : process_getenv(ai->variable);
    return program == NULL ? copy_text(ai->program) : program;
}

bool ai_installed(const Ai *ai)
{
    if (ai->program == NULL) {
        return false;
    }
    char *program = program_of(ai);
    char *path = process_find(program);
    bool installed = path != NULL;
    free(program);
    free(path);
    return installed;
}

void launch_add(Launch *launch, const char *argument)
{
    /* The last place stays NULL, which marks the end of the list. */
    if (launch->count + 1 < sizeof(launch->args) / sizeof(*launch->args)) {
        launch->args[launch->count++] = copy_text(argument);
    }
}

/* Splits a command string at spaces. Quotes keep a part with spaces together. */
static void split_command(Launch *launch, const char *command)
{
    const char *p = command == NULL ? "" : command;
    while (*(p += strspn(p, " \t")) != '\0') {
        const char *end = *p == '"' ? strchr(p + 1, '"') : NULL;
        size_t length = end != NULL ? (size_t)(end - p - 1) : strcspn(p, " \t");
        const char *start = end != NULL ? p + 1 : p;
        char *part = copy_bytes(start, length);
        launch_add(launch, part);
        free(part);
        p = end != NULL ? end + 1 : p + length;
    }
}

void launch_ask(Launch *launch, const Ai *ai, const Ask *ask)
{
    *launch = (Launch){0};
    if (ai->program != NULL) {
        char *program = program_of(ai);
        launch_add(launch, program);
        free(program);
    }
    if (ai->acp != NULL) {
        if (ai->program == NULL) {
            split_command(launch, ask->command);
            if (launch->count == 0) {
                return;
            }
        }
        split_command(launch, ai->acp);
        return;
    }
    if (ai->prepare != NULL) {
        ai->prepare(launch, ask);
    }
}

void launch_free(Launch *launch)
{
    for (size_t i = 0; i < launch->count; i++) {
        free(launch->args[i]);
    }
    buffer_free(&launch->input);
    *launch = (Launch){0};
}

static void custom_prepare(Launch *launch, const Ask *ask)
{
    split_command(launch, ask->command);
    buffer_text(&launch->input, ask->prompt);
}

char *ai_session(const Ai *ai, Json id)
{
    char *text = json_string(id);
    /* ACP sends it as JSON. */
    if (ai != NULL && ai->acp != NULL && text != NULL && *text != '\0') {
        return text;
    }
    /* To the others it comes back as an argument later, so it must not look like an option. */
    const char letters[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-";
    if (text != NULL && *text != '\0' && *text != '-' && strlen(text) <= 128
        && text[strspn(text, letters)] == '\0') {
        return text;
    }
    free(text);
    return NULL;
}

Tokens tokens_read(Json input, Json output)
{
    Tokens tokens = {0};
    if (!json_uint64(input, &tokens.input) || !json_uint64(output, &tokens.output)) {
        return (Tokens){0};
    }
    tokens.known = true;
    return tokens;
}

static bool add_count(uint64_t *total, uint64_t count)
{
    if (count > UINT64_MAX - *total) {
        return false;
    }
    *total += count;
    return true;
}

bool tokens_add_optional(uint64_t *total, Json value)
{
    uint64_t count;
    return value.begin == NULL || *value.begin == 'n' || (json_uint64(value, &count) && add_count(total, count));
}

Tokens tokens_sum(Tokens first, Tokens second)
{
    if (!first.known || !second.known || !add_count(&first.input, second.input)
        || !add_count(&first.output, second.output)) {
        return (Tokens){0};
    }
    return first;
}

Tokens tokens_rest(Tokens total, Tokens earlier)
{
    if (!total.known || !earlier.known || total.input < earlier.input
        || total.output < earlier.output) {
        return (Tokens){0};
    }
    return (Tokens){total.input - earlier.input, total.output - earlier.output, true};
}

void reply_session(Reply *reply, Json id)
{
    char *session = ai_session(NULL, id);
    if (session != NULL) {
        free(reply->session);
        reply->session = session;
    }
}

/* Links to local files only work inside the app of that AI. Keep the name alone. */
static void add_without_file_links(Buffer *out, const char *text)
{
    const char *p = text;
    for (const char *link; (link = strstr(p, "](file:")) != NULL;) {
        const char *start = link;
        while (start > p && *start != '[' && *start != '\n') {
            start--;
        }
        const char *end = strchr(link, ')');
        if (*start != '[' || end == NULL) {
            buffer_add(out, p, (size_t)(link - p) + 2);
            p = link + 2;
            continue;
        }
        buffer_add(out, p, (size_t)(start - p));
        buffer_add(out, start + 1, (size_t)(link - start) - 1);
        p = end + 1;
    }
    buffer_text(out, p);
}

static void put_text(Reply *reply, Json value, bool replace)
{
    char *text = json_string(value);
    if (text == NULL) {
        return;
    }
    Buffer clean = {0};
    text_clean(&clean, text, strlen(text));
    size_t length = clean.size;
    const char *trimmed = text_trim(buffer_string(&clean), &length);
    char *body = copy_bytes(trimmed, length);
    if (replace) {
        buffer_clear(&reply->text);
    } else if (reply->text.size != 0 && length != 0) {
        buffer_text(&reply->text, "\n");
    }
    add_without_file_links(&reply->text, body);
    free(body);
    free(text);
    buffer_free(&clean);
}

void reply_text(Reply *reply, Json value)
{
    put_text(reply, value, true);
}

void reply_add_text(Reply *reply, Json value)
{
    put_text(reply, value, false);
}

void reply_doing(Reply *reply)
{
    buffer_clear(&reply->status);
    if (reply->doing.count != 0) {
        buffer_text(&reply->status, reply->doing.items[reply->doing.count - 1]);
    }
}

void reply_status(Reply *reply, const char *action, const char *target, ToolState state)
{
    if (target == NULL || *target == '\0') {
        return;
    }
    Buffer status = {0};
    buffer_format(&status, "%s%s%s", action, *action != '\0' ? " " : "", target);
    if (state == TOOL_STARTED) {
        if (reply->doing.count < MAX_LISTED) {
            list_add(&reply->doing, status.data);
        }
    } else {
        list_remove(&reply->doing, status.data);
    }
    reply_doing(reply);
    buffer_free(&status);
}

void reply_remark(Reply *reply, Json value)
{
    char *text = json_string(value);
    if (text != NULL) {
        Buffer clean = {0};
        text_clean(&clean, text, strlen(text));
        size_t length = clean.size;
        const char *trimmed = text_trim(buffer_string(&clean), &length);
        if (length != 0) {
            buffer_clear(&reply->status);
            buffer_add(&reply->status, trimmed, length);
        }
        buffer_free(&clean);
    }
    free(text);
}

static const char *without_dot(const char *path)
{
    while (path[0] == '.' && path[1] == '/' && path[2] != '\0') {
        path += 2;
    }
    return path;
}

/* C:\project\src\main.c inside C:\project becomes src/main.c */
void add_short_path(Buffer *out, const char *folder, const char *path)
{
    size_t length = folder == NULL ? 0 : strlen(folder);
    size_t i = 0;
    while (i < length) {
        char a = folder[i] == '\\' ? '/' : folder[i];
        char b = path[i] == '\\' ? '/' : path[i];
#ifdef _WIN32
        if (!text_same(&a, &b, 1)) {
#else
        if (a != b) {
#endif
            break;
        }
        i++;
    }
    bool inside = length != 0 && i == length && (path[i] == '/' || path[i] == '\\');
    path += inside ? i + 1 : 0;
#ifdef _WIN32
    static const char slashes[] = "/\\";
#else
    static const char slashes[] = "/";
#endif
    Buffer clean = {0};
    buffer_text(&clean, "");
    while (*path != '\0') {
        size_t size = strcspn(path, slashes);
        size_t start = clean.size;
        text_clean(&clean, path, size);
        size_t left = clean.size - start;
        text_trim(clean.data + start, &left);
        if (size != 0 && left == 0) {
            /* Even a name made only of spaces must be visible. */
            clean.size = start;
            buffer_text(&clean, "\xef\xbf\xbd");
        }
        path += size;
        if (*path != '\0') {
            buffer_text(&clean, "/");
            path++;
        }
    }
    text_fit(out, without_dot(clean.data), MAX_COMMAND);
    buffer_free(&clean);
}

bool has_short_path(const List *paths, const char *name)
{
    name = without_dot(name);
    for (size_t i = 0; i < paths->count; i++) {
        const char *path = without_dot(paths->items[i]);
#ifdef _WIN32
        if (text_same(path, name, strlen(name) + 1)) {
#else
        if (strcmp(path, name) == 0) {
#endif
            return true;
        }
    }
    return false;
}

static void add_to(List *list, const char *text)
{
    if (*text != '\0' && list->count < MAX_LISTED && !has_short_path(list, text)) {
        list_add(list, text);
    }
}

void reply_read(Reply *reply, const char *path, ToolState state)
{
    Buffer name = {0};
    add_short_path(&name, reply->folder, path);
    reply_status(reply, T("正在讀取", "reading"), buffer_string(&name), state);
    if (state == TOOL_DONE) {
        add_to(&reply->read, buffer_string(&name));
    }
    buffer_free(&name);
}

void reply_changed(Reply *reply, const char *path, ToolState state)
{
    Buffer name = {0};
    add_short_path(&name, reply->folder, path);
    reply_status(reply, T("正在修改", "changing"), buffer_string(&name), state);
    reply->acted = true;
    if (state == TOOL_DONE) {
        add_to(&reply->changed, buffer_string(&name));
    }
    buffer_free(&name);
}

static const char *const failed_marks[] = {"（沒有成功）", " (failed)"};

size_t ran_failed(const char *command)
{
    size_t length = strlen(command);
    for (size_t i = 0; i < 2; i++) {
        size_t size = strlen(failed_marks[i]);
        if (length >= size && strcmp(command + length - size, failed_marks[i]) == 0) {
            return size;
        }
    }
    return 0;
}

/* The last one in the list is what people see, so it has to be the newest command. */
static void add_newest(List *list, const char *text)
{
    if (!list_remove(list, text) && list->count == MAX_LISTED) {
        free(list->items[0]);
        list->count--;
        memmove(list->items, list->items + 1, list->count * sizeof(*list->items));
    }
    list_add(list, text);
}

void reply_ran(Reply *reply, const char *command, ToolState state)
{
    Buffer clean = {0};
    Buffer line = {0};
    text_clean(&clean, command, strlen(command));
    text_fit(&line, buffer_string(&clean), MAX_COMMAND);
    reply_status(reply, T("正在執行", "running"), buffer_string(&line), state);
    reply->acted = true;
    reply->command_started = !reply->no_commands;
    if (state == TOOL_FAILED) {
        if (line.size == 0) {
            buffer_text(&line, T("（沒有名稱的指令）", "(unnamed command)"));
        }
        buffer_text(&line, T(failed_marks[0], failed_marks[1]));
    }
    if (state != TOOL_STARTED && line.size != 0) {
        add_newest(&reply->ran, line.data);
    }
    buffer_free(&clean);
    buffer_free(&line);
}

typedef enum { ACT_READ, ACT_LIST, ACT_SEARCH, ACT_CHANGE, ACT_RUN } Act;

/* The same work has a different name in every AI. */
static const struct {
    const char *name;
    Act act;
} tools[] = {
    {"read", ACT_READ}, {"read_file", ACT_READ}, {"view_file", ACT_READ},
    {"list", ACT_LIST}, {"list_dir", ACT_LIST}, {"glob", ACT_SEARCH}, {"grep", ACT_SEARCH},
    {"grep_search", ACT_SEARCH}, {"find_by_name", ACT_SEARCH}, {"search_web", ACT_SEARCH},
    {"websearch", ACT_SEARCH}, {"web_search", ACT_SEARCH},
    {"edit", ACT_CHANGE}, {"write", ACT_CHANGE}, {"notebookedit", ACT_CHANGE},
    {"write_file", ACT_CHANGE}, {"write_to_file", ACT_CHANGE}, {"edit_file", ACT_CHANGE},
    {"replace_file_content", ACT_CHANGE}, {"multi_replace_file_content", ACT_CHANGE},
    {"sed_file", ACT_CHANGE}, {"search_replace", ACT_CHANGE}, {"patch", ACT_CHANGE},
    {"bash", ACT_RUN}, {"powershell", ACT_RUN}, {"shell", ACT_RUN}, {"run_command", ACT_RUN},
    {"run_terminal_cmd", ACT_RUN}, {"run_terminal_command", ACT_RUN}
};

static char *tool_target(Json input, Act act)
{
    static const char *const names[][9] = {
        [ACT_READ] = {"file_path", "path", "Path", "AbsolutePath", "TargetFile", "filePath",
                      "target_file"},
        [ACT_LIST] = {"path", "Path", "DirectoryPath", "target_directory", "file_path",
                      "AbsolutePath"},
        [ACT_SEARCH] = {"pattern", "query", "Query", "Pattern"},
        [ACT_CHANGE] = {"file_path", "path", "Path", "TargetFile", "AbsolutePath", "filePath",
                        "target_file", "notebook_path"},
        [ACT_RUN] = {"command", "CommandLine"}
    };
    for (size_t i = 0; i < 9 && names[act][i] != NULL; i++) {
        char *target = json_string(json_member(input, names[act][i]));
        if (target != NULL) {
            return target;
        }
    }
    return copy_text("");
}

void reply_tool(Reply *reply, Json name, Json input, ToolState state)
{
    char *tool = json_string(name);
    size_t count = sizeof(tools) / sizeof(*tools);
    size_t i = 0;
    while (tool != NULL && i < count && !text_same(tool, tools[i].name, strlen(tool) + 1)) {
        i++;
    }
    if (tool == NULL || i == count) {
        if (tool != NULL) {
            Buffer clean = {0};
            text_clean(&clean, tool, strlen(tool));
            reply_status(reply, T("正在使用工具", "using"), buffer_string(&clean), state);
            buffer_free(&clean);
        }
        free(tool);
        return;
    }
    char *target = tool_target(input, tools[i].act);
    if (tools[i].act == ACT_CHANGE) {
        reply_changed(reply, target, state);
    } else if (tools[i].act == ACT_RUN) {
        reply_ran(reply, target, state);
    } else if (tools[i].act == ACT_READ) {
        reply_read(reply, target, state);
    } else {
        Buffer shown = {0};
        if (tools[i].act == ACT_LIST) {
            add_short_path(&shown, reply->folder, target);
        } else {
            text_clean(&shown, target, strlen(target));
        }
        reply_status(reply, tools[i].act == ACT_LIST ? T("正在讀取", "reading")
                     : T("正在搜尋", "searching for"), buffer_string(&shown), state);
        buffer_free(&shown);
    }
    free(target);
    free(tool);
}

/* Finds a number such as 401 that is not part of a longer number. */
static bool has_code(const char *text, const char *code)
{
    for (const char *p = text; (p = strstr(p, code)) != NULL; p++) {
        bool before = p > text && p[-1] >= '0' && p[-1] <= '9';
        bool after = p[3] >= '0' && p[3] <= '9';
        if (!before && !after) {
            return true;
        }
    }
    return false;
}

static bool has_any(const char *text, const char *const words[])
{
    for (size_t i = 0; words[i] != NULL; i++) {
        if (strstr(text, words[i]) != NULL) {
            return true;
        }
    }
    return false;
}

/* The programs only explain problems in English sentences, so look for known words. */
static Failure classify(const char *message)
{
    static const char *const quota[] = {
        "quota", "rate limit", "rate_limit", "usage limit", "hit your", "limit reached",
        "out of credits", "credit balance", "insufficient credit", "billing",
        "resource_exhausted", "resource exhausted", "too many requests", NULL
    };
    static const char *const login[] = {
        "not logged in", "not signed in", "not authenticated", "unauthenticated", "unauthorized",
        "authentication", "invalid api key", "/login", "log in", "login required", "sign in",
        "auth_required", "refresh token", "token expired", "token has expired", "no api key", NULL
    };
    static const char *const refused[] = {
        "not supported", "not found", "not_found", "not exist", "not available", "not_available",
        "not_in_accessible_catalog", "unknown", "invalid", "no access", NULL
    };
    char lower[2048];
    size_t i = 0;
    for (; message[i] != '\0' && i < sizeof(lower) - 1; i++) {
        lower[i] = message[i] >= 'A' && message[i] <= 'Z' ? (char)(message[i] + 32) : message[i];
    }
    lower[i] = '\0';
    if (has_any(lower, quota) || has_code(lower, "429")) {
        return FAIL_QUOTA;
    }
    if (has_any(lower, login) || has_code(lower, "401")) {
        return FAIL_LOGIN;
    }
    return strstr(lower, "model") != NULL && has_any(lower, refused) ? FAIL_MODEL : FAIL_OTHER;
}

void reply_error(Reply *reply, const char *message)
{
    /* Some programs put the JSON answer of their server into the message. */
    Json json = json_parse(message);
    char *inner = json_string(json_member(json_member(json, "error"), "message"));
    if (inner == NULL) {
        inner = json_string(json_member(json, "message"));
    }
    Buffer clean = {0};
    text_clean(&clean, inner == NULL ? message : inner, strlen(inner == NULL ? message : inner));
    if (*buffer_string(&clean) != '\0') {
        /* The first message says the most. Later ones may still reveal the kind of problem. */
        if (reply->failure == FAIL_NONE || reply->failure == FAIL_OTHER) {
            reply->failure = classify(clean.data);
        }
        if (reply->error.size == 0) {
            text_fit(&reply->error, clean.data, MAX_ERROR);
        }
    }
    buffer_free(&clean);
    free(inner);
}

void reply_error_json(Reply *reply, Json value)
{
    char *message = json_string(value);
    if (message != NULL) {
        reply_error(reply, message);
    }
    free(message);
}

void reply_free(Reply *reply)
{
    free(reply->session);
    buffer_free(&reply->text);
    buffer_free(&reply->status);
    buffer_free(&reply->error);
    list_free(&reply->doing);
    list_free(&reply->read);
    list_free(&reply->changed);
    list_free(&reply->ran);
    list_free(&reply->waiting);
    *reply = (Reply){0};
}
