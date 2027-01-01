#include "ai.h"

#include <stdlib.h>
#include <string.h>

void codex_prepare(Launch *launch, const Ask *ask)
{
    launch_add(launch, "--ask-for-approval");
    launch_add(launch, "never");
    launch_add(launch, "exec");
    if (ask->session != NULL) {
        launch_add(launch, "resume");
    }
    launch_add(launch, "--json");
    launch_add(launch, "--skip-git-repo-check");
    /* "resume" has no --sandbox option, so set the sandbox as configuration. Codex runs
       commands inside it, so it does not need a separate level for CAN_RUN. */
    launch_add(launch, "-c");
    launch_add(launch, ask->can == CAN_READ ? "sandbox_mode=\"read-only\""
                                            : "sandbox_mode=\"workspace-write\"");
    /* Windows has two sandboxes. This one works without an administrator. */
    launch_add(launch, "-c");
    launch_add(launch, "windows.sandbox=\"unelevated\"");
    /* MCP servers, plugins and apps act outside of the sandbox, so none of them may be loaded. */
    launch_add(launch, "--ignore-user-config");
    launch_add(launch, "-c");
    launch_add(launch, "features.plugins=false");
    launch_add(launch, "-c");
    launch_add(launch, "features.apps=false");
    if (ask->effort != NULL) {
        Buffer effort = {0};
        buffer_format(&effort, "model_reasoning_effort=\"%s\"", ask->effort);
        launch_add(launch, "-c");
        launch_add(launch, effort.data);
        buffer_free(&effort);
    }
    if (ask->model != NULL) {
        launch_add(launch, "-m");
        launch_add(launch, ask->model);
    }
    if (ask->session != NULL) {
        launch_add(launch, ask->session);
    }
    launch_add(launch, "-");
    buffer_text(&launch->input, ask->prompt);
}

/* Between double quotes a backslash stands in front of every \ " $ and `. */
static void remove_escapes(char *text)
{
    char *to = text;
    for (const char *from = text; *from != '\0'; from++) {
        if (*from == '\\' && from[1] != '\0' && strchr("\\\"$`", from[1]) != NULL) {
            from++;
        }
        *to++ = *from;
    }
    *to = '\0';
}

/* Codex shows the shell it uses: "...powershell.exe" -Command 'dir'. Keep only the command. */
static char *plain_command(Json value)
{
    static const char *const markers[] = {" -Command ", " -lc ", " -c "};
    char *command = json_string(value);
    if (command == NULL) {
        return copy_text("");
    }
    char *start = command;
    for (size_t i = 0; i < 3 && start == command; i++) {
        char *found = strstr(command, markers[i]);
        /* The marker belongs to the shell only when the shell comes first. */
        if (found != NULL && strcspn(command, "\r\n") > (size_t)(found - command)
            && found - command < 200) {
            start = found + strlen(markers[i]);
        }
    }
    size_t length = strlen(start);
    char quote = *start;
    bool quoted = length > 1 && (quote == '"' || quote == '\'') && start[length - 1] == quote;
    char *plain = quoted ? copy_bytes(start + 1, length - 2) : copy_text(start);
    if (quoted && quote == '"') {
        remove_escapes(plain);
    }
    free(command);
    return plain;
}

static void handle_item(Reply *reply, Json item, bool completed)
{
    Json type = json_member(item, "type");
    if (json_is(type, "agent_message") && completed) {
        /* Earlier messages are remarks. The last one stays as the answer. */
        reply_remark(reply, json_member(item, "text"));
        reply_text(reply, json_member(item, "text"));
    } else if (json_is(type, "command_execution")) {
        Json code = json_member(item, "exit_code");
        bool failed = completed && (json_is(json_member(item, "status"), "failed")
                                    || (code.begin != NULL && *code.begin != 'n'
                                        && (*code.begin == '-' || json_number(code) != 0)));
        char *command = plain_command(json_member(item, "command"));
        reply_ran(reply, command, !completed ? TOOL_STARTED : failed ? TOOL_FAILED : TOOL_DONE);
        free(command);
    } else if (json_is(type, "file_change")) {
        bool failed = json_is(json_member(item, "status"), "failed");
        Json changes = json_items(json_member(item, "changes"));
        for (Json change; (change = json_next(&changes)).begin != NULL;) {
            char *path = json_string(json_member(change, "path"));
            if (path != NULL) {
                reply_changed(reply, path, !completed ? TOOL_STARTED
                              : failed ? TOOL_FAILED : TOOL_DONE);
            }
            free(path);
        }
    }
}

void codex_event(Reply *reply, Json event)
{
    Json type = json_member(event, "type");
    if (json_is(type, "thread.started")) {
        reply_session(reply, json_member(event, "thread_id"));
    } else if (json_is(type, "item.started") || json_is(type, "item.completed")) {
        handle_item(reply, json_member(event, "item"), json_is(type, "item.completed"));
    } else if (json_is(type, "turn.completed")) {
        /* Codex already includes cached input in input_tokens. */
        Json usage = json_member(event, "usage");
        reply->tokens = tokens_read(json_member(usage, "input_tokens"),
                                    json_member(usage, "output_tokens"));
        reply->finished = true;
    } else if (json_is(type, "turn.failed")) {
        /* This is the real reason. Earlier errors may only say that it tried again. */
        buffer_clear(&reply->error);
        reply->failure = FAIL_NONE;
        reply_error_json(reply, json_member(json_member(event, "error"), "message"));
    } else if (json_is(type, "error")) {
        /* This can also be a lost connection that Codex repairs by itself. */
        reply_error_json(reply, json_member(event, "message"));
    }
}
