#include "ai.h"

#include <stdlib.h>
#include <string.h>

void claude_prepare(Launch *launch, const Ask *ask)
{
    static const char *const tools[] = {
        [CAN_READ] = "Read,Glob,Grep",
        [CAN_EDIT] = "Read,Glob,Grep,Edit,Write",
        [CAN_RUN] = "Read,Glob,Grep,Edit,Write,Bash,PowerShell"
    };
    launch_add(launch, "-p");
    launch_add(launch, "--output-format");
    launch_add(launch, "stream-json");
    launch_add(launch, "--verbose");
    launch_add(launch, "--strict-mcp-config");
    launch_add(launch, "--disable-slash-commands");
    /* Nobody can answer a permission question here, so refuse instead of waiting. */
    launch_add(launch, "--permission-prompts");
    launch_add(launch, "none");
    launch_add(launch, "--tools");
    launch_add(launch, tools[ask->can]);
    if (ask->can != CAN_READ) {
        launch_add(launch, "--permission-mode");
        launch_add(launch, ask->can == CAN_EDIT ? "acceptEdits" : "auto");
    }
    if (ask->model != NULL) {
        launch_add(launch, "--model");
        launch_add(launch, ask->model);
    }
    if (ask->effort != NULL) {
        launch_add(launch, "--effort");
        launch_add(launch, ask->effort);
    }
    if (ask->session != NULL) {
        launch_add(launch, "--resume");
        launch_add(launch, ask->session);
    }
    buffer_text(&launch->input, ask->prompt);
}

void grok_prepare(Launch *launch, const Ask *ask)
{
    launch_add(launch, "--output-format");
    launch_add(launch, "streaming-messages-json");
    launch_add(launch, "--no-auto-update");
    launch_add(launch, "--deny");
    launch_add(launch, "MCPTool(*)");
    if (ask->can == CAN_READ) {
        launch_add(launch, "--tools");
        launch_add(launch, "read_file,grep,list_dir");
    } else {
        launch_add(launch, "--permission-mode");
        launch_add(launch, ask->can == CAN_EDIT ? "acceptEdits" : "auto");
    }
    if (ask->can == CAN_EDIT) {
        launch_add(launch, "--disallowed-tools");
        launch_add(launch, "run_terminal_cmd");
    }
    if (ask->model != NULL) {
        launch_add(launch, "--model");
        launch_add(launch, ask->model);
    }
    if (ask->effort != NULL) {
        launch_add(launch, "--effort");
        launch_add(launch, ask->effort);
    }
    if (ask->session != NULL) {
        launch_add(launch, "--resume");
        launch_add(launch, ask->session);
    }
    /* Grok does not read stdin. */
    launch_add(launch, "--prompt-file");
    launch->input_file = true;
    buffer_text(&launch->input, ask->prompt);
}

static void add_tool_call(Reply *reply, Json call)
{
    reply_tool(reply, json_member(call, "name"), json_member(call, "input"), TOOL_STARTED);
    char *text = copy_bytes(call.begin, (size_t)(call.end - call.begin));
    list_add(&reply->waiting, text);
    free(text);
}

/* A result only names the id of its tool call, so look up what that call was. */
static void add_tool_result(Reply *reply, Json result)
{
    char *id = json_string(json_member(result, "tool_use_id"));
    bool failed = json_true(json_member(result, "is_error"));
    for (size_t i = 0; id != NULL && i < reply->waiting.count; i++) {
        Json call = json_parse(reply->waiting.items[i]);
        if (json_is(json_member(call, "id"), id)) {
            reply_tool(reply, json_member(call, "name"), json_member(call, "input"),
                       failed ? TOOL_FAILED : TOOL_DONE);
            break;
        }
    }
    free(id);
}

/* Claude reports cached input separately from the rest of the input. */
static Tokens read_tokens(Json usage)
{
    Tokens tokens = tokens_read(json_member(usage, "input_tokens"),
                                json_member(usage, "output_tokens"));
    if (!tokens.known
        || !tokens_add_optional(&tokens.input, json_member(usage, "cache_creation_input_tokens"))
        || !tokens_add_optional(&tokens.input, json_member(usage, "cache_read_input_tokens"))) {
        return (Tokens){0};
    }
    return tokens;
}

void claude_event(Reply *reply, Json event)
{
    Json type = json_member(event, "type");
    if (json_is(type, "system") && json_is(json_member(event, "subtype"), "init")) {
        reply_session(reply, json_member(event, "session_id"));
    } else if (json_is(type, "assistant") || json_is(type, "user")) {
        reply_error_json(reply, json_member(event, "error"));
        /* Helpers started by the AI also report here. Only its own words count. */
        if (json_member(event, "parent_tool_use_id").begin != NULL
            && *json_member(event, "parent_tool_use_id").begin == '"') {
            return;
        }
        Json items = json_items(json_member(json_member(event, "message"), "content"));
        for (Json item; (item = json_next(&items)).begin != NULL;) {
            Json kind = json_member(item, "type");
            if (json_is(kind, "text") && json_is(type, "assistant")) {
                reply_remark(reply, json_member(item, "text"));
            } else if (json_is(kind, "tool_use")) {
                add_tool_call(reply, item);
            } else if (json_is(kind, "tool_result")) {
                add_tool_result(reply, item);
            }
        }
    } else if (json_is(type, "rate_limit_event")) {
        Json info = json_member(event, "rate_limit_info");
        if (json_is(json_member(info, "status"), "rejected")) {
            reply_error(reply, "usage limit reached");
        }
    } else if (json_is(type, "result")) {
        reply_session(reply, json_member(event, "session_id"));
        if (json_is(json_member(event, "subtype"), "success")
            && !json_true(json_member(event, "is_error"))) {
            reply->tokens = read_tokens(json_member(event, "usage"));
            reply_text(reply, json_member(event, "result"));
            reply->finished = true;
            return;
        }
        reply_error_json(reply, json_member(event, "result"));
        Json errors = json_items(json_member(event, "errors"));
        for (Json error; (error = json_next(&errors)).begin != NULL;) {
            reply_error_json(reply, error);
        }
        reply_error_json(reply, json_member(event, "subtype"));
    } else if (json_is(type, "error")) {
        reply_error_json(reply, json_member(event, "message"));
    }
}
