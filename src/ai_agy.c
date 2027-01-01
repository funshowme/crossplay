#include "ai.h"

void agy_prepare(Launch *launch, const Ask *ask)
{
    /* The modes of agy only advise the AI. These deny rules are really enforced.
       "execute_url" stands for its browser, which can click and type on web pages. */
    static const char *const settings[] = {
        [CAN_READ] = "{\"permissions\":{\"deny\":[\"mcp(*)\",\"execute_url(*)\","
                     "\"command(*)\",\"write_file(*)\"]}}",
        [CAN_EDIT] = "{\"permissions\":{\"deny\":[\"mcp(*)\",\"execute_url(*)\","
                     "\"command(*)\"]}}",
        [CAN_RUN] = "{\"permissions\":{\"deny\":[\"mcp(*)\"]}}"
    };
    launch_add(launch, "--input-format");
    launch_add(launch, "stream-json");
    launch_add(launch, "--output-format");
    launch_add(launch, "stream-json");
    launch_add(launch, "--settings");
    launch_add(launch, settings[ask->can]);
    if (ask->can != CAN_READ) {
        launch_add(launch, "--mode");
        launch_add(launch, ask->can == CAN_EDIT ? "accept-edits" : "auto");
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
        launch_add(launch, "--conversation");
        launch_add(launch, ask->session);
    }
    buffer_text(&launch->input, "{\"event\":\"user\",\"message\":{\"content\":");
    json_add_string(&launch->input, ask->prompt);
    buffer_text(&launch->input, "}}\n");
}

static Tokens read_tokens(Json usage)
{
    Json total = json_member(usage, "total_tokens");
    Json output = json_member(usage, "output_tokens");   /* includes thinking */
    if (total.begin == NULL) {
        return tokens_read(json_member(usage, "input_tokens"), output);
    }
    Tokens tokens = tokens_read(total, output);
    if (!tokens.known || tokens.input < tokens.output) {
        return (Tokens){0};
    }
    tokens.input -= tokens.output;
    return tokens;
}

void agy_event(Reply *reply, Json event)
{
    Json kind = json_member(event, "event");
    reply_session(reply, json_member(event, "conversation_id"));
    if (json_is(kind, "step_update")) {
        Json step = json_member(event, "step_update");
        Json state = json_member(step, "state");
        if (json_is(json_member(step, "step_type"), "tool")) {
            reply_tool(reply, json_member(step, "tool_name"),
                       json_member(json_member(step, "tool_info"), "parameters"),
                       json_is(state, "ACTIVE") ? TOOL_STARTED
                       : json_is(state, "DONE") ? TOOL_DONE : TOOL_FAILED);
        }
    } else if (json_is(kind, "result")) {
        Json result = json_member(event, "result");
        reply_session(reply, json_member(result, "conversation_id"));
        if (json_is(json_member(result, "status"), "SUCCESS")) {
            reply->tokens = read_tokens(json_member(result, "usage"));
            reply_text(reply, json_member(result, "response"));
            reply->finished = true;
            return;
        }
        Json error = json_member(result, "error");
        reply_error_json(reply, json_member(error, "message"));
        reply_error_json(reply, error);
        reply_error_json(reply, json_member(result, "response"));
        reply_error_json(reply, json_member(result, "status"));
    } else if (json_is(kind, "error")) {
        Json error = json_member(event, "error");
        reply_error_json(reply, json_member(error, "message"));
        reply_error_json(reply, error);
        reply_error_json(reply, json_member(event, "message"));
    }
}
