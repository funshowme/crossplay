/* Checks the ACP (version 1) JSON-RPC message layer line by line, without starting processes. */

#include "acp.h"
#include "check.h"
#include "lang.h"

#include <stdlib.h>
#include <string.h>

/* Takes the next queued outgoing JSON line from acp->out. */
static char *take_line(Acp *acp)
{
    if (acp->out.size == 0) {
        return NULL;
    }
    const char *nl = memchr(acp->out.data, '\n', acp->out.size);
    size_t len = nl == NULL ? acp->out.size : (size_t)(nl - acp->out.data);
    char *line = copy_bytes(acp->out.data, len);
    size_t drop = nl == NULL ? acp->out.size : len + 1;
    memmove(acp->out.data, acp->out.data + drop, acp->out.size - drop + 1);
    acp->out.size -= drop;
    return line;
}

static void feed(Acp *acp, Reply *reply, const char *line)
{
    acp_event(acp, reply, json_parse(line));
}

static void test_basic_flow_and_streaming(void)
{
    Ask ask = {.prompt = "Hello there", .can = CAN_RUN};
    Acp acp;
    Reply reply = {.folder = "/project"};
    acp_start(&acp, &ask, "/project");

    /* Check initialize request declares fs=false, terminal=false, protocolVersion=1. */
    char *line = take_line(&acp);
    CHECK(line != NULL && acp.out.size == 0);
    Json msg = json_parse(line);
    CHECK(json_is(json_member(msg, "jsonrpc"), "2.0"));
    CHECK(json_number(json_member(msg, "id")) == 1);
    CHECK(json_is(json_member(msg, "method"), "initialize"));
    Json params = json_member(msg, "params");
    CHECK(json_number(json_member(params, "protocolVersion")) == 1);
    Json caps = json_member(params, "clientCapabilities");
    CHECK(!json_true(json_member(caps, "terminal")));
    Json fs = json_member(caps, "fs");
    CHECK(!json_true(json_member(fs, "readTextFile")));
    CHECK(!json_true(json_member(fs, "writeTextFile")));
    free(line);

    /* Agent has no resume or load capability -> must not report session to reply. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":"
         "{\"protocolVersion\":1,\"agentCapabilities\":{}}}");
    line = take_line(&acp);
    CHECK(line != NULL);
    msg = json_parse(line);
    CHECK(json_is(json_member(msg, "method"), "session/new"));
    CHECK(json_is(json_member(json_member(msg, "params"), "cwd"), "/project"));
    Json mcps = json_items(json_member(json_member(msg, "params"), "mcpServers"));
    CHECK(mcps.begin != NULL && json_next(&mcps).begin == NULL);
    free(line);

    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"sess_1\"}}");
    CHECK(reply.session == NULL);
    line = take_line(&acp);
    CHECK(line != NULL);
    msg = json_parse(line);
    CHECK(json_is(json_member(msg, "method"), "session/prompt"));
    CHECK(json_is(json_member(json_member(msg, "params"), "sessionId"), "sess_1"));
    free(line);

    /* Thought chunks are ignored; message chunks stream without extra newlines. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"agent_thought_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"secret thoughts\"}}}}");
    CHECK_TEXT(buffer_string(&reply.text), "");

    /* Pre-tool text is replaced when new text arrives after a tool call. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"Let me check \"}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"the files.\"}}}}");
    CHECK_TEXT(buffer_string(&reply.text), "Let me check the files.");

    /* Read, edit, execute tool calls and updates. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"t1\",\"title\":\"Read main\",\"kind\":\"read\",\"status\":\"pending\","
         "\"locations\":[{\"path\":\"/project/src/main.c\"}]}}}");
    CHECK(strstr(buffer_string(&reply.status), "src/main.c") != NULL);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
         "\"toolCallId\":\"t1\",\"status\":\"completed\"}}}");
    CHECK(reply.read.count == 1 && strcmp(reply.read.items[0], "src/main.c") == 0);

    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"t2\",\"title\":\"Edit\",\"kind\":\"edit\","
         "\"status\":\"in_progress\"}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
         "\"toolCallId\":\"t2\",\"status\":\"completed\",\"content\":[{\"type\":\"diff\","
         "\"path\":\"/project/src/app.c\",\"newText\":\"x\"}]}}}");
    CHECK(reply.changed.count == 1 && strcmp(reply.changed.items[0], "src/app.c") == 0);

    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"t3\",\"title\":\"Run test\",\"kind\":\"execute\","
         "\"status\":\"in_progress\",\"rawInput\":{\"command\":\"ctest\"}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
         "\"toolCallId\":\"t3\",\"status\":\"failed\",\"title\":\"Done\"}}}");
    CHECK(reply.ran.count == 1 && strstr(reply.ran.items[0], "ctest") != NULL);

    /* Whitespace chunk after tool does not wipe earlier text; real text replaces it. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"\\n  \"}}}}");
    CHECK_TEXT(buffer_string(&reply.text), "Let me check the files.");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"All \"}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_1\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"done!\"}}}}");
    CHECK_TEXT(buffer_string(&reply.text), "All done!");

    /* Token usage on PromptResponse. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\","
         "\"usage\":{\"inputTokens\":1200,\"outputTokens\":300}}}");
    CHECK(reply.finished && reply.failure == FAIL_NONE);
    CHECK(reply.tokens.known && reply.tokens.input == 1200 && reply.tokens.output == 300);

    acp_free(&acp);
    reply_free(&reply);
}

static void test_keep_text_when_nothing_after_tool(void)
{
    Ask ask = {.prompt = "Check", .can = CAN_RUN};
    Acp acp;
    Reply reply = {.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s1\"}}");
    free(take_line(&acp));

    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"Updated [a.c](file:///project/a.c).\"}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"c1\",\"kind\":\"edit\",\"status\":\"completed\","
         "\"locations\":[{\"path\":\"/project/a.c\"}]}}}");
    /* Multiple token_usage notifications accumulate. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"token_usage\","
         "\"usage\":{\"inputTokens\":100,\"outputTokens\":20}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"token_usage\","
         "\"usage\":{\"inputTokens\":200,\"outputTokens\":30}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    CHECK(reply.finished);
    CHECK_TEXT(buffer_string(&reply.text), "Updated a.c.");
    CHECK(reply.tokens.known && reply.tokens.input == 300 && reply.tokens.output == 50);

    acp_free(&acp);
    reply_free(&reply);
}

static void test_wrong_protocol_version(void)
{
    Ask ask = {.prompt = "Hi", .can = CAN_READ};
    Acp acp;
    Reply reply = {.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));

    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":2}}");
    CHECK(acp.phase == ACP_DONE && acp.failed);
    CHECK(reply.failure == FAIL_OTHER && !reply.finished);
    CHECK(strstr(buffer_string(&reply.error), "2") != NULL);
    CHECK(acp.out.size == 0);

    acp_free(&acp);
    reply_free(&reply);
}

static void test_session_resume_and_load_replay(void)
{
    /* Prefers session/resume over session/load when both are advertised. */
    Ask ask = {.prompt = "Next", .session = "sess_old", .can = CAN_READ};
    Acp acp;
    Reply reply = {.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
         "\"agentCapabilities\":{\"loadSession\":true,"
         "\"sessionCapabilities\":{\"resume\":{}}}}}");
    char *line = take_line(&acp);
    CHECK(line != NULL);
    CHECK(json_is(json_member(json_parse(line), "method"), "session/resume"));
    CHECK(json_is(json_member(json_member(json_parse(line), "params"), "sessionId"), "sess_old"));
    free(line);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}");
    CHECK_TEXT(reply.session, "sess_old");
    free(take_line(&acp));
    acp_free(&acp);
    reply_free(&reply);

    /* Falls back to session/load and ignores all replayed history. */
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
         "\"agentCapabilities\":{\"loadSession\":true}}}");
    line = take_line(&acp);
    CHECK(line != NULL);
    CHECK(json_is(json_member(json_parse(line), "method"), "session/load"));
    free(line);

    /* Replayed old message and old tool call during session/load must be ignored. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_old\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"old answer\"}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_old\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"old_t\",\"kind\":\"edit\",\"status\":\"completed\","
         "\"locations\":[{\"path\":\"/project/old.c\"}]}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}");
    CHECK_TEXT(buffer_string(&reply.text), "");
    CHECK(reply.changed.count == 0);
    CHECK_TEXT(reply.session, "sess_old");
    free(take_line(&acp));

    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"sess_old\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"fresh answer\"}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    CHECK(reply.finished && strcmp(buffer_string(&reply.text), "fresh answer") == 0);
    acp_free(&acp);
    reply_free(&reply);

    /* Resume failure (-32002) reports FAIL_OTHER so room retries without session. */
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
         "\"agentCapabilities\":{\"loadSession\":true}}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"error\":{\"code\":-32002,"
         "\"message\":\"Session not found\"}}");
    CHECK(acp.phase == ACP_DONE && reply.failure == FAIL_OTHER && !reply.finished);
    acp_free(&acp);
    reply_free(&reply);

    /* Asked to resume when agent supports neither resume nor load -> FAIL_OTHER. */
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    CHECK(acp.phase == ACP_DONE && reply.failure == FAIL_OTHER && acp.out.size == 0);
    acp_free(&acp);
    reply_free(&reply);
}

static void test_modes_models_and_effort(void)
{
    /* 1. configOptions: model (grouped), mode (read-only), effort (thought_level). */
    Ask ask = {.prompt = "Work", .can = CAN_READ, .model = "pro-2", .effort = "high"};
    Acp acp;
    Reply reply = {.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s1\","
         "\"configOptions\":["
         "{\"id\":\"m\",\"category\":\"model\",\"type\":\"select\",\"currentValue\":\"std\","
         "\"options\":[{\"group\":\"g\",\"name\":\"G\",\"options\":"
         "[{\"value\":\"pro-2\",\"name\":\"Pro 2\"}]}]},"
         "{\"id\":\"md\",\"category\":\"mode\",\"type\":\"select\",\"currentValue\":\"code\","
         "\"options\":[{\"value\":\"code\",\"name\":\"Code\"},"
         "{\"value\":\"plan\",\"name\":\"Plan\"}]}"
         "]}}");

    /* First step: model change (required). Response brings updated thought_level option. */
    char *line = take_line(&acp);
    Json msg = json_parse(line);
    CHECK(json_is(json_member(msg, "method"), "session/set_config_option"));
    CHECK(json_is(json_member(json_member(msg, "params"), "configId"), "m"));
    CHECK(json_is(json_member(json_member(msg, "params"), "value"), "pro-2"));
    free(line);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"configOptions\":["
         "{\"id\":\"th\",\"category\":\"thought_level\",\"type\":\"select\","
         "\"currentValue\":\"low\",\"options\":["
         "{\"value\":\"low\",\"name\":\"Low\"},{\"value\":\"high\",\"name\":\"High\"}]}"
         "]}}");

    /* Second step: mode switch to plan; simulate failure -> must NOT fail the turn. */
    line = take_line(&acp);
    msg = json_parse(line);
    CHECK(json_is(json_member(msg, "method"), "session/set_config_option"));
    CHECK(json_is(json_member(json_member(msg, "params"), "configId"), "md"));
    CHECK(json_is(json_member(json_member(msg, "params"), "value"), "plan"));
    free(line);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":4,\"error\":"
         "{\"code\":-32602,\"message\":\"nope\"}}");
    CHECK(reply.failure == FAIL_NONE);

    /* Third step: thought_level -> high. */
    line = take_line(&acp);
    msg = json_parse(line);
    CHECK(json_is(json_member(msg, "method"), "session/set_config_option"));
    CHECK(json_is(json_member(json_member(msg, "params"), "configId"), "th"));
    CHECK(json_is(json_member(json_member(msg, "params"), "value"), "high"));
    free(line);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":5,\"result\":{\"configOptions\":[]}}");

    /* Finally: session/prompt. */
    line = take_line(&acp);
    CHECK(json_is(json_member(json_parse(line), "method"), "session/prompt"));
    free(line);
    acp_free(&acp);
    reply_free(&reply);

    /* 2. Legacy modes field with read_only. */
    Ask ask2 = {.prompt = "Look", .can = CAN_READ};
    acp_start(&acp, &ask2, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s2\","
         "\"modes\":{\"currentModeId\":\"code\",\"availableModes\":["
         "{\"id\":\"code\",\"name\":\"Code\"},{\"id\":\"read_only\",\"name\":\"Read Only\"}]}}}");
    line = take_line(&acp);
    msg = json_parse(line);
    CHECK(json_is(json_member(msg, "method"), "session/set_mode"));
    CHECK(json_is(json_member(json_member(msg, "params"), "modeId"), "read_only"));
    free(line);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{}}");
    line = take_line(&acp);
    CHECK(json_is(json_member(json_parse(line), "method"), "session/prompt"));
    free(line);
    acp_free(&acp);
    reply_free(&reply);

    /* 3. Missing model config option -> FAIL_MODEL. */
    Ask ask3 = {.prompt = "Hi", .can = CAN_RUN, .model = "nonexistent"};
    acp_start(&acp, &ask3, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s3\"}}");
    CHECK(acp.phase == ACP_DONE && reply.failure == FAIL_MODEL && acp.out.size == 0);
    acp_free(&acp);
    reply_free(&reply);

    /* 4. Model not in option list -> FAIL_MODEL. */
    acp_start(&acp, &ask3, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s4\","
         "\"configOptions\":[{\"id\":\"m\",\"category\":\"model\",\"type\":\"select\","
         "\"currentValue\":\"a\",\"options\":[{\"value\":\"a\",\"name\":\"A\"}]}]}}");
    CHECK(acp.phase == ACP_DONE && reply.failure == FAIL_MODEL && acp.out.size == 0);
    acp_free(&acp);
    reply_free(&reply);

    /* 5. Agent rejects model change -> FAIL_MODEL. */
    Ask ask4 = {.prompt = "Hi", .can = CAN_RUN, .model = "b"};
    acp_start(&acp, &ask4, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s5\","
         "\"configOptions\":[{\"id\":\"m\",\"category\":\"model\",\"type\":\"select\","
         "\"currentValue\":\"a\",\"options\":[{\"value\":\"b\",\"name\":\"B\"}]}]}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"error\":"
         "{\"code\":-32602,\"message\":\"model rejected\"}}");
    CHECK(acp.phase == ACP_DONE && reply.failure == FAIL_MODEL);
    acp_free(&acp);
    reply_free(&reply);
}

static char *ask_perm(Acp *acp, Reply *reply, const char *req)
{
    feed(acp, reply, req);
    return take_line(acp);
}

static void start_at_prompt(Acp *acp, Reply *reply, Can can, const char *folder)
{
    Ask ask = {.prompt = "Go", .can = can};
    *reply = (Reply){.folder = folder};
    acp_start(acp, &ask, folder);
    free(take_line(acp));
    feed(acp, reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(acp));
    feed(acp, reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s1\"}}");
    free(take_line(acp));
}

static void test_permissions(void)
{
    const char *opts =
        "\"options\":["
        "{\"optionId\":\"ao\",\"name\":\"Allow once\",\"kind\":\"allow_once\"},"
        "{\"optionId\":\"aa\",\"name\":\"Allow always\",\"kind\":\"allow_always\"},"
        "{\"optionId\":\"ro\",\"name\":\"Reject once\",\"kind\":\"reject_once\"},"
        "{\"optionId\":\"ra\",\"name\":\"Reject always\",\"kind\":\"reject_always\"}]";
    Acp acp;
    Reply reply;

    /* CAN_RUN: picks allow_once, never allow_always. */
    start_at_prompt(&acp, &reply, CAN_RUN, "/project");
    Buffer req = {0};
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":10,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"x1\","
                  "\"kind\":\"execute\"},%s}}", opts);
    char *resp = ask_perm(&acp, &reply, req.data);
    Json outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "outcome"), "selected"));
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    /* Only allow_always present -> must NOT choose allow_always; returns cancelled. */
    resp = ask_perm(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":\"req-11\",\"method\":"
                    "\"session/request_permission\",\"params\":{\"sessionId\":\"s1\","
                    "\"toolCall\":{\"toolCallId\":\"x2\",\"kind\":\"read\"},"
                    "\"options\":[{\"optionId\":\"aa\",\"name\":\"Always\","
                    "\"kind\":\"allow_always\"}]}}");
    CHECK(json_is(json_member(json_parse(resp), "id"), "req-11"));
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "outcome"), "cancelled"));
    free(resp);

    /* allow_always + reject_once (no allow_once) -> refuses allow_always, picks reject_once. */
    resp = ask_perm(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":"
                    "\"session/request_permission\",\"params\":{\"sessionId\":\"s1\","
                    "\"toolCall\":{\"toolCallId\":\"x3\",\"kind\":\"read\"},"
                    "\"options\":[{\"optionId\":\"aa\",\"name\":\"Always\","
                    "\"kind\":\"allow_always\"},{\"optionId\":\"ro\",\"name\":\"No\","
                    "\"kind\":\"reject_once\"}]}}");
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);
    acp_free(&acp);
    reply_free(&reply);

    /* CAN_EDIT: allows edit inside /project, rejects outside /project, traversal, and execute. */
    start_at_prompt(&acp, &reply, CAN_EDIT, "/project");
    /* Remember kind from earlier tool_call when request_permission omits kind. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"e1\",\"kind\":\"edit\","
         "\"locations\":[{\"path\":\"/project/src/a.c\"}]}}}");
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":20,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"e1\"},"
                  "%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    /* Remember outside path from earlier tool_call even if request_permission omits locations. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"e_out\",\"kind\":\"edit\","
         "\"locations\":[{\"path\":\"~/.bashrc\"}]}}}");
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":21,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"e_out\"},"
                  "%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    /* Outside folder via .. traversal -> rejected with reject_once. */
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":22,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"e2\","
                  "\"kind\":\"edit\",\"locations\":[{\"path\":\"/project/../etc/passwd\"}]},%s}}",
                  opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    /* Prefix trick /project2/file -> rejected. */
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":23,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"e3\","
                  "\"kind\":\"delete\",\"rawInput\":{\"file_path\":\"/project2/a.c\"}},%s}}",
                  opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    /* Execute under CAN_EDIT -> rejected; fallback reject_always when reject_once is absent. */
    resp = ask_perm(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":24,\"method\":"
                    "\"session/request_permission\",\"params\":{\"sessionId\":\"s1\","
                    "\"toolCall\":{\"toolCallId\":\"e4\",\"kind\":\"execute\"},"
                    "\"options\":[{\"optionId\":\"ao\",\"name\":\"Allow\",\"kind\":\"allow_once\"},"
                    "{\"optionId\":\"ra\",\"name\":\"Deny\",\"kind\":\"reject_always\"}]}}");
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ra"));
    free(resp);

    /* Unknown/missing kind -> rejected. */
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":25,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"e5\"},"
                  "%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);
    acp_free(&acp);
    reply_free(&reply);

    /* CAN_READ: allows read/search/think/fetch, rejects edit/delete/move/execute/switch_mode. */
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    static const char *const read_ok[] = {"read", "search", "think", "fetch"};
    for (size_t i = 0; i < 4; i++) {
        buffer_clear(&req);
        buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":%u,"
                      "\"method\":\"session/request_permission\","
                      "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"r%u\","
                      "\"kind\":\"%s\"},%s}}", (unsigned)(30 + i), (unsigned)i, read_ok[i], opts);
        resp = ask_perm(&acp, &reply, req.data);
        outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
        CHECK(json_is(json_member(outcome, "optionId"), "ao"));
        free(resp);
    }
    static const char *const read_no[] = {
        "edit", "delete", "move", "execute", "switch_mode", "other"
    };
    for (size_t i = 0; i < 6; i++) {
        buffer_clear(&req);
        buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":%u,"
                      "\"method\":\"session/request_permission\","
                      "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"n%u\","
                      "\"kind\":\"%s\"},%s}}", (unsigned)(40 + i), (unsigned)i, read_no[i], opts);
        resp = ask_perm(&acp, &reply, req.data);
        outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
        CHECK(json_is(json_member(outcome, "optionId"), "ro"));
        free(resp);
    }

    /* After acp_cancel, permission request must answer cancelled. */
    acp_cancel(&acp);
    char *cancel_msg = take_line(&acp);
    CHECK(cancel_msg != NULL
          && json_is(json_member(json_parse(cancel_msg), "method"), "session/cancel"));
    free(cancel_msg);
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":50,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"r9\","
                  "\"kind\":\"read\"},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "outcome"), "cancelled"));
    free(resp);

    buffer_free(&req);
    acp_free(&acp);
    reply_free(&reply);
}

static void test_errors_stop_reasons_and_robustness(void)
{
    Acp acp;
    Reply reply;

    /* 1. Auth required (-32000) -> FAIL_LOGIN; quota error message -> FAIL_QUOTA. */
    Ask ask = {.prompt = "Hi", .can = CAN_READ};
    reply = (Reply){.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"error\":{\"code\":-32000,"
         "\"message\":\"Authentication required\"}}");
    CHECK(acp.phase == ACP_DONE && reply.failure == FAIL_LOGIN);
    acp_free(&acp);
    reply_free(&reply);

    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"error\":{\"code\":-32603,"
         "\"message\":\"HTTP 429 rate limit exceeded\"}}");
    CHECK(acp.phase == ACP_DONE && reply.failure == FAIL_QUOTA);
    acp_free(&acp);
    reply_free(&reply);

    /* 2. stopReason=max_tokens with text -> answer; refusal/max_turn_requests without -> fail. */
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"content\":{\"type\":\"text\",\"text\":\"Partial answer\"}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"max_tokens\"}}");
    CHECK(reply.finished && reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&reply.text), "Partial answer");
    acp_free(&acp);
    reply_free(&reply);

    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"refusal\"}}");
    CHECK(!reply.finished && reply.failure == FAIL_OTHER && reply.error.size != 0);
    acp_free(&acp);
    reply_free(&reply);

    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":"
         "{\"stopReason\":\"max_turn_requests\"}}");
    CHECK(!reply.finished && reply.failure == FAIL_OTHER && reply.error.size != 0);
    acp_free(&acp);
    reply_free(&reply);

    /* 3. Unknown request -> -32601; unknown notification ignored; broken JSON safe. */
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":99,\"method\":\"fs/read_text_file\","
         "\"params\":{\"path\":\"/project/a\"}}");
    char *resp = take_line(&acp);
    CHECK(resp != NULL);
    Json err = json_member(json_parse(resp), "error");
    CHECK(json_number(json_member(json_parse(resp), "id")) == 99);
    CHECK(strstr(resp, "-32601") != NULL && err.begin != NULL);
    free(resp);

    /* Unknown notification produces no output. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"custom/ping\",\"params\":{}}");
    CHECK(acp.out.size == 0);

    /* Broken JSON, wrong IDs, huge numbers, missing fields must never crash or get stuck. */
    feed(&acp, &reply, "{broken");
    feed(&acp, &reply, "[]");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":99999999999999999999999999999,\"result\":{}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":-5,\"result\":{}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":\"wrong\",\"result\":{}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"stopReason\":\"end_turn\"}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\"}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":100,"
         "\"method\":\"session/request_permission\"}");
    free(take_line(&acp));
    CHECK(acp.phase == ACP_PROMPT && !reply.finished);

    /* Real response completes cleanly; duplicate response with same id is ignored. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    CHECK(reply.finished && acp.phase == ACP_DONE);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"error\":"
         "{\"code\":-32000,\"message\":\"late\"}}");
    CHECK(reply.finished && reply.failure == FAIL_NONE);

    acp_free(&acp);
    reply_free(&reply);
}

static void test_opencode_acp_transcript(void)
{
    /* Replay real opencode acp v2.7.0 quirks: extra sessionCapabilities/_meta/authMethods,
       both configOptions and modes, effort without "medium", available_commands_update,
       session_info_update, messageId on chunks, usage_update, and non-overlapping
       cachedReadTokens/thoughtTokens in prompt result usage. */
    Acp acp;
    Reply reply = {.folder = "/tmp/work"};
    Ask ask = {.prompt = "Say hello.", .effort = "medium", .can = CAN_READ};
    acp_start(&acp, &ask, "/tmp/work");
    free(take_line(&acp));

    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
         "\"agentCapabilities\":{\"loadSession\":true,"
         "\"sessionCapabilities\":{\"additionalDirectories\":{},\"close\":{},\"delete\":{},"
         "\"fork\":{},\"list\":{},\"resume\":{}},\"_meta\":{\"opencode/child\":true}},"
         "\"authMethods\":[{\"id\":\"opencode-login\",\"name\":\"Login\"}],"
         "\"_meta\":{\"steering\":{\"supported\":true}},"
         "\"agentInfo\":{\"name\":\"OpenCode\",\"version\":\"2.7.0\"}}}");
    char *msg = take_line(&acp);
    CHECK(msg != NULL && json_is(json_member(json_parse(msg), "method"), "session/new"));
    free(msg);

    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"ses_real123\","
         "\"configOptions\":["
         "{\"id\":\"model\",\"name\":\"Model\",\"category\":\"model\",\"type\":\"select\","
         "\"currentValue\":\"opencode/fast\",\"options\":[{\"value\":\"opencode/fast\","
         "\"name\":\"Fast\"}]},"
         "{\"id\":\"effort\",\"name\":\"Effort\",\"category\":\"thought_level\","
         "\"type\":\"select\",\"currentValue\":\"default\","
         "\"options\":[{\"value\":\"low\",\"name\":\"Low\"},"
         "{\"value\":\"high\",\"name\":\"High\"},{\"value\":\"default\",\"name\":\"Default\"}]},"
         "{\"id\":\"mode\",\"name\":\"Session Mode\",\"category\":\"mode\",\"type\":\"select\","
         "\"currentValue\":\"build\",\"options\":[{\"value\":\"build\",\"name\":\"Build\"},"
         "{\"value\":\"plan\",\"name\":\"Plan\"}]}],"
         "\"modes\":{\"currentModeId\":\"build\",\"availableModes\":["
         "{\"id\":\"build\",\"name\":\"Build\"},{\"id\":\"plan\",\"name\":\"Plan\"}]}}}");
    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"ses_real123\",\"update\":{\"sessionUpdate\":"
         "\"available_commands_update\",\"availableCommands\":[{\"name\":\"init\"}]}}}");

    /* Prefers configOptions mode switch to plan and skips absent "medium" effort. */
    msg = take_line(&acp);
    CHECK(msg != NULL && json_is(json_member(json_parse(msg), "method"),
                                 "session/set_config_option"));
    CHECK(json_is(json_member(json_member(json_parse(msg), "params"), "configId"), "mode"));
    CHECK(json_is(json_member(json_member(json_parse(msg), "params"), "value"), "plan"));
    free(msg);

    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"configOptions\":[]}}");
    msg = take_line(&acp);
    CHECK(msg != NULL && json_is(json_member(json_parse(msg), "method"), "session/prompt"));
    free(msg);

    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"ses_real123\",\"update\":{\"sessionUpdate\":\"session_info_update\","
         "\"title\":\"Greeting\"}}}");
    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"ses_real123\",\"update\":{\"sessionUpdate\":\"agent_thought_chunk\","
         "\"messageId\":\"msg_1:reasoning:0\",\"content\":{\"type\":\"text\",\"text\":\"hmm\"}}}}");
    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"ses_real123\",\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
         "\"messageId\":\"msg_1\",\"content\":{\"type\":\"text\",\"text\":\"Hello!\"}}}}");
    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"ses_real123\",\"update\":{\"sessionUpdate\":\"usage_update\","
         "\"used\":8084,\"size\":200000,\"cost\":{\"amount\":0,\"currency\":\"USD\"}}}}");
    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"id\":4,\"result\":{\"stopReason\":\"end_turn\","
         "\"usage\":{\"inputTokens\":3718,\"outputTokens\":3,\"totalTokens\":8084,"
         "\"thoughtTokens\":11,\"cachedReadTokens\":4352},\"_meta\":{}}}");

    CHECK(acp.phase == ACP_DONE && reply.finished && reply.failure == FAIL_NONE);
    CHECK_TEXT(reply.session, "ses_real123");
    CHECK_TEXT(buffer_string(&reply.text), "Hello!");
    CHECK(reply.tokens.known && reply.tokens.input == 8070 && reply.tokens.output == 14);
    acp_free(&acp);
    reply_free(&reply);

    /* Spec-inclusive usage (inputTokens includes cachedReadTokens) is not double-counted. */
    start_at_prompt(&acp, &reply, CAN_READ, "/tmp/work");
    feed(&acp, &reply,
         "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\","
         "\"usage\":{\"inputTokens\":18000,\"outputTokens\":3000,\"totalTokens\":21000,"
         "\"cachedReadTokens\":12000}}}");
    CHECK(reply.tokens.known && reply.tokens.input == 18000 && reply.tokens.output == 3000);
    acp_free(&acp);
    reply_free(&reply);
}

int main(void)
{
    lang_english = false;
    test_basic_flow_and_streaming();
    test_keep_text_when_nothing_after_tool();
    test_wrong_protocol_version();
    test_session_resume_and_load_replay();
    test_modes_models_and_effort();
    test_permissions();
    test_errors_stop_reasons_and_robustness();
    test_opencode_acp_transcript();
    return check_failures != 0;
}
