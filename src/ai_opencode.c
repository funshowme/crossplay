#include "ai.h"

#include <string.h>

void opencode_prepare(Launch *launch, const Ask *ask)
{
    /* The plan agent of OpenCode can still run commands. These rules take the tools away.
       Names with "_" are the tools of MCP servers and "external_directory", which stands for
       everything outside of the project. */
    static const char *const rules[] = {
        [CAN_READ] = ("{\"permissions\":["
            "{\"action\":\"edit\",\"resource\":\"*\",\"effect\":\"deny\"},"
            "{\"action\":\"shell\",\"resource\":\"*\",\"effect\":\"deny\"},"
            "{\"action\":\"execute\",\"resource\":\"*\",\"effect\":\"deny\"},"
            "{\"action\":\"subagent\",\"resource\":\"*\",\"effect\":\"deny\"},"
            "{\"action\":\"*_*\",\"resource\":\"*\",\"effect\":\"deny\"}]}"),
        [CAN_EDIT] = ("{\"permissions\":["
            "{\"action\":\"shell\",\"resource\":\"*\",\"effect\":\"deny\"},"
            "{\"action\":\"execute\",\"resource\":\"*\",\"effect\":\"deny\"},"
            "{\"action\":\"*_*\",\"resource\":\"*\",\"effect\":\"deny\"}]}"),
        [CAN_RUN] = ("{\"permissions\":["
            "{\"action\":\"*_*\",\"resource\":\"*\",\"effect\":\"deny\"}]}")
    };
    launch->variable = "OPENCODE_CONFIG_CONTENT";
    launch->value = rules[ask->can];
    launch_add(launch, "run");
    launch_add(launch, "--standalone");
    launch_add(launch, "--format");
    launch_add(launch, "json");
    launch_add(launch, "--auto");
    if (ask->model != NULL) {
        launch_add(launch, "--model");
        launch_add(launch, ask->model);
    }
    if (ask->session != NULL) {
        launch_add(launch, "--session");
        launch_add(launch, ask->session);
    }
    buffer_text(&launch->input, ask->prompt);
}

static Tokens step_tokens(Json counts)
{
    Tokens tokens = tokens_read(json_member(counts, "input"), json_member(counts, "output"));
    Json cache = json_member(counts, "cache");
    if (!tokens.known || (cache.begin != NULL && strchr("{n", *cache.begin) == NULL)
        || !tokens_add_optional(&tokens.input, json_member(cache, "read"))
        || !tokens_add_optional(&tokens.input, json_member(cache, "write"))
        || !tokens_add_optional(&tokens.output, json_member(counts, "reasoning"))) {
        return (Tokens){0};
    }
    return tokens;
}

void opencode_event(Reply *reply, Json event)
{
    Json type = json_member(event, "type");
    Json part = json_member(event, "part");
    reply_session(reply, json_member(event, "sessionID"));
    if (json_is(type, "step_start")) {
        reply->new_step = true;
    } else if (json_is(type, "text")) {
        Json text = json_member(part, "text");
        reply_remark(reply, text);
        if (reply->new_step) {
            /* Only the last step that says something is the answer. */
            reply_text(reply, text);
            reply->new_step = false;
        } else {
            reply_add_text(reply, text);
        }
    } else if (json_is(type, "tool_use")) {
        Json state = json_member(part, "state");
        Json status = json_member(state, "status");
        Json tool = json_member(part, "tool");
        /* These can run commands of their own without saying what they were. */
        if (json_is(tool, "execute") || json_is(tool, "subagent") || json_is(tool, "task")) {
            reply->acted = true;
            reply->command_started = true;
        }
        reply_tool(reply, tool, json_member(state, "input"),
                   json_is(status, "completed") ? TOOL_DONE
                   : json_is(status, "error") ? TOOL_FAILED : TOOL_STARTED);
    } else if (json_is(type, "step_finish")) {
        /* Count every step, even the ones that only used a tool. */
        Tokens step = step_tokens(json_member(part, "tokens"));
        reply->tokens = reply->had_step ? tokens_sum(reply->tokens, step) : step;
        reply->had_step = true;
        Json reason = json_member(part, "reason");
        reply->finished = !json_is(reason, "tool-calls") && !json_is(reason, "error");
    } else if (json_is(type, "error")) {
        Json error = json_member(event, "error");
        reply_error_json(reply, json_member(json_member(error, "data"), "message"));
        reply_error_json(reply, json_member(error, "message"));
        reply_error_json(reply, error);
        reply_error_json(reply, json_member(event, "message"));
        reply_error_json(reply, json_member(error, "name"));
    }
}
