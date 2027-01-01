#include "acp.h"
#include "lang.h"
#include "text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_TOOLS = 256 };

/* Parses a signed 64-bit integer without overflow. */
static bool parse_int64(Json value, int64_t *number)
{
    if (value.begin == NULL || value.begin == value.end) {
        return false;
    }
    const char *p = value.begin;
    bool negative = *p == '-';
    p += negative;
    if (p == value.end) {
        return false;
    }
    uint64_t limit = negative ? (uint64_t)INT64_MAX + 1u : (uint64_t)INT64_MAX;
    uint64_t magnitude = 0;
    for (; p < value.end; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        uint64_t digit = (uint64_t)(*p - '0');
        if (magnitude > (limit - digit) / 10u) {
            return false;
        }
        magnitude = magnitude * 10u + digit;
    }
    *number = negative ? (magnitude == limit ? INT64_MIN : -(int64_t)magnitude)
                       : (int64_t)magnitude;
    return true;
}

static bool valid_id(Json id)
{
    return id.begin != NULL && id.begin < id.end
        && (*id.begin == '"' || *id.begin == '-' || (*id.begin >= '0' && *id.begin <= '9'));
}

static bool same_word(const char *a, const char *b)
{
    return a != NULL && b != NULL && strlen(a) == strlen(b) && text_same(a, b, strlen(a));
}

static void add_member_string(Buffer *out, const char *key, const char *value, bool comma)
{
    if (comma) {
        buffer_text(out, ",");
    }
    buffer_format(out, "\"%s\":", key);
    json_add_string(out, value);
}

static unsigned next_request(Acp *acp, const char *method)
{
    unsigned id = ++acp->next_id;
    acp->waiting_id = id;
    buffer_format(&acp->out, "{\"jsonrpc\":\"2.0\",\"id\":%u,\"method\":", id);
    json_add_string(&acp->out, method);
    buffer_text(&acp->out, ",\"params\":{");
    return id;
}

static void end_message(Acp *acp)
{
    buffer_text(&acp->out, "}}\n");
}

static void fail_acp(Acp *acp, Reply *reply, Failure failure, const char *message)
{
    acp->phase = ACP_DONE;
    acp->waiting_id = 0;
    acp->failed = true;
    if (failure != FAIL_NONE && (reply->failure == FAIL_NONE || failure == FAIL_LOGIN
        || failure == FAIL_MODEL || failure == FAIL_STOPPED)) {
        reply->failure = failure;
    }
    if (message != NULL && *message != '\0') {
        reply_error(reply, message);
    }
    if (reply->failure == FAIL_NONE) {
        reply->failure = FAIL_OTHER;
    }
}

void acp_start(Acp *acp, const Ask *ask, const char *folder)
{
    *acp = (Acp){
        .phase = ACP_INIT,
        .can = ask->can,
        .prompt = copy_text(ask->prompt == NULL ? "" : ask->prompt),
        .want_session = ask->session == NULL || *ask->session == '\0'
            ? NULL : copy_text(ask->session),
        .model = ask->model == NULL || *ask->model == '\0' ? NULL : copy_text(ask->model),
        .effort = ask->effort == NULL || *ask->effort == '\0' ? NULL : copy_text(ask->effort),
        .folder = copy_text(folder == NULL ? "" : folder)
    };
    next_request(acp, "initialize");
    buffer_text(&acp->out, "\"protocolVersion\":1,"
                "\"clientCapabilities\":{\"fs\":{\"readTextFile\":false,"
                "\"writeTextFile\":false},\"terminal\":false},"
                "\"clientInfo\":{\"name\":\"crossplay\",\"title\":\"Crossplay\","
                "\"version\":\"0.2.0\"}");
    end_message(acp);
}

static void send_cancel(Acp *acp)
{
    if (acp->cancel_sent || acp->session == NULL || acp->phase == ACP_DONE) {
        return;
    }
    acp->cancel_sent = true;
    buffer_text(&acp->out, "{\"jsonrpc\":\"2.0\",\"method\":\"session/cancel\",\"params\":{");
    add_member_string(&acp->out, "sessionId", acp->session, false);
    end_message(acp);
}

void acp_cancel(Acp *acp)
{
    acp->cancelled = true;
    send_cancel(acp);
}

void acp_free(Acp *acp)
{
    buffer_free(&acp->out);
    buffer_free(&acp->pending_text);
    free(acp->prompt);
    free(acp->want_session);
    free(acp->model);
    free(acp->effort);
    free(acp->folder);
    free(acp->session);
    for (size_t i = 0; i < acp->step_count; i++) {
        free(acp->steps[i].method);
        free(acp->steps[i].key);
        free(acp->steps[i].value);
    }
    for (size_t i = 0; i < acp->tool_count; i++) {
        free(acp->tools[i].id);
        free(acp->tools[i].kind);
        free(acp->tools[i].target);
    }
    free(acp->tools);
    *acp = (Acp){0};
}

/* Normalizes a path by collapsing "." and ".." without touching the disk. */
static bool normalize_path(Buffer *out, const char *path, bool windows)
{
    if (strncmp(path, "file://", 7) == 0) {
        path += 7;
        if (windows && path[0] == '/' && path[1] != '\0' && path[2] == ':') {
            path++;
        }
    }
    char prefix[4] = "";
    size_t root_len = 0;
    if (windows && ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
        && path[1] == ':' && (path[2] == '/' || path[2] == '\\' || path[2] == '\0')) {
        prefix[0] = path[0] >= 'A' && path[0] <= 'Z' ? (char)(path[0] + 32) : path[0];
        prefix[1] = ':';
        prefix[2] = '/';
        root_len = 3;
        path += path[2] == '\0' ? 2 : 3;
    } else if (path[0] == '/' || (windows && path[0] == '\\')) {
        prefix[0] = '/';
        root_len = 1;
        path++;
    } else {
        return false;
    }

    const char *parts[256];
    size_t lens[256];
    size_t depth = 0;
    while (*path != '\0') {
        while (*path == '/' || (windows && *path == '\\')) {
            path++;
        }
        if (*path == '\0') {
            break;
        }
        const char *start = path;
        while (*path != '\0' && *path != '/' && !(windows && *path == '\\')) {
            path++;
        }
        size_t len = (size_t)(path - start);
        if (len == 1 && start[0] == '.') {
            continue;
        }
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (depth > 0) {
                depth--;
            }
            continue;
        }
        if (depth >= 256) {
            return false;
        }
        parts[depth] = start;
        lens[depth] = len;
        depth++;
    }

    buffer_add(out, prefix, root_len);
    for (size_t i = 0; i < depth; i++) {
        if (i != 0) {
            buffer_text(out, "/");
        }
        buffer_add(out, parts[i], lens[i]);
    }
    return true;
}

static bool path_is_windows(const char *path)
{
#ifdef _WIN32
    (void)path;
    return true;
#else
    return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
        && path[1] == ':' && (path[2] == '\\' || path[2] == '/');
#endif
}

static bool path_is_absolute(const char *path, bool windows)
{
    if (strncmp(path, "file://", 7) == 0) {
        return true;
    }
    if (path[0] == '/' || (windows && path[0] == '\\')) {
        return true;
    }
    return windows && ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
        && path[1] == ':';
}

/* Returns true when path is guaranteed to stay inside folder. Fails closed on bad paths. */
static bool path_inside_folder(const char *folder, const char *path)
{
    if (folder == NULL || *folder == '\0' || path == NULL || *path == '\0') {
        return false;
    }
    if (path[0] == '~' && (path[1] == '\0' || path[1] == '/' || path[1] == '\\')) {
        return false;
    }
    bool windows = path_is_windows(folder) || path_is_windows(path);
    Buffer base = {0};
    Buffer full = {0};
    Buffer norm = {0};
    bool ok = normalize_path(&base, folder, windows);
    if (ok) {
        if (path_is_absolute(path, windows)) {
            buffer_text(&full, path);
        } else {
            buffer_format(&full, "%s/%s", folder, path);
        }
        ok = normalize_path(&norm, buffer_string(&full), windows);
    }
    bool inside = false;
    if (ok) {
        const char *b = buffer_string(&base);
        const char *n = buffer_string(&norm);
        size_t blen = base.size;
        size_t nlen = norm.size;
        bool prefix = nlen >= blen
            && (windows ? text_same(n, b, blen) : memcmp(n, b, blen) == 0);
        inside = prefix && (nlen == blen || (blen > 0 && b[blen - 1] == '/') || n[blen] == '/');
    }
    buffer_free(&base);
    buffer_free(&full);
    buffer_free(&norm);
    return inside;
}

/* Scans locations, diff content and rawInput for any path outside folder. */
static bool has_outside_path(const char *folder, Json tool_call)
{
    static const char *const path_keys[] = {
        "path", "file_path", "filePath", "Path", "AbsolutePath", "TargetFile", "target_file",
        "destination", "new_path", "old_path", "src", "dst", "source", "target", "file",
        "directory", "dir", "cwd", "paths", "files"
    };
    Json locs = json_items(json_member(tool_call, "locations"));
    for (Json item; (item = json_next(&locs)).begin != NULL;) {
        char *path = json_string(json_member(item, "path"));
        bool out = path != NULL && *path != '\0' && !path_inside_folder(folder, path);
        free(path);
        if (out) {
            return true;
        }
    }
    Json content = json_items(json_member(tool_call, "content"));
    for (Json item; (item = json_next(&content)).begin != NULL;) {
        if (json_is(json_member(item, "type"), "diff")) {
            char *path = json_string(json_member(item, "path"));
            bool out = path != NULL && *path != '\0' && !path_inside_folder(folder, path);
            free(path);
            if (out) {
                return true;
            }
        }
    }
    Json raw = json_member(tool_call, "rawInput");
    if (raw.begin != NULL && *raw.begin == '{') {
        for (size_t i = 0; i < sizeof(path_keys) / sizeof(*path_keys); i++) {
            Json value = json_member(raw, path_keys[i]);
            if (value.begin == NULL) {
                continue;
            }
            if (*value.begin == '"') {
                char *path = json_string(value);
                bool out = path != NULL && *path != '\0' && !path_inside_folder(folder, path);
                free(path);
                if (out) {
                    return true;
                }
            } else if (*value.begin == '[') {
                Json arr = json_items(value);
                for (Json elem; (elem = json_next(&arr)).begin != NULL;) {
                    char *path = json_string(elem);
                    bool out = path != NULL && *path != '\0' && !path_inside_folder(folder, path);
                    free(path);
                    if (out) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

static AcpTool *find_tool(Acp *acp, const char *id, bool create)
{
    if (id == NULL || *id == '\0') {
        return NULL;
    }
    for (size_t i = 0; i < acp->tool_count; i++) {
        if (strcmp(acp->tools[i].id, id) == 0) {
            return &acp->tools[i];
        }
    }
    if (!create || acp->tool_count >= MAX_TOOLS) {
        return NULL;
    }
    acp->tools = must_realloc(acp->tools, (acp->tool_count + 1) * sizeof(*acp->tools));
    AcpTool *tool = &acp->tools[acp->tool_count++];
    *tool = (AcpTool){.id = copy_text(id)};
    return tool;
}

static char *extract_command(Json raw)
{
    if (raw.begin == NULL) {
        return NULL;
    }
    if (*raw.begin == '"') {
        return json_string(raw);
    }
    if (*raw.begin != '{') {
        return NULL;
    }
    static const char *const keys[] = {"command", "CommandLine", "cmd", "script"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
        Json val = json_member(raw, keys[i]);
        if (val.begin == NULL) {
            continue;
        }
        if (*val.begin == '"') {
            return json_string(val);
        }
        if (*val.begin == '[') {
            Buffer joined = {0};
            Json arr = json_items(val);
            for (Json part; (part = json_next(&arr)).begin != NULL;) {
                char *word = json_string(part);
                if (word != NULL) {
                    buffer_format(&joined, "%s%s", joined.size == 0 ? "" : " ", word);
                    free(word);
                }
            }
            if (joined.size != 0) {
                return joined.data;
            }
            buffer_free(&joined);
        }
    }
    return NULL;
}

static char *extract_path(Json tool_call)
{
    Json locs = json_items(json_member(tool_call, "locations"));
    for (Json item; (item = json_next(&locs)).begin != NULL;) {
        char *path = json_string(json_member(item, "path"));
        if (path != NULL && *path != '\0') {
            return path;
        }
        free(path);
    }
    Json content = json_items(json_member(tool_call, "content"));
    for (Json item; (item = json_next(&content)).begin != NULL;) {
        if (json_is(json_member(item, "type"), "diff")) {
            char *path = json_string(json_member(item, "path"));
            if (path != NULL && *path != '\0') {
                return path;
            }
            free(path);
        }
    }
    Json raw = json_member(tool_call, "rawInput");
    static const char *const keys[] = {
        "file_path", "path", "Path", "AbsolutePath", "TargetFile", "filePath", "target_file",
        "destination", "new_path"
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
        char *path = json_string(json_member(raw, keys[i]));
        if (path != NULL && *path != '\0') {
            return path;
        }
        free(path);
    }
    return NULL;
}

static char *extract_search(Json raw)
{
    static const char *const keys[] = {"pattern", "query", "Query", "Pattern", "url", "path"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
        char *val = json_string(json_member(raw, keys[i]));
        if (val != NULL && *val != '\0') {
            return val;
        }
        free(val);
    }
    return NULL;
}

static AcpTool *record_tool(Acp *acp, Json tool_call)
{
    char *id = json_string(json_member(tool_call, "toolCallId"));
    AcpTool *tool = find_tool(acp, id, true);
    free(id);
    if (tool == NULL) {
        return NULL;
    }
    char *kind = json_string(json_member(tool_call, "kind"));
    if (kind != NULL && *kind != '\0') {
        free(tool->kind);
        tool->kind = kind;
    } else {
        free(kind);
    }
    if (has_outside_path(acp->folder, tool_call)) {
        tool->outside = true;
    }
    const char *k = tool->kind == NULL ? "" : tool->kind;
    char *target = NULL;
    if (strcmp(k, "execute") == 0) {
        target = extract_command(json_member(tool_call, "rawInput"));
    } else if (strcmp(k, "read") == 0 || strcmp(k, "edit") == 0
               || strcmp(k, "delete") == 0 || strcmp(k, "move") == 0) {
        target = extract_path(tool_call);
    } else if (strcmp(k, "search") == 0 || strcmp(k, "fetch") == 0) {
        target = extract_search(json_member(tool_call, "rawInput"));
    }
    if (target == NULL && tool->target == NULL) {
        target = json_string(json_member(tool_call, "title"));
    }
    if (target != NULL && *target != '\0') {
        free(tool->target);
        tool->target = target;
    } else {
        free(target);
    }
    return tool;
}

/* Removes trailing spaces and local [name](file:...) links when a text segment ends. */
static void finalize_text(Reply *reply)
{
    if (reply->text.size == 0) {
        return;
    }
    size_t len = reply->text.size;
    const char *trimmed = text_trim(reply->text.data, &len);
    char *copy = copy_bytes(trimmed, len);
    buffer_clear(&reply->text);
    const char *p = copy;
    for (const char *link; (link = strstr(p, "](file:")) != NULL;) {
        const char *start = link;
        while (start > p && *start != '[' && *start != '\n') {
            start--;
        }
        const char *end = strchr(link, ')');
        if (*start != '[' || end == NULL) {
            buffer_add(&reply->text, p, (size_t)(link - p) + 2);
            p = link + 2;
            continue;
        }
        buffer_add(&reply->text, p, (size_t)(start - p));
        buffer_add(&reply->text, start + 1, (size_t)(link - start) - 1);
        p = end + 1;
    }
    buffer_text(&reply->text, p);
    free(copy);
}

static void update_status_from_text(Reply *reply)
{
    if (reply->text.size == 0) {
        return;
    }
    /* Show the latest non-empty line of the streamed answer as live status. */
    const char *data = reply->text.data;
    size_t end = reply->text.size;
    while (end > 0 && strchr(" \t\r\n", data[end - 1]) != NULL) {
        end--;
    }
    size_t start = end;
    while (start > 0 && data[start - 1] != '\n') {
        start--;
    }
    size_t len = end - start;
    const char *line = text_trim(data + start, &len);
    if (len != 0) {
        buffer_clear(&reply->status);
        buffer_add(&reply->status, line, len > 200 ? 200 : len);
    }
}

static void handle_text_chunk(Acp *acp, Reply *reply, Json update)
{
    Json content = json_member(update, "content");
    if (!json_is(json_member(content, "type"), "text")) {
        return;
    }
    char *raw = json_string(json_member(content, "text"));
    if (raw == NULL) {
        return;
    }
    Buffer clean = {0};
    text_clean(&clean, raw, strlen(raw));
    free(raw);
    if (clean.size == 0) {
        buffer_free(&clean);
        return;
    }
    if (!acp->has_segment) {
        buffer_add(&acp->pending_text, clean.data, clean.size);
        size_t len = acp->pending_text.size;
        const char *start = text_trim(buffer_string(&acp->pending_text), &len);
        if (len != 0) {
            if (acp->reset_text) {
                buffer_clear(&reply->text);
                acp->reset_text = false;
            }
            /* Keep any trailing whitespace from this chunk so the next chunk joins cleanly. */
            buffer_add(&reply->text, start,
                       (size_t)(acp->pending_text.data + acp->pending_text.size - start));
            buffer_clear(&acp->pending_text);
            acp->has_segment = true;
            update_status_from_text(reply);
        }
    } else {
        buffer_add(&reply->text, clean.data, clean.size);
        update_status_from_text(reply);
    }
    buffer_free(&clean);
}

static void report_tool_paths(Reply *reply, Json tool_call, bool is_read, ToolState state,
                              const char *fallback)
{
    bool any = false;
    Json locs = json_items(json_member(tool_call, "locations"));
    for (Json item; (item = json_next(&locs)).begin != NULL;) {
        char *path = json_string(json_member(item, "path"));
        if (path != NULL && *path != '\0') {
            if (is_read) {
                reply_read(reply, path, state);
            } else {
                reply_changed(reply, path, state);
            }
            any = true;
        }
        free(path);
    }
    if (!is_read) {
        Json content = json_items(json_member(tool_call, "content"));
        for (Json item; (item = json_next(&content)).begin != NULL;) {
            if (json_is(json_member(item, "type"), "diff")) {
                char *path = json_string(json_member(item, "path"));
                if (path != NULL && *path != '\0') {
                    reply_changed(reply, path, state);
                    any = true;
                }
                free(path);
            }
        }
    }
    if (!any && fallback != NULL && *fallback != '\0') {
        if (is_read) {
            reply_read(reply, fallback, state);
        } else {
            reply_changed(reply, fallback, state);
        }
    }
}

static void handle_tool_update(Acp *acp, Reply *reply, Json update, bool is_new)
{
    if (is_new) {
        finalize_text(reply);
        acp->reset_text = true;
        acp->has_segment = false;
        buffer_clear(&acp->pending_text);
    }
    AcpTool *tool = record_tool(acp, update);
    Json status = json_member(update, "status");
    ToolState state = TOOL_STARTED;
    if (json_is(status, "completed")) {
        state = TOOL_DONE;
    } else if (json_is(status, "failed")) {
        state = TOOL_FAILED;
    } else if (!is_new && status.begin == NULL) {
        return;     /* metadata-only update without a status transition */
    }
    if (tool != NULL && state != TOOL_STARTED && tool->reported) {
        return;
    }
    if (tool != NULL && state != TOOL_STARTED) {
        tool->reported = true;
    }
    const char *kind = tool != NULL && tool->kind != NULL ? tool->kind : "";
    const char *target = tool != NULL && tool->target != NULL ? tool->target : "";
    if (strcmp(kind, "read") == 0) {
        report_tool_paths(reply, update, true, state, target);
    } else if (strcmp(kind, "edit") == 0 || strcmp(kind, "delete") == 0
               || strcmp(kind, "move") == 0) {
        report_tool_paths(reply, update, false, state, target);
    } else if (strcmp(kind, "execute") == 0) {
        reply_ran(reply, target, state);
    } else if (state == TOOL_STARTED && strcmp(kind, "think") != 0) {
        const char *action = strcmp(kind, "search") == 0 ? T("正在搜尋", "searching for")
            : strcmp(kind, "fetch") == 0 ? T("正在讀取", "reading")
            : T("正在使用工具", "using");
        Buffer clean = {0};
        text_clean(&clean, target, strlen(target));
        buffer_clear(&reply->status);
        buffer_format(&reply->status, "%s%s%s", action, clean.size != 0 ? " " : "",
                      buffer_string(&clean));
        buffer_free(&clean);
    }
}

static Tokens read_usage(Json usage)
{
    if (usage.begin == NULL || *usage.begin != '{') {
        return (Tokens){0};
    }
    Json in = json_member(usage, "inputTokens");
    Json out = json_member(usage, "outputTokens");
    if (in.begin == NULL) {
        in = json_member(usage, "input_tokens");
    }
    if (out.begin == NULL) {
        out = json_member(usage, "output_tokens");
    }
    Tokens base = tokens_read(in, out);
    if (!base.known) {
        return (Tokens){0};
    }
    /* Some agents (such as OpenCode ACP) keep cached input and thought tokens out of
       inputTokens/outputTokens while including them in totalTokens. */
    uint64_t total = 0;
    Json total_json = json_member(usage, "totalTokens");
    if (total_json.begin == NULL) {
        total_json = json_member(usage, "total_tokens");
    }
    if (json_uint64(total_json, &total)
        && base.input <= total && base.output < total - base.input) {
        Tokens extra = base;
        if (tokens_add_optional(&extra.input, json_member(usage, "cachedReadTokens"))
            && tokens_add_optional(&extra.input, json_member(usage, "cachedWriteTokens"))
            && tokens_add_optional(&extra.output, json_member(usage, "thoughtTokens"))
            && extra.input <= total && extra.output == total - extra.input) {
            return extra;
        }
    }
    return base;
}

static void handle_update(Acp *acp, Reply *reply, Json params)
{
    if (acp->phase != ACP_PROMPT || acp->replaying) {
        return;
    }
    Json sid = json_member(params, "sessionId");
    if (sid.begin != NULL && *sid.begin == '"' && acp->session != NULL) {
        char *text = json_string(sid);
        bool match = text != NULL && strcmp(text, acp->session) == 0;
        free(text);
        if (!match) {
            return;
        }
    }
    Json update = json_member(params, "update");
    Json kind = json_member(update, "sessionUpdate");
    if (json_is(kind, "agent_message_chunk")) {
        handle_text_chunk(acp, reply, update);
    } else if (json_is(kind, "tool_call")) {
        handle_tool_update(acp, reply, update, true);
    } else if (json_is(kind, "tool_call_update")) {
        handle_tool_update(acp, reply, update, false);
    } else if (json_is(kind, "token_usage")) {
        Tokens call = read_usage(json_member(update, "usage"));
        if (call.known) {
            reply->tokens = acp->had_token_usage ? tokens_sum(reply->tokens, call) : call;
            acp->had_token_usage = true;
        }
    }
}

static bool is_read_kind(const char *kind)
{
    return strcmp(kind, "read") == 0 || strcmp(kind, "search") == 0
        || strcmp(kind, "think") == 0 || strcmp(kind, "fetch") == 0;
}

static bool is_edit_kind(const char *kind)
{
    return is_read_kind(kind) || strcmp(kind, "edit") == 0
        || strcmp(kind, "delete") == 0 || strcmp(kind, "move") == 0;
}

static char *find_option(Json options, const char *kind)
{
    Json items = json_items(options);
    for (Json opt; (opt = json_next(&items)).begin != NULL;) {
        if (json_is(json_member(opt, "kind"), kind)) {
            char *id = json_string(json_member(opt, "optionId"));
            if (id != NULL && *id != '\0') {
                return id;
            }
            free(id);
        }
    }
    return NULL;
}

static void handle_permission(Acp *acp, Json id, Json params)
{
    Json tool_call = json_member(params, "toolCall");
    AcpTool *tool = record_tool(acp, tool_call);
    char *inline_kind = json_string(json_member(tool_call, "kind"));
    const char *kind = inline_kind != NULL && *inline_kind != '\0' ? inline_kind
        : tool != NULL && tool->kind != NULL ? tool->kind : "";
    bool outside = (tool != NULL && tool->outside) || has_outside_path(acp->folder, tool_call);

    bool allowed = false;
    if (acp->can == CAN_RUN) {
        allowed = true;
    } else if (acp->can == CAN_EDIT) {
        allowed = is_edit_kind(kind) && !outside;
    } else {
        allowed = is_read_kind(kind);
    }
    free(inline_kind);

    Json options = json_member(params, "options");
    char *chosen = NULL;
    if (!acp->cancelled && allowed) {
        chosen = find_option(options, "allow_once");
    }
    if (!acp->cancelled && chosen == NULL) {
        chosen = find_option(options, "reject_once");
        if (chosen == NULL) {
            chosen = find_option(options, "reject_always");
        }
    }

    buffer_text(&acp->out, "{\"jsonrpc\":\"2.0\",\"id\":");
    buffer_add(&acp->out, id.begin, (size_t)(id.end - id.begin));
    if (chosen != NULL) {
        buffer_text(&acp->out, ",\"result\":{\"outcome\":{\"outcome\":\"selected\",");
        add_member_string(&acp->out, "optionId", chosen, false);
        buffer_text(&acp->out, "}}}\n");
    } else {
        buffer_text(&acp->out, ",\"result\":{\"outcome\":{\"outcome\":\"cancelled\"}}}\n");
    }
    free(chosen);
}

static void send_method_not_found(Acp *acp, Json id)
{
    buffer_text(&acp->out, "{\"jsonrpc\":\"2.0\",\"id\":");
    buffer_add(&acp->out, id.begin, (size_t)(id.end - id.begin));
    buffer_text(&acp->out,
                ",\"error\":{\"code\":-32601,\"message\":\"Method not found\"}}\n");
}

static void add_step(Acp *acp, const char *method, const char *key, const char *value,
                     bool required)
{
    if (acp->step_count >= sizeof(acp->steps) / sizeof(*acp->steps)) {
        return;
    }
    acp->steps[acp->step_count++] = (AcpStep){
        .method = copy_text(method),
        .key = copy_text(key),
        .value = copy_text(value),
        .required = required
    };
}

/* Searches flat or grouped select options for one matching wanted. Caller frees result. */
static char *find_select_value(Json options, const char *wanted, bool exact)
{
    Json items = json_items(options);
    for (Json item; (item = json_next(&items)).begin != NULL;) {
        Json nested = json_member(item, "options");
        if (nested.begin != NULL && *nested.begin == '[') {
            char *found = find_select_value(nested, wanted, exact);
            if (found != NULL) {
                return found;
            }
            continue;
        }
        char *val = json_string(json_member(item, "value"));
        if (val != NULL && (exact ? strcmp(val, wanted) == 0 : same_word(val, wanted))) {
            return val;
        }
        free(val);
    }
    return NULL;
}

/* Finds the first select configOption with the given category. */
static Json find_config_option(Json config_options, const char *category)
{
    Json items = json_items(config_options);
    for (Json opt; (opt = json_next(&items)).begin != NULL;) {
        Json type = json_member(opt, "type");
        if (type.begin != NULL && !json_is(type, "select")) {
            continue;
        }
        if (json_is(json_member(opt, "category"), category)) {
            return opt;
        }
    }
    return (Json){0};
}

static void queue_effort_step(Acp *acp, Json config_options)
{
    acp->effort_checked = true;
    if (acp->effort == NULL) {
        return;
    }
    Json opt = find_config_option(config_options, "thought_level");
    if (opt.begin == NULL) {
        return;
    }
    char *opt_id = json_string(json_member(opt, "id"));
    char *current = json_string(json_member(opt, "currentValue"));
    char *val = find_select_value(json_member(opt, "options"), acp->effort, true);
    if (val == NULL) {
        val = find_select_value(json_member(opt, "options"), acp->effort, false);
    }
    if (opt_id != NULL && val != NULL && (current == NULL || strcmp(current, val) != 0)) {
        add_step(acp, "session/set_config_option", opt_id, val, false);
    }
    free(opt_id);
    free(current);
    free(val);
}

static bool plan_config_steps(Acp *acp, Reply *reply, Json result)
{
    Json configs = json_member(result, "configOptions");
    bool changing_model = false;

    if (acp->model != NULL) {
        Json opt = find_config_option(configs, "model");
        if (opt.begin == NULL) {
            fail_acp(acp, reply, FAIL_MODEL,
                     T("這個 AI 不支援選擇模型",
                       "This AI does not support choosing a model"));
            return false;
        }
        char *opt_id = json_string(json_member(opt, "id"));
        char *current = json_string(json_member(opt, "currentValue"));
        char *val = find_select_value(json_member(opt, "options"), acp->model, true);
        if (val == NULL) {
            val = find_select_value(json_member(opt, "options"), acp->model, false);
        }
        if (opt_id == NULL || val == NULL) {
            free(opt_id);
            free(current);
            free(val);
            fail_acp(acp, reply, FAIL_MODEL,
                     T("這個 AI 沒有這個模型", "This AI does not have that model"));
            return false;
        }
        if (current == NULL || strcmp(current, val) != 0) {
            add_step(acp, "session/set_config_option", opt_id, val, true);
            changing_model = true;
        }
        free(opt_id);
        free(current);
        free(val);
    }

    if (acp->can == CAN_READ) {
        static const char *const readonly[] = {
            "read-only", "read_only", "readonly", "plan", "ask"
        };
        Json opt = find_config_option(configs, "mode");
        if (opt.begin != NULL) {
            char *opt_id = json_string(json_member(opt, "id"));
            char *current = json_string(json_member(opt, "currentValue"));
            char *val = NULL;
            for (size_t i = 0; i < sizeof(readonly) / sizeof(*readonly) && val == NULL; i++) {
                val = find_select_value(json_member(opt, "options"), readonly[i], false);
            }
            if (opt_id != NULL && val != NULL && (current == NULL || strcmp(current, val) != 0)) {
                add_step(acp, "session/set_config_option", opt_id, val, false);
            }
            free(opt_id);
            free(current);
            free(val);
        } else {
            Json modes = json_member(result, "modes");
            char *current = json_string(json_member(modes, "currentModeId"));
            char *chosen = NULL;
            for (size_t i = 0; i < sizeof(readonly) / sizeof(*readonly) && chosen == NULL; i++) {
                Json avail = json_items(json_member(modes, "availableModes"));
                for (Json m; (m = json_next(&avail)).begin != NULL;) {
                    char *mid = json_string(json_member(m, "id"));
                    if (mid != NULL && same_word(mid, readonly[i])) {
                        chosen = mid;
                        break;
                    }
                    free(mid);
                }
            }
            if (chosen != NULL && (current == NULL || strcmp(current, chosen) != 0)) {
                add_step(acp, "session/set_mode", chosen, NULL, false);
            }
            free(current);
            free(chosen);
        }
    }

    if (!changing_model) {
        queue_effort_step(acp, configs);
    }
    return true;
}

static void send_next_step_or_prompt(Acp *acp, Reply *reply)
{
    if (acp->cancelled) {
        fail_acp(acp, reply, FAIL_STOPPED, NULL);
        return;
    }
    if (acp->step_index < acp->step_count) {
        const AcpStep *step = &acp->steps[acp->step_index];
        acp->phase = ACP_CONFIG;
        next_request(acp, step->method);
        add_member_string(&acp->out, "sessionId", acp->session, false);
        if (step->value == NULL) {
            add_member_string(&acp->out, "modeId", step->key, true);
        } else {
            add_member_string(&acp->out, "configId", step->key, true);
            add_member_string(&acp->out, "value", step->value, true);
        }
        end_message(acp);
        return;
    }
    acp->phase = ACP_PROMPT;
    next_request(acp, "session/prompt");
    add_member_string(&acp->out, "sessionId", acp->session, false);
    buffer_text(&acp->out, ",\"prompt\":[{\"type\":\"text\",\"text\":");
    json_add_string(&acp->out, acp->prompt);
    buffer_text(&acp->out, "}]");
    end_message(acp);
}

static void report_session(Reply *reply, const char *session_id)
{
    Buffer encoded = {0};
    json_add_string(&encoded, session_id);
    reply_session(reply, json_parse(buffer_string(&encoded)));
    buffer_free(&encoded);
}

static void handle_init_result(Acp *acp, Reply *reply, Json result)
{
    uint64_t version = 0;
    bool has_ver = json_uint64(json_member(result, "protocolVersion"), &version);
    if (!has_ver || version != 1) {
        Buffer msg = {0};
        if (has_ver) {
            buffer_format(&msg,
                          T("這個 AI 用的是 ACP 第 %llu 版，Crossplay 只支援第 1 版",
                            "This AI speaks ACP version %llu, but Crossplay only supports "
                            "version 1"), (unsigned long long)version);
        } else {
            buffer_text(&msg, T("這個 AI 沒有回報支援的 ACP 版本（需要第 1 版）",
                                "This AI did not report a supported ACP version (version 1 is "
                                "required)"));
        }
        fail_acp(acp, reply, FAIL_OTHER, msg.data);
        buffer_free(&msg);
        return;
    }

    Json caps = json_member(result, "agentCapabilities");
    acp->can_load = json_true(json_member(caps, "loadSession"));
    Json resume = json_member(json_member(caps, "sessionCapabilities"), "resume");
    acp->can_resume = resume.begin != NULL && (*resume.begin == '{' || *resume.begin == 't');

    if (acp->cancelled) {
        fail_acp(acp, reply, FAIL_STOPPED, NULL);
        return;
    }

    acp->phase = ACP_SESSION;
    if (acp->want_session != NULL) {
        if (!acp->can_resume && !acp->can_load) {
            fail_acp(acp, reply, FAIL_OTHER,
                     T("這個 AI 不支援接續先前的對話",
                       "This AI cannot continue an earlier conversation"));
            return;
        }
        acp->replaying = true;
        next_request(acp, acp->can_resume ? "session/resume" : "session/load");
        add_member_string(&acp->out, "sessionId", acp->want_session, false);
        add_member_string(&acp->out, "cwd", acp->folder, true);
        buffer_text(&acp->out, ",\"mcpServers\":[]");
        end_message(acp);
    } else {
        acp->replaying = false;
        next_request(acp, "session/new");
        add_member_string(&acp->out, "cwd", acp->folder, false);
        buffer_text(&acp->out, ",\"mcpServers\":[]");
        end_message(acp);
    }
}

static void handle_session_result(Acp *acp, Reply *reply, Json result)
{
    acp->replaying = false;
    char *sid = json_string(json_member(result, "sessionId"));
    if ((sid == NULL || *sid == '\0') && acp->want_session != NULL) {
        free(sid);
        sid = copy_text(acp->want_session);
    }
    if (sid == NULL || *sid == '\0') {
        free(sid);
        fail_acp(acp, reply, FAIL_OTHER,
                 T("AI 沒有回傳對話編號（sessionId）",
                   "The AI did not return a sessionId"));
        return;
    }
    free(acp->session);
    acp->session = sid;
    if (acp->can_resume || acp->can_load) {
        report_session(reply, acp->session);
    }
    if (!plan_config_steps(acp, reply, result)) {
        return;
    }
    send_next_step_or_prompt(acp, reply);
}

static void handle_config_result(Acp *acp, Reply *reply, Json result)
{
    bool was_model = acp->step_index < acp->step_count && acp->steps[acp->step_index].required;
    acp->step_index++;
    if (was_model && !acp->effort_checked) {
        queue_effort_step(acp, json_member(result, "configOptions"));
    }
    send_next_step_or_prompt(acp, reply);
}

static void handle_prompt_result(Acp *acp, Reply *reply, Json result)
{
    if (!acp->had_token_usage) {
        Tokens turn = read_usage(json_member(result, "usage"));
        if (turn.known) {
            reply->tokens = turn;
        }
    }
    finalize_text(reply);
    acp->phase = ACP_DONE;
    acp->waiting_id = 0;

    Json stop = json_member(result, "stopReason");
    if (json_is(stop, "end_turn")) {
        reply->finished = true;
        return;
    }
    if (json_is(stop, "cancelled")) {
        if (acp->cancelled) {
            reply->failure = FAIL_STOPPED;
        } else if (reply->text.size != 0) {
            reply->finished = true;
        } else {
            fail_acp(acp, reply, FAIL_OTHER,
                     T("AI 取消了這次回答", "The AI cancelled this answer"));
        }
        return;
    }
    if (reply->text.size != 0) {
        reply->finished = true;
        return;
    }
    if (json_is(stop, "max_tokens")) {
        fail_acp(acp, reply, FAIL_OTHER,
                 T("達到長度上限，沒有留下回答",
                   "Reached the token limit without an answer"));
    } else if (json_is(stop, "max_turn_requests")) {
        fail_acp(acp, reply, FAIL_OTHER,
                 T("工具呼叫次數達到上限，沒有留下回答",
                   "Reached the tool-call limit without an answer"));
    } else if (json_is(stop, "refusal")) {
        fail_acp(acp, reply, FAIL_OTHER,
                 T("AI 拒絕回答這個問題", "The AI refused to answer"));
    } else {
        char *reason = json_string(stop);
        if (reason != NULL && *reason != '\0') {
            Buffer msg = {0};
            buffer_format(&msg, T("AI 提前停止（%s），沒有留下回答",
                                  "The AI stopped early (%s) without an answer"), reason);
            fail_acp(acp, reply, FAIL_OTHER, msg.data);
            buffer_free(&msg);
        } else {
            fail_acp(acp, reply, FAIL_OTHER,
                     T("AI 沒有正常結束回答", "The AI stopped unexpectedly"));
        }
        free(reason);
    }
}

static void handle_error_response(Acp *acp, Reply *reply, Json error)
{
    int64_t code = 0;
    bool has_code = parse_int64(json_member(error, "code"), &code);
    char *msg = json_string(json_member(error, "message"));
    Json data = json_member(error, "data");
    char *detail = NULL;
    if (data.begin != NULL && *data.begin == '"') {
        detail = json_string(data);
    } else if (data.begin != NULL && *data.begin == '{') {
        detail = json_string(json_member(data, "message"));
        if (detail == NULL) {
            detail = json_string(json_member(data, "details"));
        }
    }

    if (acp->phase == ACP_CONFIG && acp->step_index < acp->step_count
        && !acp->steps[acp->step_index].required && !(has_code && code == -32000)) {
        /* Switching read-only mode or effort is best-effort. */
        free(msg);
        free(detail);
        acp->step_index++;
        send_next_step_or_prompt(acp, reply);
        return;
    }

    Failure forced = FAIL_NONE;
    if (has_code && code == -32000) {
        forced = FAIL_LOGIN;
    } else if (has_code && code == -32800 && acp->cancelled) {
        forced = FAIL_STOPPED;
    } else if (acp->phase == ACP_CONFIG && acp->step_index < acp->step_count
               && acp->steps[acp->step_index].required) {
        forced = FAIL_MODEL;
    }

    if (acp->phase == ACP_PROMPT) {
        finalize_text(reply);
    }
    if (forced != FAIL_NONE) {
        reply->failure = forced;
    }
    if (detail != NULL && *detail != '\0') {
        reply_error(reply, detail);
    }
    if (msg != NULL && *msg != '\0') {
        reply_error(reply, msg);
    }
    fail_acp(acp, reply, forced, NULL);
    free(msg);
    free(detail);
}

static void handle_response(Acp *acp, Reply *reply, Json message)
{
    uint64_t id = 0;
    if (acp->phase == ACP_DONE || acp->waiting_id == 0
        || !json_uint64(json_member(message, "id"), &id) || id != acp->waiting_id) {
        return;
    }
    acp->waiting_id = 0;
    Json error = json_member(message, "error");
    if (error.begin != NULL && *error.begin == '{') {
        handle_error_response(acp, reply, error);
        return;
    }
    Json result = json_member(message, "result");
    if (result.begin == NULL || *result.begin != '{') {
        fail_acp(acp, reply, FAIL_OTHER,
                 T("AI 回傳的 ACP 訊息格式不正確",
                   "The AI returned a malformed ACP response"));
        return;
    }
    switch (acp->phase) {
    case ACP_INIT:
        handle_init_result(acp, reply, result);
        break;
    case ACP_SESSION:
        handle_session_result(acp, reply, result);
        break;
    case ACP_CONFIG:
        handle_config_result(acp, reply, result);
        break;
    case ACP_PROMPT:
        handle_prompt_result(acp, reply, result);
        break;
    case ACP_DONE:
        break;
    }
}

void acp_event(Acp *acp, Reply *reply, Json message)
{
    if (message.begin == NULL || *message.begin != '{') {
        return;
    }
    Json method = json_member(message, "method");
    if (method.begin != NULL && *method.begin == '"') {
        Json id = json_member(message, "id");
        if (id.begin == NULL) {
            if (json_is(method, "session/update")) {
                handle_update(acp, reply, json_member(message, "params"));
            }
        } else if (valid_id(id)) {
            if (json_is(method, "session/request_permission")) {
                handle_permission(acp, id, json_member(message, "params"));
            } else {
                send_method_not_found(acp, id);
            }
        }
        return;
    }
    handle_response(acp, reply, message);
}
