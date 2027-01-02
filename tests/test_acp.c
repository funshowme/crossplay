/* Checks the ACP (version 1) JSON-RPC message layer line by line, without starting processes. */

#include "acp.h"
#include "check.h"
#include "files.h"
#include "lang.h"

#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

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
    Json info = json_member(params, "clientInfo");
    CHECK(json_is(json_member(info, "version"), CROSSPLAY_VERSION));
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
    /* Draft token_usage notifications are not part of ACP v1 and must be ignored. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"token_usage\","
         "\"usage\":{\"inputTokens\":100,\"outputTokens\":20}}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    CHECK(reply.finished);
    CHECK_TEXT(buffer_string(&reply.text), "Updated a.c.");
    CHECK(!reply.tokens.known);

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
    CHECK_TEXT(buffer_string(&reply.error), "沒有 nonexistent 這個模型。可以寫：a");
    acp_free(&acp);
    reply_free(&reply);

    /* Only some of them when there are very many, also in groups. */
    acp_start(&acp, &ask3, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s4\","
         "\"configOptions\":[{\"id\":\"m\",\"category\":\"model\",\"type\":\"select\","
         "\"options\":[{\"group\":\"g\",\"options\":[{\"value\":\"a\"},{\"value\":\"b\"},"
         "{\"value\":\"c\"},{\"value\":\"d\"}]},{\"value\":\"e\"},{\"value\":\"f\"},"
         "{\"value\":\"g\"},{\"value\":\"h\"}]}]}}");
    CHECK_TEXT(buffer_string(&reply.error),
               "沒有 nonexistent 這個模型。可以寫：a、b、c、d、e、f、…");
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
    CHECK(reply.acted && reply.command_started);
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
    CHECK(reply.acted && !reply.command_started);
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

    /* Execute under CAN_EDIT -> rejected; never pick reject_always, cancel instead. */
    resp = ask_perm(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":24,\"method\":"
                    "\"session/request_permission\",\"params\":{\"sessionId\":\"s1\","
                    "\"toolCall\":{\"toolCallId\":\"e4\",\"kind\":\"execute\"},"
                    "\"options\":[{\"optionId\":\"ao\",\"name\":\"Allow\",\"kind\":\"allow_once\"},"
                    "{\"optionId\":\"ra\",\"name\":\"Deny\",\"kind\":\"reject_always\"}]}}");
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "outcome"), "cancelled"));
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

static void test_permission_edge_cases(void)
{
    const char *opts =
        "\"options\":["
        "{\"optionId\":\"ao\",\"name\":\"Allow once\",\"kind\":\"allow_once\"},"
        "{\"optionId\":\"ro\",\"name\":\"Reject once\",\"kind\":\"reject_once\"}]";
    Acp acp;
    Reply reply;
    Buffer req = {0};
    char *resp;
    Json outcome;

    /* 1. CAN_EDIT rejects edit/delete/move when no path can be found. */
    start_at_prompt(&acp, &reply, CAN_EDIT, "/project");
    static const char *const writes[] = {"edit", "delete", "move"};
    for (size_t i = 0; i < 3; i++) {
        buffer_clear(&req);
        buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":%u,\"method\":"
                      "\"session/request_permission\",\"params\":{\"sessionId\":\"s1\","
                      "\"toolCall\":{\"toolCallId\":\"np%u\",\"kind\":\"%s\"},%s}}",
                      (unsigned)(10 + i), (unsigned)i, writes[i], opts);
        resp = ask_perm(&acp, &reply, req.data);
        outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
        CHECK(json_is(json_member(outcome, "optionId"), "ro"));
        free(resp);
    }

    /* 3. CAN_EDIT: read/search/edit with command and no path -> rejected; with path -> allowed. */
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":20,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"c1\","
                  "\"kind\":\"read\",\"rawInput\":{\"command\":\"cat /etc/passwd\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":21,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"c2\","
                  "\"kind\":\"edit\",\"rawInput\":{\"command\":\"str_replace\","
                  "\"path\":\"/project/a.c\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    /* 4. source/target/src/dst/destination only checked for kind == "move". */
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":22,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"s1\","
                  "\"kind\":\"edit\",\"rawInput\":{\"path\":\"/project/a.c\","
                  "\"source\":\"// comment\\nint x = 1;\",\"target\":\"// other\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":23,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"m1\","
                  "\"kind\":\"move\",\"rawInput\":{\"source\":\"/etc/passwd\","
                  "\"target\":\"/project/a.c\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":24,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"m2\","
                  "\"kind\":\"move\",\"rawInput\":{\"src\":\"/project/a.c\","
                  "\"destination\":\"/project/b.c\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    /* 5. file:// URL with '%' is always treated as outside; clean file:// and local '%' ok. */
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":25,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"f1\","
                  "\"kind\":\"edit\",\"locations\":[{\"path\":"
                  "\"file:///project/%%2e%%2e/secret\"}]},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":26,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"f2\","
                  "\"kind\":\"edit\",\"locations\":[{\"path\":\"file:///project/src/ok.c\"}]},"
                  "%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":27,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"f3\","
                  "\"kind\":\"edit\",\"locations\":[{\"path\":\"/project/100%%.txt\"}]},%s}}",
                  opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    /* Outside read rejected under CAN_EDIT too. */
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":28,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"r_out\","
                  "\"kind\":\"read\",\"locations\":[{\"path\":\"/etc/passwd\"}]},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);
    acp_free(&acp);
    reply_free(&reply);

    /* 2 & 3. CAN_READ rejects outside read/search and disguised commands; pathless search ok. */
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":30,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"cr1\","
                  "\"kind\":\"read\",\"locations\":[{\"path\":\"/etc/passwd\"}]},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":31,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"cr2\","
                  "\"kind\":\"search\",\"rawInput\":{\"path\":\"/etc\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ro"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":32,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"cr3\","
                  "\"kind\":\"search\",\"rawInput\":{\"pattern\":\"TODO\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    static const char *const cmd_cases[] = {
        "\"kind\":\"read\",\"rawInput\":{\"command\":\"cat a\"}",
        "\"kind\":\"search\",\"rawInput\":{\"cmd\":[\"rg\",\"a\"]}",
        "\"kind\":\"think\",\"rawInput\":{\"script\":\"id\"}",
        "\"kind\":\"fetch\",\"rawInput\":{\"CommandLine\":\"curl x\"}"
    };
    for (size_t i = 0; i < 4; i++) {
        buffer_clear(&req);
        buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":%u,\"method\":"
                      "\"session/request_permission\",\"params\":{\"sessionId\":\"s1\","
                      "\"toolCall\":{\"toolCallId\":\"cmd%u\",%s},%s}}",
                      (unsigned)(33 + i), (unsigned)i, cmd_cases[i], opts);
        resp = ask_perm(&acp, &reply, req.data);
        outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
        CHECK(json_is(json_member(outcome, "optionId"), "ro"));
        free(resp);
    }
    acp_free(&acp);
    reply_free(&reply);

    /* CAN_RUN still allows outside read and disguised commands. */
    start_at_prompt(&acp, &reply, CAN_RUN, "/project");
    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":40,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"run1\","
                  "\"kind\":\"read\",\"locations\":[{\"path\":\"/etc/passwd\"}]},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    buffer_clear(&req);
    buffer_format(&req, "{\"jsonrpc\":\"2.0\",\"id\":41,\"method\":\"session/request_permission\","
                  "\"params\":{\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"run2\","
                  "\"kind\":\"read\",\"rawInput\":{\"command\":\"ls\"}},%s}}", opts);
    resp = ask_perm(&acp, &reply, req.data);
    outcome = json_member(json_member(json_parse(resp), "result"), "outcome");
    CHECK(json_is(json_member(outcome, "optionId"), "ao"));
    free(resp);

    buffer_free(&req);
    acp_free(&acp);
    reply_free(&reply);
}

static void test_multi_file_and_many_tools(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_RUN, "/project");

    /* 6. Multi-file edit with locations on start and empty completion update reports all 3. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"multi1\",\"kind\":\"edit\",\"status\":\"in_progress\","
         "\"locations\":[{\"path\":\"/project/a.c\"},{\"path\":\"/project/b.c\"},"
         "{\"path\":\"/project/c.c\"}]}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
         "\"toolCallId\":\"multi1\",\"status\":\"completed\"}}}");
    CHECK(reply.changed.count == 3);
    CHECK(list_has(&reply.changed, "a.c") && list_has(&reply.changed, "b.c")
          && list_has(&reply.changed, "c.c"));

    /* Multi-file edit with diff entries on start and empty completion update. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"multi2\",\"kind\":\"edit\",\"status\":\"in_progress\","
         "\"content\":[{\"type\":\"diff\",\"path\":\"/project/d.c\",\"newText\":\"1\"},"
         "{\"type\":\"diff\",\"path\":\"/project/e.c\",\"newText\":\"2\"}]}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
         "\"toolCallId\":\"multi2\",\"status\":\"completed\"}}}");
    CHECK(reply.changed.count == 5);
    CHECK(list_has(&reply.changed, "d.c") && list_has(&reply.changed, "e.c"));

    /* Multi-file read with locations on start and empty completion update reports all 3. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"mread\",\"kind\":\"read\",\"status\":\"in_progress\","
         "\"locations\":[{\"path\":\"/project/r1.c\"},{\"path\":\"/project/r2.c\"},"
         "{\"path\":\"/project/r3.c\"}]}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
         "\"toolCallId\":\"mread\",\"status\":\"completed\"}}}");
    CHECK(reply.read.count == 3);
    CHECK(list_has(&reply.read, "r1.c") && list_has(&reply.read, "r2.c")
          && list_has(&reply.read, "r3.c"));

    /* 7. More than 256 tools evicts the oldest so later edits still record their files. */
    Buffer ev = {0};
    for (int i = 0; i < 260; i++) {
        buffer_clear(&ev);
        buffer_format(&ev, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
                      "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
                      "\"toolCallId\":\"s%d\",\"kind\":\"search\",\"status\":\"completed\"}}}", i);
        feed(&acp, &reply, ev.data);
    }
    CHECK(acp.tool_count == 256);
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\","
         "\"toolCallId\":\"late\",\"kind\":\"edit\",\"status\":\"in_progress\","
         "\"locations\":[{\"path\":\"/project/late.c\"}]}}}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
         "\"toolCallId\":\"late\",\"status\":\"completed\"}}}");
    CHECK(list_has(&reply.changed, "late.c"));
    buffer_free(&ev);
    acp_free(&acp);
    reply_free(&reply);
}

/* Asks for permission. Returns whether Crossplay agrees. */
static bool allows(Acp *acp, Reply *reply, const char *tool)
{
    Buffer request = {0};
    buffer_format(&request, "{\"jsonrpc\":\"2.0\",\"id\":70,"
                  "\"method\":\"session/request_permission\",\"params\":{\"sessionId\":\"s1\","
                  "\"toolCall\":{%s},\"options\":["
                  "{\"optionId\":\"yes\",\"kind\":\"allow_once\"},"
                  "{\"optionId\":\"no\",\"kind\":\"reject_once\"}]}}", tool);
    char *answer = ask_perm(acp, reply, request.data);
    Json outcome = json_member(json_member(json_parse(answer), "result"), "outcome");
    bool yes = json_is(json_member(outcome, "optionId"), "yes");
    CHECK(yes || json_is(json_member(outcome, "optionId"), "no")
          || json_is(json_member(outcome, "outcome"), "cancelled"));
    free(answer);
    buffer_free(&request);
    return yes;
}

/* Nobody can judge these, so the answer is no. */
static void test_unclear_requests(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_RUN, "/project");
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"a\",\"kind\":\"other\",\"title\":\"send_mail\","
                  "\"rawInput\":{\"to\":\"somebody\",\"path\":\"/project/a.c\"}"));
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"b\",\"title\":\"send_mail\""));
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"c\",\"kind\":\"new_kind\""));
    CHECK(allows(&acp, &reply, "\"toolCallId\":\"d\",\"kind\":\"other\","
                 "\"rawInput\":{\"command\":\"make\"}"));
    CHECK(allows(&acp, &reply, "\"toolCallId\":\"e\",\"kind\":\"execute\""));
    CHECK(allows(&acp, &reply, "\"toolCallId\":\"f\",\"kind\":\"switch_mode\""));
    CHECK(allows(&acp, &reply, "\"toolCallId\":\"g\",\"kind\":\"delete\""));
    acp_free(&acp);
    reply_free(&reply);

    /* The folder in which something works does not say what it works on. */
    start_at_prompt(&acp, &reply, CAN_EDIT, "/project");
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"a\",\"kind\":\"edit\","
                  "\"rawInput\":{\"cwd\":\"/project\"}"));
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"b\",\"kind\":\"read\","
                  "\"rawInput\":{\"command\":\"rm a.c\",\"cwd\":\"/project\"}"));
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"c\",\"kind\":\"search\","
                  "\"rawInput\":{\"pattern\":\"a\",\"dir\":\"/etc\"}"));
    CHECK(allows(&acp, &reply, "\"toolCallId\":\"d\",\"kind\":\"search\","
                 "\"rawInput\":{\"pattern\":\"a\",\"dir\":\"/project/src\"}"));
    acp_free(&acp);
    reply_free(&reply);
}

static void tool_ends(Acp *acp, Reply *reply, const char *id, const char *status)
{
    Buffer update = {0};
    buffer_format(&update, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
                  "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call_update\","
                  "\"toolCallId\":\"%s\",\"status\":\"%s\"}}}", id, status);
    feed(acp, reply, update.data);
    buffer_free(&update);
}

/* The chat room must not say that somebody ran what Crossplay did not allow. */
static void test_refused_tools(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\",\"toolCallId\":\"a\","
         "\"kind\":\"execute\",\"status\":\"pending\",\"rawInput\":{\"command\":\"rm a.c\"}}}}");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 rm a.c");
    CHECK(!reply.command_started);
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"a\",\"kind\":\"execute\","
                  "\"rawInput\":{\"command\":\"rm a.c\"}"));
    CHECK_TEXT(buffer_string(&reply.status), "");
    tool_ends(&acp, &reply, "a", "failed");
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"unnamed\",\"kind\":\"execute\""));
    tool_ends(&acp, &reply, "unnamed", "failed");
    CHECK(reply.ran.count == 0 && !reply.command_started);
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"b\",\"kind\":\"edit\","
                  "\"locations\":[{\"path\":\"/project/b.c\"}]"));
    tool_ends(&acp, &reply, "b", "failed");
    CHECK(reply.changed.count == 0);

    /* But it has to say so when the program did it anyway, or when it never asked. */
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"c\",\"kind\":\"execute\","
                  "\"rawInput\":{\"command\":\"make\"}"));
    tool_ends(&acp, &reply, "c", "completed");
    CHECK(reply.ran.count == 1 && strcmp(reply.ran.items[0], "make") == 0);
    CHECK(reply.command_started);
    acp_free(&acp);
    reply_free(&reply);

    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
         "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"tool_call\",\"toolCallId\":\"d\","
         "\"kind\":\"execute\",\"status\":\"pending\",\"rawInput\":{\"command\":\"false\"}}}}");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 false");
    tool_ends(&acp, &reply, "d", "failed");
    CHECK_TEXT(buffer_string(&reply.status), "");
    CHECK(reply.command_started && reply.ran.count == 1
          && strcmp(reply.ran.items[0], "false（沒有成功）") == 0);
    acp_free(&acp);
    reply_free(&reply);
}

/* What Crossplay sends after it got a session with these modes. */
static void check_next(Can can, bool resume, const char *result, const char *method,
                       const char *mode)
{
    Ask ask = {.prompt = "Hi", .can = can, .session = resume ? "s1" : NULL};
    Acp acp;
    Reply reply = {.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    free(take_line(&acp));
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
         "\"agentCapabilities\":{\"sessionCapabilities\":{\"resume\":{}}}}}");
    free(take_line(&acp));
    Buffer answer = {0};
    buffer_format(&answer, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s1\",%s}}",
                  result);
    feed(&acp, &reply, answer.data);
    buffer_free(&answer);
    char *line = take_line(&acp);
    Json params = json_member(json_parse(line), "params");
    CHECK(json_is(json_member(json_parse(line), "method"), method));
    if (mode != NULL) {
        CHECK(json_is(json_member(params, "value"), mode)
              || json_is(json_member(params, "modeId"), mode));
    }
    free(line);
    acp_free(&acp);
    reply_free(&reply);
}

#define OPTION(id) "{\"value\":\"" id "\",\"name\":\"x\"}"
#define CONFIG(now, options) "\"configOptions\":[{\"id\":\"m\",\"category\":\"mode\"," \
    "\"type\":\"select\",\"currentValue\":\"" now "\",\"options\":[" options "]}]"
#define MODE(id) "{\"id\":\"" id "\",\"name\":\"x\"}"
#define MODES(now, modes) "\"modes\":{\"currentModeId\":\"" now "\",\"availableModes\":[" modes "]}"

static void test_mode_switching_rules(void)
{
    /* Somebody who may only read gets the mode that fits best for chatting. */
    check_next(CAN_READ, false, CONFIG("build", OPTION("build") "," OPTION("plan") ","
               OPTION("ask")), "session/set_config_option", "ask");
    check_next(CAN_READ, false, MODES("build", MODE("build") "," MODE("plan") "," MODE("ask")),
               "session/set_mode", "ask");
    check_next(CAN_READ, true, CONFIG("ask", OPTION("build") "," OPTION("ask")), "session/prompt",
               NULL);

    /* After more rights, an old conversation may still be in the mode for plans. A mode that
       does not ask any more is never chosen. */
    check_next(CAN_EDIT, true, CONFIG("plan", OPTION("plan") "," OPTION("ask") "," OPTION("YOLO")
               "," OPTION("bypassPermissions") "," OPTION("full-access") "," OPTION("dangerMode")
               "," OPTION("unsafe") "," OPTION("skip-checks") "," OPTION("trust-all")
               "," OPTION("dontAsk") "," OPTION("dont-ask") "," OPTION("dont_ask")
               "," OPTION("auto-approve") "," OPTION("auto_approve") "," OPTION("autoApprove")
               "," OPTION("build")), "session/set_config_option", "build");
    check_next(CAN_RUN, true, MODES("plan", MODE("plan") "," MODE("yolo") "," MODE("code")),
               "session/set_mode", "code");
    check_next(CAN_RUN, true, MODES("plan", MODE("plan") "," MODE("yolo") "," MODE("bypass")),
               "session/prompt", NULL);

    /* In all other cases the program knows best how it starts. In some programs "ask" and
       "read-only" mean that they ask before they change something. */
    check_next(CAN_RUN, false, MODES("plan", MODE("plan") "," MODE("code")), "session/prompt",
               NULL);
    check_next(CAN_EDIT, false, CONFIG("plan", OPTION("plan") "," OPTION("build")),
               "session/prompt", NULL);
    check_next(CAN_RUN, true, MODES("ask", MODE("ask") "," MODE("code")), "session/prompt", NULL);
    check_next(CAN_EDIT, true, CONFIG("read-only", OPTION("read-only") "," OPTION("auto")),
               "session/prompt", NULL);
    check_next(CAN_RUN, true, MODES("build", MODE("code") "," MODE("build")), "session/prompt",
               NULL);
}

/* An update with these fields. */
static void sends(Acp *acp, Reply *reply, const char *update, const char *fields)
{
    Buffer line = {0};
    buffer_format(&line, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{"
                  "\"sessionId\":\"s1\",\"update\":{\"sessionUpdate\":\"%s\",%s}}}", update, fields);
    feed(acp, reply, line.data);
    buffer_free(&line);
}

static void test_late_command(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_RUN, "/project");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"t\",\"kind\":\"search\",\"status\":\"in_progress\"");
    CHECK(!reply.command_started);
    sends(&acp, &reply, "tool_call_update",
          "\"toolCallId\":\"t\",\"rawInput\":{\"cmd\":[\"make\",\"all\"]}");
    CHECK(reply.command_started && reply.ran.count == 0);
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"p\",\"kind\":\"execute\",\"status\":\"pending\"");
    CHECK(reply.command_started);
    acp_free(&acp);
    reply_free(&reply);
}

/* Only what has really begun can have changed files. */
static void test_canceled_command(void)
{
    static const char *const words[] = {"cancelled", "canceled"};
    for (size_t i = 0; i < 2; i++) {
        Acp acp;
        Reply reply;
        start_at_prompt(&acp, &reply, CAN_RUN, "/project");
        sends(&acp, &reply, "tool_call", "\"toolCallId\":\"w\",\"kind\":\"execute\","
              "\"status\":\"pending\",\"rawInput\":{\"command\":\"make\"}");
        tool_ends(&acp, &reply, "w", words[i]);
        sends(&acp, &reply, "tool_call", "\"toolCallId\":\"o\",\"kind\":\"other\","
              "\"status\":\"pending\",\"rawInput\":{\"command\":\"make\"}");
        tool_ends(&acp, &reply, "o", words[i]);
        CHECK(!reply.command_started);
        sends(&acp, &reply, "tool_call", "\"toolCallId\":\"r\",\"kind\":\"execute\","
              "\"status\":\"in_progress\",\"rawInput\":{\"command\":\"make\"}");
        CHECK(reply.command_started);
        reply.command_started = false;
        tool_ends(&acp, &reply, "r", words[i]);
        CHECK(reply.command_started);
        acp_free(&acp);
        reply_free(&reply);
    }

    /* A tool that has a command under another name, and does it although Crossplay said no. */
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    const char *tool = "\"toolCallId\":\"n\",\"kind\":\"other\",\"rawInput\":{\"command\":\"make\"}";
    CHECK(!allows(&acp, &reply, tool));
    tool_ends(&acp, &reply, "n", "failed");
    CHECK(!reply.command_started && !reply.acted);
    tool = "\"toolCallId\":\"y\",\"kind\":\"other\",\"rawInput\":{\"command\":\"make\"}";
    CHECK(!allows(&acp, &reply, tool));
    tool_ends(&acp, &reply, "y", "completed");
    CHECK(reply.command_started && reply.acted);
    acp_free(&acp);
    reply_free(&reply);
}

/* The line about what goes on now is never about a tool that has ended. */
static void test_doing(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_RUN, "/project");

    /* The command, or the file, may only come with a later update. */
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"t1\",\"kind\":\"execute\",\"title\":\"Run tests\","
          "\"status\":\"in_progress\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 Run tests");
    sends(&acp, &reply, "tool_call_update",
          "\"toolCallId\":\"t1\",\"rawInput\":{\"command\":\"ctest\"},"
          "\"status\":\"completed\"");
    CHECK_TEXT(buffer_string(&reply.status), "");
    CHECK(reply.doing.count == 0 && reply.ran.count == 1
          && strcmp(reply.ran.items[0], "ctest") == 0);

    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"t2\",\"kind\":\"edit\",\"title\":\"Edit file\","
          "\"status\":\"pending\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在修改 Edit file");
    sends(&acp, &reply, "tool_call_update",
          "\"toolCallId\":\"t2\",\"locations\":[{\"path\":\"/project/a.c\"}],"
          "\"status\":\"in_progress\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在修改 a.c");
    CHECK(reply.doing.count == 1);
    tool_ends(&acp, &reply, "t2", "completed");
    CHECK_TEXT(buffer_string(&reply.status), "");
    CHECK(reply.doing.count == 0 && list_has(&reply.changed, "a.c"));

    /* A new list of places takes the place of the earlier one. */
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"t3\",\"kind\":\"edit\","
          "\"locations\":[{\"path\":\"/project/src\"}],\"status\":\"in_progress\"");
    sends(&acp, &reply, "tool_call_update",
          "\"toolCallId\":\"t3\",\"locations\":[{\"path\":\"/project/src/b.c\"}],"
          "\"status\":\"completed\"");
    CHECK(reply.changed.count == 2 && list_has(&reply.changed, "src/b.c"));

    /* Two at the same time, and the newer one ends first. */
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"c1\",\"kind\":\"read\","
          "\"locations\":[{\"path\":\"/project/r.c\"}],\"status\":\"in_progress\"");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"c2\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"make\"},\"status\":\"in_progress\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 make");
    tool_ends(&acp, &reply, "c2", "completed");
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 r.c");
    CHECK(reply.doing.count == 1);
    tool_ends(&acp, &reply, "c1", "completed");
    CHECK_TEXT(buffer_string(&reply.status), "");
    CHECK(reply.doing.count == 0);

    /* Two do the same thing. */
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"d1\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"make\"},\"status\":\"in_progress\"");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"d2\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"make\"},\"status\":\"in_progress\"");
    tool_ends(&acp, &reply, "d1", "completed");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 make");
    CHECK(reply.doing.count == 1);
    tool_ends(&acp, &reply, "d2", "completed");
    CHECK_TEXT(buffer_string(&reply.status), "");
    CHECK(reply.doing.count == 0);

    /* Some programs have their own words for the end. What nobody knows changes nothing. */
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"u1\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"sleep 60\"},\"status\":\"in_progress\"");
    tool_ends(&acp, &reply, "u1", "queued");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 sleep 60");
    CHECK(reply.doing.count == 1);
    tool_ends(&acp, &reply, "u1", "cancelled");
    CHECK_TEXT(buffer_string(&reply.status), "");
    CHECK(list_has(&reply.ran, "sleep 60（沒有成功）"));

    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"u2\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"sleep 30\"},\"status\":\"in_progress\"");
    tool_ends(&acp, &reply, "u2", "canceled");
    CHECK_TEXT(buffer_string(&reply.status), "");
    CHECK(list_has(&reply.ran, "sleep 30（沒有成功）"));

    acp_free(&acp);
    reply_free(&reply);
}

/* What Crossplay refused does not go on, and everything else still does. */
static void test_refused_doing(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_RUN, "/project");

    /* Crossplay only ever allows something once. */
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"na1\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"only-always\"},\"status\":\"pending\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 only-always");
    char *ans = ask_perm(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":80,\"method\":\"session/request_permission\",\"params\":{"
        "\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"na1\"},\"options\":["
        "{\"optionId\":\"all\",\"kind\":\"allow_always\"},"
        "{\"optionId\":\"no\",\"kind\":\"reject_once\"}]}}");
    Json out = json_member(json_member(json_parse(ans), "result"), "outcome");
    CHECK(json_is(json_member(out, "optionId"), "no"));
    free(ans);
    CHECK_TEXT(buffer_string(&reply.status), "");
    tool_ends(&acp, &reply, "na1", "failed");
    CHECK(!list_has(&reply.ran, "only-always（沒有成功）"));

    /* After Esc nothing is allowed any more. */
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"es1\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"after-esc\"},\"status\":\"pending\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 after-esc");
    acp_cancel(&acp);
    free(take_line(&acp));
    ans = ask_perm(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":81,\"method\":\"session/request_permission\",\"params\":{"
        "\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"es1\"},\"options\":["
        "{\"optionId\":\"yes\",\"kind\":\"allow_once\"}]}}");
    out = json_member(json_member(json_parse(ans), "result"), "outcome");
    CHECK(json_is(json_member(out, "outcome"), "cancelled"));
    free(ans);
    CHECK_TEXT(buffer_string(&reply.status), "");
    tool_ends(&acp, &reply, "es1", "cancelled");
    CHECK(!list_has(&reply.ran, "after-esc（沒有成功）"));
    acp_free(&acp);
    reply_free(&reply);

    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"keep\",\"kind\":\"read\","
          "\"locations\":[{\"path\":\"/project/k.c\"}],\"status\":\"in_progress\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 k.c");
    /* Nobody had heard of this one before. */
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"bad1\",\"kind\":\"execute\","
                  "\"rawInput\":{\"command\":\"rm -rf /\"}"));
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 k.c");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"bad2\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"rm -rf /\"},\"status\":\"pending\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 rm -rf /");
    CHECK(!allows(&acp, &reply, "\"toolCallId\":\"bad2\",\"kind\":\"execute\","
                  "\"rawInput\":{\"command\":\"rm -rf /\"}"));
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 k.c");
    tool_ends(&acp, &reply, "bad2", "in_progress");
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 k.c");
    tool_ends(&acp, &reply, "bad2", "cancelled");
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 k.c");
    CHECK(reply.ran.count == 0);
    acp_free(&acp);
    reply_free(&reply);
}

/* Only while somebody answers, something goes on or can be allowed. */
static void test_only_while_answering(void)
{
    static const char *const ends[] = {
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}",
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"error\":{\"code\":-32603,\"message\":\"boom\"}}"
    };
    const char *make = "\"toolCallId\":\"m1\",\"kind\":\"execute\","
                       "\"rawInput\":{\"command\":\"make\"}";
    Acp acp;
    Reply reply;
    for (size_t i = 0; i < 2; i++) {
        Ask ask = {.prompt = "Go", .can = CAN_RUN};
        reply = (Reply){.folder = "/project"};
        acp_start(&acp, &ask, "/project");
        free(take_line(&acp));
        CHECK(!allows(&acp, &reply, make));
        feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
        free(take_line(&acp));
        CHECK(!allows(&acp, &reply, make));
        feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s1\"}}");
        free(take_line(&acp));
        CHECK(allows(&acp, &reply, "\"toolCallId\":\"r1\",\"kind\":\"read\"") && !reply.acted);
        CHECK(allows(&acp, &reply, make) && reply.acted);
        sends(&acp, &reply, "tool_call", make);
        CHECK_TEXT(buffer_string(&reply.status), "正在執行 make");
        feed(&acp, &reply, ends[i]);
        CHECK(reply.doing.count == 0 && reply.status.size == 0);
        CHECK(!allows(&acp, &reply, make));
        acp_free(&acp);
        reply_free(&reply);
    }
}

#ifndef _WIN32
static void path_request(Buffer *tool, const char *kind, const char *folder, const char *path)
{
    buffer_format(tool, "\"toolCallId\":\"%s %s\",\"kind\":\"%s\","
                  "\"locations\":[{\"path\":\"%s%s%s\"}]", kind, path, kind, folder,
                  *folder == '\0' ? "" : "/", path);
}

/* A project can contain links that lead out of it. */
static void test_links(const char *work)
{
    static const struct {
        const char *path;
        bool inside;
    } cases[] = {
        {"src/new.c", true}, {"src/a/b/new.c", true}, {"inner/new.c", true}, {"inner", true},
        {"none/../src/new.c", true},
        {"out", false}, {"out/", false}, {"out/new.c", false}, {"out/a/b/new.c", false},
        {"out/../new.c", false}, {"none/../out/new.c", false}, {"inner/../out/x", false},
        {"lost", false}, {"lost/", false}, {"lost/new.c", false}, {"drive:/new.c", false},
    };
    Buffer path = {0};
    CHECK(folder_create(work) && chdir(work) == 0 && folder_create("other")
          && folder_create("project") && folder_create("project/src"));
    CHECK(symlink("src", "project/inner") == 0 && symlink("../other", "project/out") == 0
          && symlink("../other/gone", "project/lost") == 0
          && symlink("../other", "project/drive:") == 0 && symlink("project", "alias") == 0);
    char *folder = folder_resolve("project");
    char *alias = folder_resolve(".");
    buffer_format(&path, "%s/alias", alias);

    Acp acp;
    Reply reply;
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        /* The same file, once with its full path and once seen from the project. */
        for (int full = 0; full < 2; full++) {
            Buffer tool = {0};
            path_request(&tool, "edit", full ? folder : "", cases[i].path);
            start_at_prompt(&acp, &reply, CAN_EDIT, folder);
            if (allows(&acp, &reply, tool.data) != cases[i].inside) {
                fprintf(stderr, "edit %s\n", cases[i].path);
                CHECK(false);
            }
            buffer_clear(&tool);
            path_request(&tool, "read", full ? folder : "", cases[i].path);
            CHECK(allows(&acp, &reply, tool.data) == cases[i].inside);
            buffer_free(&tool);
            acp_free(&acp);
            reply_free(&reply);
        }
    }

    /* Another name for the same folder is fine, like /tmp on a Mac. */
    Buffer tool = {0};
    start_at_prompt(&acp, &reply, CAN_EDIT, path.data);
    path_request(&tool, "edit", folder, "src/new.c");
    CHECK(allows(&acp, &reply, tool.data));
    buffer_clear(&tool);
    path_request(&tool, "edit", path.data, "src/new.c");
    CHECK(allows(&acp, &reply, tool.data));
    buffer_clear(&tool);
    path_request(&tool, "edit", path.data, "out/new.c");
    CHECK(!allows(&acp, &reply, tool.data));
    acp_free(&acp);
    reply_free(&reply);
    buffer_clear(&tool);
    start_at_prompt(&acp, &reply, CAN_EDIT, folder);
    path_request(&tool, "edit", path.data, "src/new.c");
    CHECK(allows(&acp, &reply, tool.data));
    acp_free(&acp);
    reply_free(&reply);
    buffer_free(&tool);
    buffer_free(&path);
    free(alias);
    free(folder);
}
#endif

/* What does not belong to this conversation is neither shown nor allowed. */
static void test_other_session(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_EDIT, "/project");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"t1\",\"kind\":\"read\","
          "\"locations\":[{\"path\":\"/project/k.c\"}],\"status\":\"in_progress\"");
    CHECK(acp.tool_count == 1);
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 k.c");

    static const char *const bad_sids[] = {
        "", "\"sessionId\":null,", "\"sessionId\":123,", "\"sessionId\":\"other\","
    };
    for (size_t i = 0; i < sizeof(bad_sids) / sizeof(*bad_sids); i++) {
        Buffer msg = {0};
        buffer_format(&msg, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{%s"
                      "\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
                      "\"content\":{\"type\":\"text\",\"text\":\"@B hijack\"}}}}", bad_sids[i]);
        feed(&acp, &reply, msg.data);
        buffer_clear(&msg);
        buffer_format(&msg, "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{%s"
                      "\"update\":{\"sessionUpdate\":\"tool_call\",\"toolCallId\":\"bad%u\","
                      "\"kind\":\"execute\",\"rawInput\":{\"command\":\"rm\"}}}}",
                      bad_sids[i], (unsigned)i);
        feed(&acp, &reply, msg.data);
        buffer_clear(&msg);
        buffer_format(&msg, "{\"jsonrpc\":\"2.0\",\"id\":%u,"
                      "\"method\":\"session/request_permission\",\"params\":{%s"
                      "\"toolCall\":{\"toolCallId\":\"t1\",\"kind\":\"edit\","
                      "\"locations\":[{\"path\":\"/project/a.c\"}]},"
                      "\"options\":[{\"optionId\":\"ao\",\"kind\":\"allow_once\"},"
                      "{\"optionId\":\"ro\",\"kind\":\"reject_once\"}]}}",
                      (unsigned)(90 + i), bad_sids[i]);
        char *ans = ask_perm(&acp, &reply, msg.data);
        Json out = json_member(json_member(json_parse(ans), "result"), "outcome");
        CHECK(json_is(json_member(out, "outcome"), "cancelled"));
        free(ans);
        buffer_free(&msg);
    }
    CHECK_TEXT(buffer_string(&reply.text), "");
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 k.c");
    CHECK(acp.tool_count == 1 && !reply.acted && !acp.tools[0].refused);

    /* The right one is too late after the end. */
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    char *late = ask_perm(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":95,\"method\":\"session/request_permission\",\"params\":{"
        "\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"late1\",\"kind\":\"edit\","
        "\"locations\":[{\"path\":\"/project/a.c\"}]},"
        "\"options\":[{\"optionId\":\"ao\",\"kind\":\"allow_once\"},"
        "{\"optionId\":\"ro\",\"kind\":\"reject_once\"}]}}");
    Json late_out = json_member(json_member(json_parse(late), "result"), "outcome");
    CHECK(json_is(json_member(late_out, "outcome"), "cancelled"));
    free(late);
    CHECK(acp.tool_count == 1 && !reply.acted);
    acp_free(&acp);
    reply_free(&reply);
}

/* Without a reason for the end, the answer may not be complete. */
static void test_no_stop_reason(void)
{
    Acp acp;
    Reply reply;
    static const char *const bad_results[] = {
        "{}", "{\"stopReason\":7}", "{\"stopReason\":null}", "{\"stopReason\":\"\"}"
    };
    for (size_t i = 0; i < sizeof(bad_results) / sizeof(*bad_results); i++) {
        start_at_prompt(&acp, &reply, CAN_READ, "/project");
        sends(&acp, &reply, "agent_message_chunk",
              "\"content\":{\"type\":\"text\",\"text\":\"Half answer\"}");
        Buffer res = {0};
        buffer_format(&res, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":%s}", bad_results[i]);
        feed(&acp, &reply, res.data);
        CHECK(!reply.finished && reply.failure == FAIL_OTHER);
        CHECK(strstr(buffer_string(&reply.error), "AI 沒有正常結束，可能只收到一部分") != NULL);
        buffer_free(&res);
        acp_free(&acp);
        reply_free(&reply);
    }
}

/* Text before and after a tool can be parts of one message. */
static void test_message_id(void)
{
    Acp acp;
    Reply reply;

    /* This is no tool, so nothing ends here. */
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    sends(&acp, &reply, "agent_message_chunk",
          "\"content\":{\"type\":\"text\",\"text\":\"Keep \"}");
    sends(&acp, &reply, "tool_call", "\"kind\":\"read\",\"title\":\"no id\"");
    sends(&acp, &reply, "tool_call", "\"toolCallId\":\"\",\"kind\":\"read\"");
    sends(&acp, &reply, "tool_call", "\"toolCallId\":99,\"kind\":\"read\"");
    CHECK(acp.tool_count == 0);
    sends(&acp, &reply, "agent_message_chunk",
          "\"content\":{\"type\":\"text\",\"text\":\"this.\"}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    CHECK(reply.finished && strcmp(buffer_string(&reply.text), "Keep this.") == 0);
    acp_free(&acp);
    reply_free(&reply);

    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m1\",\"content\":{\"type\":\"text\",\"text\":\"First half \"}");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"r1\",\"kind\":\"read\","
          "\"locations\":[{\"path\":\"/project/a.c\"}],\"status\":\"in_progress\"");
    tool_ends(&acp, &reply, "r1", "completed");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m1\",\"content\":{\"type\":\"text\",\"text\":\"second half\"}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    CHECK(reply.finished && strcmp(buffer_string(&reply.text), "First half second half") == 0);
    CHECK(list_has(&reply.read, "a.c"));
    acp_free(&acp);
    reply_free(&reply);

    /* Two messages without a tool between them are two paragraphs. */
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m1\",\"content\":{\"type\":\"text\",\"text\":\"One\"}");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m2\",\"content\":{\"type\":\"text\",\"text\":\"\\n\"}");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m2\",\"content\":{\"type\":\"text\",\"text\":\"Two\"}");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m2\",\"content\":{\"type\":\"text\",\"text\":\" three\"}");
    sends(&acp, &reply, "agent_message_chunk",
          "\"content\":{\"type\":\"text\",\"text\":\".\"}");
    CHECK_TEXT(buffer_string(&reply.text), "One\n\nTwo three.");
    acp_free(&acp);
    reply_free(&reply);

    /* Another message after a tool takes the place of the earlier one. */
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m1\",\"content\":{\"type\":\"text\",\"text\":\"Checking\"}");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"r1\",\"kind\":\"read\","
          "\"locations\":[{\"path\":\"/project/a.c\"}],\"status\":\"completed\"");
    sends(&acp, &reply, "agent_message_chunk",
          "\"messageId\":\"m2\",\"content\":{\"type\":\"text\",\"text\":\"Done\"}");
    feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"end_turn\"}}");
    CHECK(reply.finished && strcmp(buffer_string(&reply.text), "Done") == 0);
    acp_free(&acp);
    reply_free(&reply);
}

/* The id can be almost any text. */
static void test_session_id(void)
{
    Acp acp;
    Reply reply;
    char ok256[257], bad257[258];
    memset(ok256, 'a', 256);
    ok256[256] = '\0';
    memset(bad257, 'b', 257);
    bad257[257] = '\0';
    const char *const good_ids[] = {"a1.7:session", "-urn:uuid/1.0#x", ok256};
    for (size_t i = 0; i < 3; i++) {
        Ask ask = {.prompt = "Hi", .can = CAN_READ};
        reply = (Reply){.folder = "/project"};
        acp_start(&acp, &ask, "/project");
        free(take_line(&acp));
        feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
             "\"agentCapabilities\":{\"loadSession\":true}}}");
        free(take_line(&acp));
        Buffer res = {0};
        buffer_text(&res, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":");
        json_add_string(&res, good_ids[i]);
        buffer_text(&res, "}}");
        feed(&acp, &reply, res.data);
        free(take_line(&acp));
        CHECK(reply.session != NULL && strcmp(reply.session, good_ids[i]) == 0);
        buffer_free(&res);
        acp_free(&acp);
        reply_free(&reply);
    }
    const char *const bad_ids[] = {
        "bad\\nid", "bad\\u001bid", "bad\\u007fid", "bad\\u0085id", bad257
    };
    for (size_t i = 0; i < 5; i++) {
        Ask ask = {.prompt = "Hi", .can = CAN_READ};
        reply = (Reply){.folder = "/project"};
        acp_start(&acp, &ask, "/project");
        free(take_line(&acp));
        feed(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
             "\"agentCapabilities\":{\"loadSession\":true}}}");
        free(take_line(&acp));
        Buffer res = {0};
        buffer_format(&res, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"%s\"}}",
                      bad_ids[i]);
        feed(&acp, &reply, res.data);
        free(take_line(&acp));
        CHECK(reply.session == NULL);
        buffer_free(&res);
        acp_free(&acp);
        reply_free(&reply);
    }
}

/* "Never" would also count for everything that the human allows later. */
static void test_only_reject_always(void)
{
    Acp acp;
    Reply reply;
    start_at_prompt(&acp, &reply, CAN_READ, "/project");
    sends(&acp, &reply, "tool_call",
          "\"toolCallId\":\"ra1\",\"kind\":\"execute\","
          "\"rawInput\":{\"command\":\"rm x\"},\"status\":\"pending\"");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 rm x");
    char *ans = ask_perm(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":99,\"method\":\"session/request_permission\",\"params\":{"
        "\"sessionId\":\"s1\",\"toolCall\":{\"toolCallId\":\"ra1\",\"kind\":\"execute\"},"
        "\"options\":[{\"optionId\":\"ao\",\"kind\":\"allow_once\"},"
        "{\"optionId\":\"ra\",\"kind\":\"reject_always\"}]}}");
    Json out = json_member(json_member(json_parse(ans), "result"), "outcome");
    CHECK(json_is(json_member(out, "outcome"), "cancelled"));
    free(ans);
    CHECK_TEXT(buffer_string(&reply.status), "");
    tool_ends(&acp, &reply, "ra1", "failed");
    CHECK(reply.ran.count == 0);
    acp_free(&acp);
    reply_free(&reply);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    lang_english = false;
    test_basic_flow_and_streaming();
    test_keep_text_when_nothing_after_tool();
    test_wrong_protocol_version();
    test_session_resume_and_load_replay();
    test_modes_models_and_effort();
    test_permissions();
    test_errors_stop_reasons_and_robustness();
    test_opencode_acp_transcript();
    test_permission_edge_cases();
    test_multi_file_and_many_tools();
    test_unclear_requests();
    test_refused_tools();
    test_late_command();
    test_canceled_command();
    test_doing();
    test_refused_doing();
    test_only_while_answering();
#ifndef _WIN32
    test_links(argv[1]);
#else
    (void)argv;
#endif
    test_other_session();
    test_no_stop_reason();
    test_message_id();
    test_session_id();
    test_only_reject_always();
    test_mode_switching_rules();
    return check_failures != 0;
}
