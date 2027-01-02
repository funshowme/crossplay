/* Pretends to be the command-line program of every AI, so that the tests cost nothing.

   The folder in MOCK_FOLDER says what to answer. Call number 2 of Claude reads claude-2.txt,
   or claude.txt when that file does not exist. Lines that start with "!" are instructions,
   the others are the answer. What the mock received is saved as claude-2.args and
   claude-2.input. */

#include "files.h"
#include "json.h"
#include "process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include "win_utf.h"
#include <fcntl.h>
#include <io.h>
#else
#include <signal.h>
#include <unistd.h>
#endif

static const char *ai;
static const char *session;
static const char *usage;    /* JSON after "!usage", for the next result or step */
static int step;

static bool is(const char *id)
{
    return strcmp(ai, id) == 0;
}

/* "$" inserts a JSON string. "#" adds the optional token counts once. */
static void print_event(const char *format, const char *first, const char *second)
{
    Buffer line = {0};
    const char *values[] = {first, second};
    size_t used = 0;
    for (; *format != '\0'; format++) {
        if (*format == '$') {
            json_add_string(&line, values[used++]);
        } else if (*format == '#') {
            if (usage != NULL) {
                buffer_format(&line, ",\"%s\":%s", is("opencode") ? "tokens" : "usage", usage);
                usage = NULL;
            }
        } else {
            buffer_add(&line, format, 1);
        }
    }
    buffer_text(&line, "\n");
    fwrite(line.data, 1, line.size, stdout);
    fflush(stdout);
    buffer_free(&line);
}

static void start(void)
{
    if (is("claude") || is("grok")) {
        print_event("{\"type\":\"system\",\"subtype\":\"hook_started\",\"session_id\":$}", session, NULL);
        print_event("{\"type\":\"system\",\"subtype\":\"init\",\"session_id\":$}", session, NULL);
        print_event("{\"type\":\"rate_limit_event\",\"rate_limit_info\":{\"status\":\"allowed\"}}",
                    NULL, NULL);
    } else if (is("codex")) {
        print_event("{\"type\":\"thread.started\",\"thread_id\":$}", session, NULL);
        print_event("{\"type\":\"turn.started\"}", NULL, NULL);
    } else if (is("agy")) {
        print_event("{\"event\":\"init\",\"conversation_id\":$}", session, NULL);
        print_event("{\"event\":\"step_update\",\"step_update\":{\"state\":\"DONE\","
                    "\"step_type\":\"user_input\"}}", NULL, NULL);
    } else if (is("opencode")) {
        print_event("{\"type\":\"step_start\",\"sessionID\":$,\"part\":{\"type\":\"step-start\"}}",
                    session, NULL);
    }
}

/* Reports a tool twice: when it starts and when it is done. */
static void use_tool(bool change, const char *target)
{
    char id[32];
    snprintf(id, sizeof(id), "tool_%d", ++step);
    if (is("claude") || is("grok")) {
        Buffer format = {0};
        buffer_format(&format, "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":"
                      "\"tool_use\",\"id\":$,\"name\":\"%s\",\"input\":{\"%s\":$}}]},"
                      "\"parent_tool_use_id\":null}",
                      change ? "Write" : is("grok") ? "run_terminal_cmd" : "Bash",
                      change ? "file_path" : "command");
        print_event(format.data, id, target);
        buffer_free(&format);
        print_event("{\"type\":\"user\",\"message\":{\"content\":[{\"tool_use_id\":$,"
                    "\"type\":\"tool_result\",\"content\":\"ok\",\"is_error\":false}]}}", id, NULL);
    } else if (is("codex")) {
        for (int done = 0; done < 2; done++) {
            Buffer format = {0};
            buffer_format(&format, "{\"type\":\"item.%s\",\"item\":{\"id\":$,", done ? "completed"
                                                                                  : "started");
            buffer_text(&format, change
                ? "\"type\":\"file_change\",\"changes\":[{\"path\":$,\"kind\":\"add\"}],"
                : "\"type\":\"command_execution\",\"command\":$,");
            buffer_text(&format, done ? "\"exit_code\":0,\"status\":\"completed\"}}"
                                      : "\"exit_code\":null,\"status\":\"in_progress\"}}");
            print_event(format.data, id, target);
            buffer_free(&format);
        }
    } else if (is("agy")) {
        for (int done = 0; done < 2; done++) {
            Buffer format = {0};
            buffer_format(&format, "{\"event\":\"step_update\",\"step_update\":{\"state\":\"%s\","
                          "\"step_type\":\"tool\",\"tool_name\":\"%s\",\"tool_info\":{\"parameters\":"
                          "{\"%s\":$}}}}", done ? "DONE" : "ACTIVE",
                          change ? "write_file" : "run_command", change ? "Path" : "CommandLine");
            print_event(format.data, target, NULL);
            buffer_free(&format);
        }
    } else if (is("opencode")) {
        print_event(change
            ? "{\"type\":\"tool_use\",\"sessionID\":$,\"part\":{\"tool\":\"write\",\"state\":"
              "{\"status\":\"completed\",\"input\":{\"path\":$}}}}"
            : "{\"type\":\"tool_use\",\"sessionID\":$,\"part\":{\"tool\":\"shell\",\"state\":"
              "{\"status\":\"completed\",\"input\":{\"command\":$}}}}", session, target);
        print_event("{\"type\":\"step_finish\",\"sessionID\":$,\"part\":"
                    "{\"reason\":\"tool-calls\"#}}", session, NULL);
        print_event("{\"type\":\"step_start\",\"sessionID\":$,\"part\":{}}", session, NULL);
    }
}

static void answer(const char *text)
{
    if (is("claude") || is("grok")) {
        print_event("{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":$}]},"
                    "\"parent_tool_use_id\":null}", text, NULL);
        print_event("{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":false,"
                    "\"result\":$,\"session_id\":$#}", text, session);
    } else if (is("codex")) {
        print_event("{\"type\":\"item.completed\",\"item\":{\"id\":\"last\",\"type\":\"agent_message\","
                    "\"text\":$}}", text, NULL);
        print_event("{\"type\":\"turn.completed\"#}", NULL, NULL);
    } else if (is("agy")) {
        print_event("{\"event\":\"result\",\"result\":{\"conversation_id\":$,\"status\":\"SUCCESS\","
                    "\"response\":$#}}", session, text);
    } else if (is("opencode")) {
        print_event("{\"type\":\"text\",\"sessionID\":$,\"part\":{\"type\":\"text\",\"text\":$}}",
                    session, text);
        print_event("{\"type\":\"step_finish\",\"sessionID\":$,\"part\":{\"reason\":\"stop\"#}}",
                    session, NULL);
    } else {
        puts(text);
        fflush(stdout);
    }
}

static void fail(const char *message)
{
    if (is("claude") || is("grok")) {
        print_event("{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":true,\"result\":$}",
                    message, NULL);
    } else if (is("codex")) {
        print_event("{\"type\":\"error\",\"message\":$}", message, NULL);
        print_event("{\"type\":\"turn.failed\",\"error\":{\"message\":$}}", message, NULL);
    } else if (is("agy")) {
        print_event("{\"event\":\"result\",\"result\":{\"status\":\"ERROR\",\"error\":{\"message\":$}}}",
                    message, NULL);
    } else if (is("opencode")) {
        print_event("{\"type\":\"error\",\"error\":{\"name\":\"APIError\",\"data\":{\"message\":$}}}",
                    message, NULL);
    } else {
        fprintf(stderr, "Error: %s\n", message);
    }
    exit(1);
}

/* Waits until the test puts this file into the folder. Unlike "!sleep" this keeps the order of
   things the same on a slow computer. */
static void wait_for(const char *name)
{
    char *folder = process_getenv("MOCK_FOLDER");
    Buffer path = {0};
    Buffer text = {0};
    buffer_format(&path, "%s/%s", folder, name);
    for (int i = 0; i < 2000 && file_read(path.data, &text) != FILE_OK; i++) {
        process_sleep(10);
    }
    buffer_free(&path);
    buffer_free(&text);
    free(folder);
}

/* Simulate redirection without needing a particular shell. The AI reports only the
   command, so Crossplay has to find the file on its own. */
static void command_output(const char *command)
{
    static const char prefix[] = "echo mock > ";
    if (strncmp(command, prefix, sizeof(prefix) - 1) == 0) {
        file_write(command + sizeof(prefix) - 1, "mock\n", 5);
    }
}

/* Carries out the script of this call. Returns the exit code. */
static int play(char *script)
{
    Buffer text = {0};
    bool hang = false;
    for (char *line = script; *line != '\0';) {
        char *end = line + strcspn(line, "\r\n");
        size_t skip = strspn(end, "\r") + 1;
        bool more = *end != '\0';
        *end = '\0';
        const char *value = strchr(line, ' ');
        value = value == NULL ? "" : value + 1;
        if (*line != '!') {
            buffer_format(&text, "%s%s", text.size == 0 ? "" : "\n", line);
        } else if (strncmp(line, "!usage ", 7) == 0) {
            usage = value;
        } else if (strncmp(line, "!event ", 7) == 0) {
            puts(value);
            fflush(stdout);
        } else if (strncmp(line, "!write", 6) == 0) {
            file_write(value, "mock\n", 5);
            use_tool(true, value);
        } else if (strncmp(line, "!run", 4) == 0) {
            command_output(value);
            use_tool(false, value);
        } else if (strncmp(line, "!wait", 5) == 0) {
            wait_for(value);
        } else if (strncmp(line, "!sleep", 6) == 0) {
            process_sleep((unsigned)atoi(value));
        } else if (strncmp(line, "!stderr", 7) == 0) {
            fprintf(stderr, "%s\n", value);
        } else if (strncmp(line, "!fail", 5) == 0) {
            fail(value);
        } else if (strncmp(line, "!exit", 5) == 0) {
            return atoi(value);
        } else if (strncmp(line, "!hang", 5) == 0) {
            hang = true;
#ifndef _WIN32
        } else if (strncmp(line, "!interrupt", 10) == 0) {
            kill(getppid(), SIGINT);    /* as if the human pressed Ctrl+C */
        } else if (strncmp(line, "!noise", 6) == 0 && fork() == 0) {
            /* A server that was started in the background and keeps printing. */
            setsid();
            for (int i = 0; i < 100 && write(STDOUT_FILENO, "tick\n", 5) == 5; i++) {
                process_sleep(50);
            }
            _exit(0);
#endif
        }
        line = end + (more ? skip : 0);
    }
    answer(text.data == NULL ? "" : text.data);
    buffer_free(&text);
    if (hang) {
        process_sleep(60000);
    }
    return 0;
}

static void save_args(const char *folder, int number, int argc, char **argv)
{
    Buffer path = {0};
    Buffer text = {0};
    buffer_format(&path, "%s/%s-%d.args", folder, ai, number);
    for (int i = 1; i < argc; i++) {
        buffer_format(&text, "%s\n", argv[i]);
    }
    file_write(path.data, buffer_string(&text), text.size);
    buffer_free(&path);
    buffer_free(&text);
}

static void save_call(const char *folder, int number, int argc, char **argv)
{
    save_args(folder, number, argc, argv);
    Buffer path = {0};
    Buffer text = {0};
    if (is("grok")) {
        file_read(argv[argc - 1], &text);   /* after --prompt-file */
    }
    char bytes[4096];
    size_t count;
    while ((count = fread(bytes, 1, sizeof(bytes), stdin)) != 0) {
        buffer_add(&text, bytes, count);
    }
    buffer_format(&path, "%s/%s-%d.input", folder, ai, number);
    file_write(path.data, buffer_string(&text), text.size);
    buffer_free(&path);
    buffer_free(&text);
}

typedef struct {
    bool no_init;
    bool bad_version;
    bool garbage;
    bool auth_required;
    bool can_resume;
    bool can_load;
    bool fail_resume;
    bool has_modes;
    bool has_config;
    const char *replay;
} AcpScript;

static const char acp_configs[] =
    "[{\"id\":\"mode\",\"name\":\"Mode\",\"category\":\"mode\",\"type\":\"select\","
    "\"currentValue\":\"code\",\"options\":[{\"value\":\"code\",\"name\":\"Code\"},"
    "{\"value\":\"read-only\",\"name\":\"Read Only\"}]},"
    "{\"id\":\"model\",\"name\":\"Model\",\"category\":\"model\",\"type\":\"select\","
    "\"currentValue\":\"fast\",\"options\":[{\"value\":\"fast\",\"name\":\"Fast\"},"
    "{\"value\":\"smart\",\"name\":\"Smart\"}]},"
    "{\"id\":\"thought\",\"name\":\"Thought\",\"category\":\"thought_level\",\"type\":\"select\","
    "\"currentValue\":\"medium\",\"options\":[{\"value\":\"low\",\"name\":\"Low\"},"
    "{\"value\":\"medium\",\"name\":\"Medium\"},{\"value\":\"high\",\"name\":\"High\"}]}]";

static bool acp_read_line(Buffer *line, const char *input_path, Buffer *log)
{
    buffer_clear(line);
    int byte;
    while ((byte = getchar()) != EOF && byte != '\n') {
        char c = (char)byte;
        buffer_add(line, &c, 1);
    }
    if (byte == EOF && line->size == 0) {
        return false;
    }
    if (line->size != 0 && line->data[line->size - 1] == '\r') {
        line->data[--line->size] = '\0';
    }
    buffer_add(log, buffer_string(line), line->size);
    buffer_text(log, "\n");
    file_write(input_path, buffer_string(log), log->size);
    return true;
}

static void acp_send(const Buffer *out)
{
    fwrite(buffer_string(out), 1, out->size, stdout);
    fputc('\n', stdout);
    fflush(stdout);
}

static void acp_begin_reply(Buffer *out, Json id)
{
    buffer_text(out, "{\"jsonrpc\":\"2.0\",\"id\":");
    if (id.begin != NULL) {
        buffer_add(out, id.begin, (size_t)(id.end - id.begin));
    } else {
        buffer_text(out, "null");
    }
}

static void acp_reply_error(Json id, int code, const char *message)
{
    Buffer out = {0};
    acp_begin_reply(&out, id);
    buffer_format(&out, ",\"error\":{\"code\":%d,\"message\":", code);
    json_add_string(&out, message);
    buffer_text(&out, "}}");
    acp_send(&out);
    buffer_free(&out);
}

static void acp_send_chunk(const char *kind, const char *text)
{
    Buffer out = {0};
    buffer_text(&out, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":"
                      "{\"sessionId\":");
    json_add_string(&out, session);
    buffer_format(&out, ",\"update\":{\"sessionUpdate\":\"%s\",\"content\":"
                        "{\"type\":\"text\",\"text\":", kind);
    json_add_string(&out, text);
    buffer_text(&out, "}}}}");
    acp_send(&out);
    buffer_free(&out);
}

static void acp_send_tool(const char *kind, const char *target)
{
    char id[32];
    snprintf(id, sizeof(id), "tool_%d", ++step);
    Buffer out = {0};
    buffer_text(&out, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":"
                      "{\"sessionId\":");
    json_add_string(&out, session);
    buffer_text(&out, ",\"update\":{\"sessionUpdate\":\"tool_call\",\"toolCallId\":");
    json_add_string(&out, id);
    buffer_text(&out, ",\"kind\":");
    json_add_string(&out, kind);
    buffer_text(&out, ",\"status\":\"in_progress\"");
    if (strcmp(kind, "execute") == 0) {
        buffer_text(&out, ",\"rawInput\":{\"command\":");
        json_add_string(&out, target);
        buffer_text(&out, "}");
    } else if (*target != '\0') {
        buffer_text(&out, ",\"locations\":[{\"path\":");
        json_add_string(&out, target);
        buffer_text(&out, "}]");
    }
    buffer_text(&out, "}}}");
    acp_send(&out);

    buffer_clear(&out);
    buffer_text(&out, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":"
                      "{\"sessionId\":");
    json_add_string(&out, session);
    buffer_text(&out, ",\"update\":{\"sessionUpdate\":\"tool_call_update\",\"toolCallId\":");
    json_add_string(&out, id);
    buffer_text(&out, ",\"status\":\"completed\"}}}");
    acp_send(&out);
    buffer_free(&out);
}

static void acp_ask_permission(const char *spec, const char *input_path, Buffer *log,
                               bool *had_text)
{
    const char *space = strchr(spec, ' ');
    char *kind = space == NULL ? copy_text(spec) : copy_bytes(spec, (size_t)(space - spec));
    const char *target = space == NULL ? "" : space + 1;
    int req_id = 900 + ++step;
    char call_id[32];
    snprintf(call_id, sizeof(call_id), "perm_%d", step);

    Buffer out = {0};
    buffer_format(&out, "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"session/request_permission\","
                        "\"params\":{\"sessionId\":", req_id);
    json_add_string(&out, session);
    buffer_text(&out, ",\"toolCall\":{\"toolCallId\":");
    json_add_string(&out, call_id);
    buffer_text(&out, ",\"kind\":");
    json_add_string(&out, kind);
    if (strcmp(kind, "execute") == 0) {
        buffer_text(&out, ",\"rawInput\":{\"command\":");
        json_add_string(&out, target);
        buffer_text(&out, "}");
    } else if (*target != '\0') {
        buffer_text(&out, ",\"locations\":[{\"path\":");
        json_add_string(&out, target);
        buffer_text(&out, "}]");
    }
    buffer_text(&out, "},\"options\":[{\"optionId\":\"allow_once\",\"name\":\"Allow\","
                      "\"kind\":\"allow_once\"},{\"optionId\":\"reject_once\",\"name\":\"Deny\","
                      "\"kind\":\"reject_once\"}]}}");
    acp_send(&out);
    buffer_free(&out);

    bool allowed = false;
    Buffer reply = {0};
    while (acp_read_line(&reply, input_path, log)) {
        Json msg = json_parse(buffer_string(&reply));
        uint64_t got_id = 0;
        if (json_uint64(json_member(msg, "id"), &got_id) && got_id == (uint64_t)req_id) {
            Json outcome = json_member(json_member(msg, "result"), "outcome");
            allowed = json_is(json_member(outcome, "outcome"), "selected")
                && json_is(json_member(outcome, "optionId"), "allow_once");
            break;
        }
    }
    buffer_free(&reply);

    Buffer note = {0};
    if (allowed) {
        if (strcmp(kind, "edit") == 0 && *target != '\0') {
            file_write(target, "mock\n", 5);
        }
        acp_send_tool(kind, target);
        *had_text = false;
    }
    buffer_format(&note, "%s%s:%s%s%s", *had_text ? "\n" : "", allowed ? "ALLOWED" : "DENIED",
                  kind, *target != '\0' ? ":" : "", target);
    acp_send_chunk("agent_message_chunk", buffer_string(&note));
    *had_text = true;
    buffer_free(&note);
    free(kind);
}

static void acp_add_session_fields(Buffer *out, const AcpScript *cfg, bool comma)
{
    if (cfg->has_modes) {
        buffer_format(out, "%s\"modes\":{\"currentModeId\":\"code\",\"availableModes\":"
                           "[{\"id\":\"code\",\"name\":\"Code\"},"
                           "{\"id\":\"plan\",\"name\":\"Plan\"}]}", comma ? "," : "");
        comma = true;
    }
    if (cfg->has_config) {
        buffer_format(out, "%s\"configOptions\":%s", comma ? "," : "", acp_configs);
    }
}

/* Runs the prompt-phase script lines. Returns -1 to keep reading stdin, or an exit code. */
static int acp_prompt(Json prompt_id, const List *lines, const char *input_path, Buffer *log)
{
    const char *stop_reason = "end_turn";
    bool hang = false;
    bool had_text = false;
    for (size_t i = 0; i < lines->count; i++) {
        const char *line = lines->items[i];
        const char *value = strchr(line, ' ');
        value = value == NULL ? "" : value + 1;
        if (*line != '!') {
            Buffer piece = {0};
            buffer_format(&piece, "%s%s", had_text ? "\n" : "", line);
            acp_send_chunk("agent_message_chunk", buffer_string(&piece));
            buffer_free(&piece);
            had_text = true;
        } else if (strncmp(line, "!thought ", 9) == 0) {
            acp_send_chunk("agent_thought_chunk", value);
        } else if (strncmp(line, "!usage ", 7) == 0) {
            usage = value;
        } else if (strncmp(line, "!stop_reason ", 13) == 0) {
            stop_reason = value;
        } else if (strncmp(line, "!event ", 7) == 0) {
            puts(value);
            fflush(stdout);
        } else if (strncmp(line, "!read ", 6) == 0) {
            acp_send_tool("read", value);
            had_text = false;
        } else if (strncmp(line, "!write ", 7) == 0) {
            file_write(value, "mock\n", 5);
            acp_send_tool("edit", value);
            had_text = false;
        } else if (strncmp(line, "!run ", 5) == 0) {
            command_output(value);
            acp_send_tool("execute", value);
            had_text = false;
        } else if (strncmp(line, "!ask ", 5) == 0) {
            acp_ask_permission(value, input_path, log, &had_text);
        } else if (strncmp(line, "!wait ", 6) == 0) {
            wait_for(value);
        } else if (strncmp(line, "!sleep ", 7) == 0) {
            process_sleep((unsigned)atoi(value));
        } else if (strncmp(line, "!stderr ", 8) == 0) {
            fprintf(stderr, "%s\n", value);
            fflush(stderr);
        } else if (strncmp(line, "!fail ", 6) == 0) {
            acp_reply_error(prompt_id, -32603, value);
            return -1;
        } else if (strncmp(line, "!exit", 5) == 0) {
            return atoi(value);
        } else if (strcmp(line, "!wait_cancel") == 0) {
            Buffer msg = {0};
            while (acp_read_line(&msg, input_path, log)) {
                Json req = json_parse(buffer_string(&msg));
                if (json_is(json_member(req, "method"), "session/cancel")) {
                    stop_reason = "cancelled";
                    break;
                }
            }
            buffer_free(&msg);
        } else if (strcmp(line, "!ignore_cancel") == 0) {
            Buffer msg = {0};
            while (acp_read_line(&msg, input_path, log)) {
            }
            buffer_free(&msg);
            process_sleep(60000);
            return 0;
        } else if (strcmp(line, "!hang") == 0) {
            hang = true;
        }
    }
    Buffer out = {0};
    acp_begin_reply(&out, prompt_id);
    buffer_text(&out, ",\"result\":{\"stopReason\":");
    json_add_string(&out, stop_reason);
    if (usage != NULL) {
        buffer_format(&out, ",\"usage\":%s", usage);
        usage = NULL;
    }
    buffer_text(&out, "}}");
    acp_send(&out);
    buffer_free(&out);
    if (hang) {
        process_sleep(60000);
    }
    return -1;
}

static int play_acp(char *script, const char *folder, int number)
{
    AcpScript cfg = {0};
    List prompt_lines = {0};
    for (char *line = script; *line != '\0';) {
        char *end = line + strcspn(line, "\r\n");
        size_t skip = strspn(end, "\r") + 1;
        bool more = *end != '\0';
        *end = '\0';
        if (strcmp(line, "!no_init") == 0) {
            cfg.no_init = true;
        } else if (strcmp(line, "!bad_version") == 0) {
            cfg.bad_version = true;
        } else if (strcmp(line, "!garbage") == 0) {
            cfg.garbage = true;
        } else if (strcmp(line, "!auth_required") == 0) {
            cfg.auth_required = true;
        } else if (strcmp(line, "!resume") == 0) {
            cfg.can_resume = true;
        } else if (strcmp(line, "!load") == 0) {
            cfg.can_load = true;
        } else if (strcmp(line, "!fail_resume") == 0) {
            cfg.fail_resume = true;
        } else if (strcmp(line, "!modes") == 0) {
            cfg.has_modes = true;
        } else if (strcmp(line, "!config") == 0) {
            cfg.has_config = true;
        } else if (strncmp(line, "!replay ", 8) == 0) {
            cfg.replay = line + 8;
        } else {
            list_add(&prompt_lines, line);
        }
        line = end + (more ? skip : 0);
    }

    Buffer input_path = {0};
    buffer_format(&input_path, "%s/%s-%d.input", folder, ai, number);
    Buffer log = {0};
    Buffer line = {0};
    char *owned_session = NULL;
    int result = 0;

    while (acp_read_line(&line, input_path.data, &log)) {
        Json msg = json_parse(buffer_string(&line));
        char *method = json_string(json_member(msg, "method"));
        Json id = json_member(msg, "id");
        Json params = json_member(msg, "params");
        if (method == NULL) {
            continue;
        }
        if (strcmp(method, "initialize") == 0) {
            if (cfg.garbage) {
                fputs("not json\n{broken\n", stdout);
                fflush(stdout);
                free(method);
                result = 1;
                break;
            }
            if (cfg.no_init) {
                free(method);
                process_sleep(60000);
                break;
            }
            Buffer out = {0};
            acp_begin_reply(&out, id);
            buffer_format(&out, ",\"result\":{\"protocolVersion\":%d,\"agentCapabilities\":{"
                                "\"loadSession\":%s",
                          cfg.bad_version ? 2 : 1, cfg.can_load ? "true" : "false");
            if (cfg.can_resume) {
                buffer_text(&out, ",\"sessionCapabilities\":{\"resume\":{}}");
            }
            buffer_text(&out, "}}}");
            acp_send(&out);
            buffer_free(&out);
        } else if (strcmp(method, "session/new") == 0) {
            if (cfg.auth_required) {
                acp_reply_error(id, -32000, "Authentication required");
            } else {
                Buffer out = {0};
                acp_begin_reply(&out, id);
                buffer_text(&out, ",\"result\":{\"sessionId\":");
                json_add_string(&out, session);
                acp_add_session_fields(&out, &cfg, true);
                buffer_text(&out, "}}");
                acp_send(&out);
                buffer_free(&out);
            }
        } else if (strcmp(method, "session/resume") == 0
                   || strcmp(method, "session/load") == 0) {
            if (cfg.auth_required) {
                acp_reply_error(id, -32000, "Authentication required");
            } else if (cfg.fail_resume) {
                acp_reply_error(id, -32002, "Session not found");
            } else {
                char *req_id = json_string(json_member(params, "sessionId"));
                if (req_id != NULL && *req_id != '\0') {
                    free(owned_session);
                    owned_session = req_id;
                    session = owned_session;
                } else {
                    free(req_id);
                }
                if (strcmp(method, "session/load") == 0 && cfg.replay != NULL) {
                    acp_send_chunk("agent_message_chunk", cfg.replay);
                }
                Buffer out = {0};
                acp_begin_reply(&out, id);
                buffer_text(&out, ",\"result\":{");
                acp_add_session_fields(&out, &cfg, false);
                buffer_text(&out, "}}");
                acp_send(&out);
                buffer_free(&out);
            }
        } else if (strcmp(method, "session/set_mode") == 0) {
            Buffer out = {0};
            acp_begin_reply(&out, id);
            buffer_text(&out, ",\"result\":{}}");
            acp_send(&out);
            buffer_free(&out);
        } else if (strcmp(method, "session/set_config_option") == 0) {
            Buffer out = {0};
            acp_begin_reply(&out, id);
            buffer_format(&out, ",\"result\":{\"configOptions\":%s}}", acp_configs);
            acp_send(&out);
            buffer_free(&out);
        } else if (strcmp(method, "session/prompt") == 0) {
            int code = acp_prompt(id, &prompt_lines, input_path.data, &log);
            if (code >= 0) {
                free(method);
                result = code;
                break;
            }
        } else if (id.begin != NULL) {
            acp_reply_error(id, -32601, "Method not found");
        }
        free(method);
    }

    free(owned_session);
    list_free(&prompt_lines);
    buffer_free(&line);
    buffer_free(&log);
    buffer_free(&input_path);
    return result;
}

static bool has_argument(int argc, char **argv, const char *word)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], word) == 0) {
            return true;
        }
    }
    return false;
}

static int run(int argc, char **argv)
{
    /* Each program can be recognized by something that only its command line has. */
    ai = has_argument(argc, argv, "acp") || has_argument(argc, argv, "--acp") ? "acp"
        : has_argument(argc, argv, "exec") ? "codex"
        : has_argument(argc, argv, "--standalone") ? "opencode"
        : has_argument(argc, argv, "--input-format") ? "agy"
        : has_argument(argc, argv, "streaming-messages-json") ? "grok"
        : has_argument(argc, argv, "stream-json") ? "claude" : "custom";
    char *folder = process_getenv("MOCK_FOLDER");
    if (folder == NULL) {
        return 9;
    }
    int number = 0;
    Buffer path = {0};
    Buffer script = {0};
    do {
        buffer_clear(&path);
        buffer_clear(&script);
        buffer_format(&path, "%s/%s-%d.args", folder, ai, ++number);
    } while (file_read(path.data, &script) == FILE_OK);
    if (is("acp")) {
        save_args(folder, number, argc, argv);
    } else {
        save_call(folder, number, argc, argv);
    }

    char fresh[64];
    snprintf(fresh, sizeof(fresh), "%s-session-%d", ai, number);
    session = fresh;
    for (int i = 1; i < argc; i++) {
        if (strstr(argv[i], "-session-") != NULL) {
            session = argv[i];
        }
    }
    buffer_clear(&path);
    buffer_format(&path, "%s/%s-%d.txt", folder, ai, number);
    if (file_read(path.data, &script) != FILE_OK) {
        buffer_clear(&path);
        buffer_format(&path, "%s/%s.txt", folder, ai);
        if (file_read(path.data, &script) != FILE_OK) {
            buffer_text(&script, "收到。");
        }
    }
    buffer_text(&script, "");   /* an empty file leaves no text at all */
    int result;
    if (is("acp")) {
        result = play_acp(script.data, folder, number);
    } else {
        start();
        result = play(script.data);
    }
    buffer_free(&path);
    buffer_free(&script);
    free(folder);
    return result;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **wide)
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    return run(argc, win_arguments(argc, wide));
}
#else
int main(int argc, char **argv)
{
    return run(argc, argv);
}
#endif
