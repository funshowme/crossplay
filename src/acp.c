#include "acp.h"
#include "files.h"
#include "lang.h"
#include "text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum {
    MAX_TOOLS = 256,
    MAX_NAMED = 6           /* models that are named when the chosen one does not exist */
};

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

static void clear_doing(Reply *reply)
{
    list_free(&reply->doing);
    reply_doing(reply);
}

static void fail_acp(Acp *acp, Reply *reply, Failure failure, const char *message)
{
    acp->phase = ACP_DONE;
    acp->waiting_id = 0;
    acp->failed = true;
    clear_doing(reply);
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
                "\"clientInfo\":{\"name\":\"crossplay\",\"title\":\"Crossplay\",\"version\":");
    json_add_string(&acp->out, CROSSPLAY_VERSION);
    buffer_text(&acp->out, "}");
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

static void free_tool(AcpTool *tool)
{
    free(tool->id);
    free(tool->kind);
    free(tool->target);
    list_free(&tool->paths);
    list_free(&tool->shown);
    *tool = (AcpTool){0};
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
    free(acp->message_id);
    for (size_t i = 0; i < acp->step_count; i++) {
        free(acp->steps[i].method);
        free(acp->steps[i].key);
        free(acp->steps[i].value);
    }
    for (size_t i = 0; i < acp->tool_count; i++) {
        free_tool(&acp->tools[i]);
    }
    free(acp->tools);
    *acp = (Acp){0};
}

static bool has_drive(const char *path)
{
    return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z'))
        && path[1] == ':';
}

/* Normalizes a path by collapsing "." and ".." without touching the disk. Windows also knows
   \\server\folder, and for long paths \\?\C:\folder and \\?\UNC\server\folder. */
static bool normalize_path(Buffer *out, const char *path, bool windows)
{
    char prefix[4] = "";
    size_t root_len = 0;
    size_t fixed = 0;           /* so many parts that ".." cannot leave */
    bool is_long = windows && strncmp(path, "\\\\?\\", 4) == 0;
    path += is_long ? 4 : 0;
    bool server = is_long ? strlen(path) >= 4 && text_same(path, "UNC\\", 4)
        : windows && (path[0] == '/' || path[0] == '\\') && (path[1] == '/' || path[1] == '\\');
    if (server) {
        memcpy(prefix, "//", 2);
        root_len = 2;
        fixed = 2;
        path += is_long ? 4 : 2;
    } else if (windows && has_drive(path)
               && (path[2] == '/' || path[2] == '\\' || path[2] == '\0')) {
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
            if (depth > fixed) {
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
    return (has_drive(path) && (path[2] == '\\' || path[2] == '/'))
        || (path[0] == '\\' && path[1] == '\\');
#endif
}

static bool path_is_absolute(const char *path, bool windows)
{
    return path[0] == '/' || (windows && (path[0] == '\\' || has_drive(path)));
}

/* Returns the path in a file:// address, or NULL when it is not a plain one. */
static const char *skip_file_scheme(const char *path, bool windows)
{
    if (strlen(path) < 7 || !text_same(path, "file://", 7)) {
        return path;
    }
    path += 7;
    if (windows && path[0] == '/' && path[1] != '\0' && path[2] == ':') {
        path++;
    }
    return strchr(path, '%') == NULL && path_is_absolute(path, windows) ? path : NULL;
}

/* Follows the links in path. What does not exist yet stays as it is. Returns NULL for a link
   to something that is not there, because writing to it would make a file somewhere else. */
static char *follow_links(const char *path)
{
    /* A whole drive can lead somewhere else, too: "C:\" or "\\?\C:\". */
    size_t drive = strncmp(path, "\\\\?\\", 4) == 0 ? 4 : 0;
    drive = has_drive(path + drive) ? drive + 3 : 0;
    for (size_t end = strlen(path); end >= 2 && end >= drive; end--) {
        if (path[end] != '\0' && path[end] != '/' && path[end] != '\\' && end != drive) {
            continue;
        }
        char *part = copy_bytes(path, end);
        char *real = file_resolve(part);
        bool broken = real == NULL && file_is_link(part);
        free(part);
        if (broken) {
            return NULL;
        }
        if (real != NULL) {
            Buffer full = {0};
            buffer_format(&full, "%s/%s", real, path + end);
            free(real);
            return full.data;
        }
    }
    return copy_text(path);
}

/* Both have to be normalized. */
static bool begins_with(const Buffer *path, const Buffer *folder, bool windows)
{
    if (path->size < folder->size) {
        return false;
    }
    bool same = windows ? text_same(path->data, folder->data, folder->size)
        : memcmp(path->data, folder->data, folder->size) == 0;
    return same && (path->size == folder->size || folder->data[folder->size - 1] == '/'
                    || path->data[folder->size] == '/');
}

static bool leads_inside(const Buffer *folder, const char *path, bool windows)
{
    char *real = follow_links(path);
    Buffer full = {0};
    bool inside = real != NULL && normalize_path(&full, real, windows)
        && begins_with(&full, folder, windows);
    free(real);
    buffer_free(&full);
    return inside;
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
    path = skip_file_scheme(path, windows);
    if (path == NULL) {
        return false;
    }
    Buffer full = {0};
    if (!path_is_absolute(path, windows)) {
        buffer_format(&full, "%s/", folder);
    }
    buffer_text(&full, path);
    char *real = follow_links(folder);
    Buffer given = {0};         /* the folder as it is written */
    Buffer base = {0};          /* the folder without links */
    Buffer tidy = {0};
    /* Windows logs in to another computer just to look at a path there. So the name of that
       computer and the folder have to fit before anything is opened. */
    bool inside = real != NULL && normalize_path(&given, folder, windows)
        && normalize_path(&base, real, windows) && normalize_path(&tidy, full.data, windows)
        && (strncmp(tidy.data, "//", 2) != 0 || begins_with(&tidy, &given, windows)
            || begins_with(&tidy, &base, windows));
    /* Some programs follow a link before "..", and others the other way round. */
    inside = inside && leads_inside(&base, full.data, windows)
        && leads_inside(&base, tidy.data, windows);
    free(real);
    buffer_free(&given);
    buffer_free(&base);
    buffer_free(&full);
    buffer_free(&tidy);
    return inside;
}

static void add_unique_path(List *paths, const char *path)
{
    if (paths != NULL && path != NULL && *path != '\0' && !list_has(paths, path)) {
        list_add(paths, path);
    }
}

static void note_path(const char *folder, const char *path, bool *found, bool *outside,
                      List *paths)
{
    if (path == NULL || *path == '\0') {
        return;
    }
    if (found != NULL) {
        *found = true;
    }
    if (outside != NULL && !path_inside_folder(folder, path)) {
        *outside = true;
    }
    add_unique_path(paths, path);
}

static void scan_raw_keys(const char *folder, Json raw, const char *const keys[], size_t count,
                          bool *found, bool *outside, List *paths)
{
    for (size_t i = 0; i < count; i++) {
        Json value = json_member(raw, keys[i]);
        if (value.begin == NULL) {
            continue;
        }
        if (*value.begin == '"') {
            char *path = json_string(value);
            note_path(folder, path, found, outside, paths);
            free(path);
        } else if (*value.begin == '[') {
            Json arr = json_items(value);
            for (Json elem; (elem = json_next(&arr)).begin != NULL;) {
                char *path = json_string(elem);
                note_path(folder, path, found, outside, paths);
                free(path);
            }
        }
    }
}

/* Scans locations, diff content and rawInput for paths and checks whether any escape folder.
   When paths is non-NULL, also records the tool's file paths for completion reporting. */
static void scan_tool_paths(const char *folder, Json tool_call, const char *kind,
                            bool *found, bool *outside, List *paths)
{
    static const char *const file_keys[] = {
        "file_path", "path", "Path", "AbsolutePath", "TargetFile", "filePath", "target_file",
        "new_path", "old_path", "file", "paths", "files"
    };
    static const char *const dir_keys[] = {"directory", "dir", "cwd"};
    static const char *const move_keys[] = {"destination", "src", "dst", "source", "target"};

    bool is_read = kind != NULL && strcmp(kind, "read") == 0;
    bool is_move = kind != NULL && strcmp(kind, "move") == 0;
    bool is_file_kind = is_read || is_move
        || (kind != NULL && (strcmp(kind, "edit") == 0 || strcmp(kind, "delete") == 0));
    bool got_explicit = false;

    Json locs = json_items(json_member(tool_call, "locations"));
    for (Json item; (item = json_next(&locs)).begin != NULL;) {
        char *path = json_string(json_member(item, "path"));
        if (path != NULL && *path != '\0') {
            got_explicit = true;
            note_path(folder, path, found, outside, paths);
        }
        free(path);
    }
    Json content = json_items(json_member(tool_call, "content"));
    for (Json item; (item = json_next(&content)).begin != NULL;) {
        if (json_is(json_member(item, "type"), "diff")) {
            char *path = json_string(json_member(item, "path"));
            if (path != NULL && *path != '\0') {
                if (!is_read) {
                    got_explicit = true;
                }
                note_path(folder, path, found, outside, is_read ? NULL : paths);
            }
            free(path);
        }
    }
    Json raw = json_member(tool_call, "rawInput");
    if (raw.begin != NULL && *raw.begin == '{') {
        List *raw_paths = (paths != NULL && is_file_kind && !got_explicit) ? paths : NULL;
        scan_raw_keys(folder, raw, file_keys, sizeof(file_keys) / sizeof(*file_keys),
                      found, outside, raw_paths);
        /* A folder to work in does not say which file it is about. */
        scan_raw_keys(folder, raw, dir_keys, sizeof(dir_keys) / sizeof(*dir_keys),
                      NULL, outside, NULL);
        if (is_move) {
            scan_raw_keys(folder, raw, move_keys, sizeof(move_keys) / sizeof(*move_keys),
                          found, outside, raw_paths);
        }
    }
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
    if (!create) {
        return NULL;
    }
    if (acp->tool_count >= MAX_TOOLS) {
        /* Forget the oldest entry so later tools keep recording their files. */
        free_tool(&acp->tools[0]);
        memmove(&acp->tools[0], &acp->tools[1], (acp->tool_count - 1) * sizeof(*acp->tools));
        acp->tool_count--;
    } else {
        acp->tools = must_realloc(acp->tools, (acp->tool_count + 1) * sizeof(*acp->tools));
    }
    AcpTool *tool = &acp->tools[acp->tool_count++];
    *tool = (AcpTool){.id = copy_text(id)};
    return tool;
}

static bool has_raw_command(Json raw)
{
    if (raw.begin == NULL || *raw.begin != '{') {
        return false;
    }
    static const char *const keys[] = {"command", "CommandLine", "cmd", "script"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
        Json val = json_member(raw, keys[i]);
        if (val.begin == NULL) {
            continue;
        }
        if (*val.begin == '"') {
            char *text = json_string(val);
            bool nonempty = text != NULL && *text != '\0';
            free(text);
            if (nonempty) {
                return true;
            }
        } else if (*val.begin == '[') {
            Json arr = json_items(val);
            for (Json part; (part = json_next(&arr)).begin != NULL;) {
                char *word = json_string(part);
                bool nonempty = word != NULL && *word != '\0';
                free(word);
                if (nonempty) {
                    return true;
                }
            }
        }
    }
    return false;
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
    const char *k = tool->kind == NULL ? "" : tool->kind;
    /* A new list of places takes the place of the earlier one. */
    Json places = json_items(json_member(tool_call, "locations"));
    if (json_next(&places).begin != NULL) {
        list_free(&tool->paths);
    }
    scan_tool_paths(acp->folder, tool_call, k, &tool->has_path, &tool->outside, &tool->paths);
    if (has_raw_command(json_member(tool_call, "rawInput"))) {
        tool->has_command = true;
    }
    char *target = NULL;
    if (strcmp(k, "execute") == 0) {
        target = extract_command(json_member(tool_call, "rawInput"));
    } else if (strcmp(k, "read") == 0 || strcmp(k, "edit") == 0
               || strcmp(k, "delete") == 0 || strcmp(k, "move") == 0) {
        if (tool->paths.count != 0) {
            target = copy_text(tool->paths.items[tool->paths.count - 1]);
        }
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

static void set_message_id(Acp *acp, const char *id)
{
    free(acp->message_id);
    acp->message_id = id != NULL && *id != '\0' ? copy_text(id) : NULL;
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
    char *msg_id = json_string(json_member(update, "messageId"));
    bool known = msg_id != NULL && *msg_id != '\0' && acp->message_id != NULL;
    bool same_msg = known && strcmp(msg_id, acp->message_id) == 0;
    if (known && !same_msg) {
        acp->has_segment = false;
    }
    if (acp->has_segment || same_msg) {
        acp->reset_text = false;
        acp->has_segment = true;
        buffer_clear(&acp->pending_text);
        buffer_add(&reply->text, clean.data, clean.size);
        if (msg_id != NULL && *msg_id != '\0') {
            set_message_id(acp, msg_id);
        }
        update_status_from_text(reply);
    } else {
        buffer_add(&acp->pending_text, clean.data, clean.size);
        size_t len = acp->pending_text.size;
        const char *start = text_trim(buffer_string(&acp->pending_text), &len);
        if (len != 0) {
            if (acp->reset_text) {
                buffer_clear(&reply->text);
                acp->reset_text = false;
            } else if (reply->text.size != 0) {
                buffer_text(&reply->text, "\n\n");
            }
            /* Keep any trailing whitespace from this chunk so the next chunk joins cleanly. */
            buffer_add(&reply->text, start,
                       (size_t)(acp->pending_text.data + acp->pending_text.size - start));
            buffer_clear(&acp->pending_text);
            set_message_id(acp, msg_id);
            acp->has_segment = true;
            update_status_from_text(reply);
        }
    }
    free(msg_id);
    buffer_free(&clean);
}

static void report_tool_paths(Reply *reply, const AcpTool *tool, Json tool_call, bool is_read,
                              ToolState state)
{
    if (tool != NULL && tool->paths.count != 0) {
        for (size_t i = 0; i < tool->paths.count; i++) {
            if (is_read) {
                reply_read(reply, tool->paths.items[i], state);
            } else {
                reply_changed(reply, tool->paths.items[i], state);
            }
        }
        return;
    }
    List paths = {0};
    scan_tool_paths(reply->folder, tool_call, is_read ? "read" : "edit", NULL, NULL, &paths);
    for (size_t i = 0; i < paths.count; i++) {
        if (is_read) {
            reply_read(reply, paths.items[i], state);
        } else {
            reply_changed(reply, paths.items[i], state);
        }
    }
    const char *fallback = tool != NULL && tool->target != NULL ? tool->target : "";
    if (paths.count == 0 && *fallback != '\0') {
        if (is_read) {
            reply_read(reply, fallback, state);
        } else {
            reply_changed(reply, fallback, state);
        }
    }
    list_free(&paths);
}

static void clear_tool_shown(AcpTool *tool, Reply *reply)
{
    if (tool == NULL || tool->shown.count == 0) {
        return;
    }
    for (size_t i = 0; i < tool->shown.count; i++) {
        list_remove(&reply->doing, tool->shown.items[i]);
    }
    list_free(&tool->shown);
    reply_doing(reply);
}

static void run_tool_report(Reply *reply, const AcpTool *tool, Json update, const char *kind,
                            const char *target, ToolState state)
{
    if (strcmp(kind, "read") == 0) {
        report_tool_paths(reply, tool, update, true, state);
    } else if (strcmp(kind, "edit") == 0 || strcmp(kind, "delete") == 0
               || strcmp(kind, "move") == 0) {
        report_tool_paths(reply, tool, update, false, state);
    } else if (strcmp(kind, "execute") == 0) {
        reply_ran(reply, target, state);
    } else if (strcmp(kind, "think") != 0) {
        const char *action = strcmp(kind, "search") == 0 ? T("正在搜尋", "searching for")
            : strcmp(kind, "fetch") == 0 ? T("正在讀取", "reading")
            : T("正在使用工具", "using");
        Buffer clean = {0};
        text_clean(&clean, target, strlen(target));
        reply_status(reply, action, buffer_string(&clean), state);
        buffer_free(&clean);
    }
}

static void handle_tool_update(Acp *acp, Reply *reply, Json update, bool is_new)
{
    AcpTool *tool = record_tool(acp, update);
    if (tool == NULL) {
        return;
    }
    if (is_new) {
        acp->reset_text = true;
        acp->has_segment = false;
        buffer_clear(&acp->pending_text);
    }
    Json status = json_member(update, "status");
    bool running = json_is(status, "in_progress");
    bool done = json_is(status, "completed");
    bool failed = json_is(status, "failed");
    bool canceled = json_is(status, "cancelled") || json_is(status, "canceled");
    const char *kind = tool->kind != NULL ? tool->kind : "";
    /* A tool of any kind can supply a command, even in a later update without a status. What was
       canceled while it waited never began, and what was refused only if it says it is done. */
    bool command = tool->has_command || strcmp(kind, "execute") == 0;
    tool->started = tool->started || running || done || failed;
    if (command && tool->started && (!tool->refused || done)) {
        reply->acted = true;
        reply->command_started = true;
    }
    ToolState state;
    if (done) {
        state = TOOL_DONE;
    } else if (failed || canceled) {
        state = TOOL_FAILED;
    } else if (json_is(status, "pending") || running
               || (is_new && (status.begin == NULL || *status.begin == 'n'))) {
        state = TOOL_STARTED;
    } else {
        return;     /* metadata-only update or unknown status: keep current state */
    }
    if (tool->reported) {
        return;
    }
    if (tool->refused && state != TOOL_DONE) {
        clear_tool_shown(tool, reply);
        if (state == TOOL_FAILED) {
            tool->reported = true;
        }
        return;
    }
    if (state != TOOL_STARTED) {
        tool->reported = true;
    }
    const char *target = tool->target != NULL ? tool->target : "";
    bool command_started = reply->command_started;
    clear_tool_shown(tool, reply);
    if (state != TOOL_STARTED) {
        /* Its own lines are gone already. Another tool may show the same one and still run. */
        List others = reply->doing;
        reply->doing = (List){0};
        run_tool_report(reply, tool, update, kind, target, state);
        reply->command_started = command_started;
        reply->doing = others;
        reply_doing(reply);
        return;
    }
    size_t before = reply->doing.count;
    bool acted = reply->acted;
    run_tool_report(reply, tool, update, kind, target, state);
    reply->command_started = command_started;
    if (!running) {
        reply->acted = acted;       /* it only waits, maybe for a permission */
    }
    for (size_t i = before; i < reply->doing.count; i++) {
        list_add(&tool->shown, reply->doing.items[i]);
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

/* Whether params carries the exact string sessionId of the active prompt. */
static bool same_session(const Acp *acp, Json params)
{
    if (acp->phase != ACP_PROMPT || acp->session == NULL) {
        return false;
    }
    Json sid = json_member(params, "sessionId");
    if (sid.begin == NULL || *sid.begin != '"') {
        return false;
    }
    char *text = json_string(sid);
    bool match = text != NULL && strcmp(text, acp->session) == 0;
    free(text);
    return match;
}

static void handle_update(Acp *acp, Reply *reply, Json params)
{
    if (!same_session(acp, params)) {
        return;
    }
    Json update = json_member(params, "update");
    Json kind = json_member(update, "sessionUpdate");
    if (json_is(kind, "agent_message_chunk")) {
        handle_text_chunk(acp, reply, update);
    } else if (json_is(kind, "tool_call")) {
        handle_tool_update(acp, reply, update, true);
    } else if (json_is(kind, "tool_call_update")) {
        handle_tool_update(acp, reply, update, false);
    }
}

static bool is_read_kind(const char *kind)
{
    return strcmp(kind, "read") == 0 || strcmp(kind, "search") == 0
        || strcmp(kind, "think") == 0 || strcmp(kind, "fetch") == 0;
}

static bool is_write_kind(const char *kind)
{
    return strcmp(kind, "edit") == 0 || strcmp(kind, "delete") == 0 || strcmp(kind, "move") == 0;
}

/* What nobody can judge, such as sending a mail with an MCP tool, has another kind or none. */
static bool is_known_kind(const char *kind)
{
    return is_read_kind(kind) || is_write_kind(kind) || strcmp(kind, "execute") == 0
        || strcmp(kind, "switch_mode") == 0;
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

static void send_permission_outcome(Acp *acp, Json id, const char *chosen)
{
    buffer_text(&acp->out, "{\"jsonrpc\":\"2.0\",\"id\":");
    buffer_add(&acp->out, id.begin, (size_t)(id.end - id.begin));
    if (chosen != NULL) {
        buffer_text(&acp->out, ",\"result\":{\"outcome\":{\"outcome\":\"selected\",");
        add_member_string(&acp->out, "optionId", chosen, false);
        buffer_text(&acp->out, "}}}\n");
    } else {
        buffer_text(&acp->out, ",\"result\":{\"outcome\":{\"outcome\":\"cancelled\"}}}\n");
    }
}

static void handle_permission(Acp *acp, Reply *reply, Json id, Json params)
{
    if (!same_session(acp, params)) {
        send_permission_outcome(acp, id, NULL);
        return;
    }
    Json tool_call = json_member(params, "toolCall");
    if (acp->cancelled) {
        char *tool_id = json_string(json_member(tool_call, "toolCallId"));
        AcpTool *tool = find_tool(acp, tool_id, false);
        free(tool_id);
        if (tool != NULL) {
            tool->refused = true;
            clear_tool_shown(tool, reply);
        }
        send_permission_outcome(acp, id, NULL);
        return;
    }
    AcpTool *tool = record_tool(acp, tool_call);
    char *inline_kind = json_string(json_member(tool_call, "kind"));
    const char *kind = inline_kind != NULL && *inline_kind != '\0' ? inline_kind
        : tool != NULL && tool->kind != NULL ? tool->kind : "";

    bool has_path = tool != NULL && tool->has_path;
    bool outside = tool != NULL && tool->outside;
    bool has_command = tool != NULL && tool->has_command;
    if (tool == NULL) {
        scan_tool_paths(acp->folder, tool_call, kind, &has_path, &outside, NULL);
        has_command = has_raw_command(json_member(tool_call, "rawInput"));
    }

    /* A command without any file is treated as a command, no matter what the program calls it. */
    if (has_command && !has_path) {
        kind = "execute";
    }

    bool allowed = false;
    if (acp->can == CAN_RUN) {
        allowed = is_known_kind(kind);
    } else if (acp->can == CAN_EDIT) {
        if (is_write_kind(kind)) {
            allowed = has_path && !outside;
        } else if (is_read_kind(kind)) {
            allowed = !outside;
        }
    } else {
        allowed = is_read_kind(kind) && !outside;
    }
    bool command = has_command || strcmp(kind, "execute") == 0;
    bool harmless = is_read_kind(kind) && !command;
    free(inline_kind);

    Json options = json_member(params, "options");
    char *chosen = NULL;
    bool granted = false;
    if (allowed) {
        chosen = find_option(options, "allow_once");
        granted = chosen != NULL;
        reply->acted = reply->acted || (granted && !harmless);
        reply->command_started = reply->command_started || (granted && command);
    }
    if (chosen == NULL) {
        chosen = find_option(options, "reject_once");
    }
    if (tool != NULL) {
        tool->refused = !granted;
        if (!granted) {
            clear_tool_shown(tool, reply);
        }
    }
    send_permission_outcome(acp, id, chosen);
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

static const char *const readonly_modes[] = {
    "read-only", "read_only", "readonly", "ask", "plan"
};

static bool is_readonly_mode(const char *id)
{
    if (id == NULL) {
        return false;
    }
    for (size_t i = 0; i < sizeof(readonly_modes) / sizeof(*readonly_modes); i++) {
        if (same_word(id, readonly_modes[i])) {
            return true;
        }
    }
    return false;
}

static bool has_word_ci(const char *text, const char *needle)
{
    size_t nlen = strlen(needle);
    size_t tlen = strlen(text);
    for (size_t i = 0; i + nlen <= tlen; i++) {
        if (text_same(text + i, needle, nlen)) {
            return true;
        }
    }
    return false;
}

static bool is_bypass_mode(const char *id)
{
    static const char *const unsafe[] = {
        "yolo", "bypass", "full", "danger", "unsafe", "skip", "trust",
        "dontask", "dont-ask", "dont_ask",
        "auto-approve", "auto_approve", "autoapprove"
    };
    if (id == NULL || *id == '\0') {
        return true;
    }
    for (size_t i = 0; i < sizeof(unsafe) / sizeof(*unsafe); i++) {
        if (has_word_ci(id, unsafe[i])) {
            return true;
        }
    }
    return false;
}

/* Finds the first normal (neither read-only nor approval-bypassing) select value. */
static char *find_normal_select_value(Json options)
{
    Json items = json_items(options);
    for (Json item; (item = json_next(&items)).begin != NULL;) {
        Json nested = json_member(item, "options");
        if (nested.begin != NULL && *nested.begin == '[') {
            char *found = find_normal_select_value(nested);
            if (found != NULL) {
                return found;
            }
            continue;
        }
        char *val = json_string(json_member(item, "value"));
        if (val != NULL && *val != '\0' && !is_readonly_mode(val) && !is_bypass_mode(val)) {
            return val;
        }
        free(val);
    }
    return NULL;
}

static char *find_normal_mode(Json available)
{
    Json items = json_items(available);
    for (Json m; (m = json_next(&items)).begin != NULL;) {
        char *mid = json_string(json_member(m, "id"));
        if (mid != NULL && *mid != '\0' && !is_readonly_mode(mid) && !is_bypass_mode(mid)) {
            return mid;
        }
        free(mid);
    }
    return NULL;
}

static void plan_mode_step(Acp *acp, Json result, Json configs)
{
    /* A character that could only read before may still be in the mode for plans. In all other
       cases the program keeps the mode that it starts with. */
    Json opt = find_config_option(configs, "mode");
    if (opt.begin != NULL) {
        char *opt_id = json_string(json_member(opt, "id"));
        char *current = json_string(json_member(opt, "currentValue"));
        char *val = NULL;
        if (acp->can == CAN_READ) {
            for (size_t i = 0; i < sizeof(readonly_modes) / sizeof(*readonly_modes) && val == NULL;
                 i++) {
                val = find_select_value(json_member(opt, "options"), readonly_modes[i], false);
            }
        } else if (acp->want_session != NULL && same_word(current, "plan")) {
            val = find_normal_select_value(json_member(opt, "options"));
        }
        if (opt_id != NULL && val != NULL && (current == NULL || strcmp(current, val) != 0)) {
            add_step(acp, "session/set_config_option", opt_id, val, false);
        }
        free(opt_id);
        free(current);
        free(val);
        return;
    }

    Json modes = json_member(result, "modes");
    char *current = json_string(json_member(modes, "currentModeId"));
    char *chosen = NULL;
    if (acp->can == CAN_READ) {
        for (size_t i = 0; i < sizeof(readonly_modes) / sizeof(*readonly_modes) && chosen == NULL;
             i++) {
            Json avail = json_items(json_member(modes, "availableModes"));
            for (Json m; (m = json_next(&avail)).begin != NULL;) {
                char *mid = json_string(json_member(m, "id"));
                if (mid != NULL && same_word(mid, readonly_modes[i])) {
                    chosen = mid;
                    break;
                }
                free(mid);
            }
        }
    } else if (acp->want_session != NULL && same_word(current, "plan")) {
        chosen = find_normal_mode(json_member(modes, "availableModes"));
    }
    if (chosen != NULL && (current == NULL || strcmp(current, chosen) != 0)) {
        add_step(acp, "session/set_mode", chosen, NULL, false);
    }
    free(current);
    free(chosen);
}

static void add_select_values(Buffer *out, Json options, size_t *count)
{
    Json items = json_items(options);
    for (Json item; *count <= MAX_NAMED && (item = json_next(&items)).begin != NULL;) {
        Json nested = json_member(item, "options");
        if (nested.begin != NULL && *nested.begin == '[') {
            add_select_values(out, nested, count);
            continue;
        }
        char *value = json_string(json_member(item, "value"));
        if (value != NULL && *value != '\0') {
            ++*count;
            buffer_format(out, "%s%s", *count == 1 ? "" : T("、", ", "),
                          *count > MAX_NAMED ? "…" : value);
        }
        free(value);
    }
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
            Buffer text = {0};
            size_t count = 0;
            buffer_format(&text, T("沒有 %s 這個模型。可以寫：", "There is no model %s. You can write: "),
                          acp->model);
            add_select_values(&text, json_member(opt, "options"), &count);
            fail_acp(acp, reply, FAIL_MODEL, text.data);
            buffer_free(&text);
            free(opt_id);
            free(current);
            free(val);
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

    plan_mode_step(acp, result, configs);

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

/* ACP session ids are opaque strings. Reject empty, control characters, and overlong ids. */
static bool valid_session_id(const char *id)
{
    if (id == NULL || *id == '\0' || strlen(id) > 256) {
        return false;
    }
    for (const char *p = id; *p != '\0';) {
        Glyph g = text_glyph(p);
        if (g.code < 0x20 || (g.code >= 0x7f && g.code < 0xa0)) {
            return false;
        }
        p += g.bytes;
    }
    return true;
}

static void report_session(Reply *reply, const char *session_id)
{
    if (!valid_session_id(session_id)) {
        return;
    }
    free(reply->session);
    reply->session = copy_text(session_id);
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
        next_request(acp, acp->can_resume ? "session/resume" : "session/load");
        add_member_string(&acp->out, "sessionId", acp->want_session, false);
        add_member_string(&acp->out, "cwd", acp->folder, true);
        buffer_text(&acp->out, ",\"mcpServers\":[]");
        end_message(acp);
    } else {
        next_request(acp, "session/new");
        add_member_string(&acp->out, "cwd", acp->folder, false);
        buffer_text(&acp->out, ",\"mcpServers\":[]");
        end_message(acp);
    }
}

static void handle_session_result(Acp *acp, Reply *reply, Json result)
{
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
    Tokens turn = read_usage(json_member(result, "usage"));
    if (turn.known) {
        reply->tokens = turn;
    }
    finalize_text(reply);
    clear_doing(reply);
    acp->phase = ACP_DONE;
    acp->waiting_id = 0;

    char *reason = json_string(json_member(result, "stopReason"));
    if (reason == NULL || *reason == '\0') {
        free(reason);
        fail_acp(acp, reply, FAIL_OTHER,
                 T("AI 沒有正常結束，可能只收到一部分",
                   "The AI did not finish properly, so part of the answer may be missing"));
        return;
    }
    if (strcmp(reason, "end_turn") == 0) {
        reply->finished = true;
    } else if (strcmp(reason, "cancelled") == 0) {
        if (acp->cancelled) {
            reply->failure = FAIL_STOPPED;
        } else if (reply->text.size != 0) {
            reply->finished = true;
        } else {
            fail_acp(acp, reply, FAIL_OTHER,
                     T("AI 取消了這次回答", "The AI cancelled this answer"));
        }
    } else if (reply->text.size != 0) {
        reply->finished = true;
    } else if (strcmp(reason, "max_tokens") == 0) {
        fail_acp(acp, reply, FAIL_OTHER,
                 T("達到長度上限，沒有留下回答",
                   "Reached the token limit without an answer"));
    } else if (strcmp(reason, "max_turn_requests") == 0) {
        fail_acp(acp, reply, FAIL_OTHER,
                 T("工具呼叫次數達到上限，沒有留下回答",
                   "Reached the tool-call limit without an answer"));
    } else if (strcmp(reason, "refusal") == 0) {
        fail_acp(acp, reply, FAIL_OTHER,
                 T("AI 拒絕回答這個問題", "The AI refused to answer"));
    } else {
        Buffer msg = {0};
        buffer_format(&msg, T("AI 提前停止（%s），沒有留下回答",
                              "The AI stopped early (%s) without an answer"), reason);
        fail_acp(acp, reply, FAIL_OTHER, msg.data);
        buffer_free(&msg);
    }
    free(reason);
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
                handle_permission(acp, reply, id, json_member(message, "params"));
            } else {
                send_method_not_found(acp, id);
            }
        }
        return;
    }
    handle_response(acp, reply, message);
}
