/* The command line for every AI and what is understood from its output.
   The files in tests/events were recorded from the real programs and then shortened. */

#include "ai.h"
#include "check.h"
#include "files.h"
#include "lang.h"
#include "text.h"

#include <stdlib.h>

/* The arguments after the program name, with a space between them. */
static void check_command(const char *ai, Ask ask, const char *expected, const char *input)
{
    Launch launch;
    Buffer line = {0};
    launch_ask(&launch, ai_find(ai), &ask);
    for (size_t i = 1; i < launch.count; i++) {
        buffer_format(&line, "%s%s", i == 1 ? "" : " ", launch.args[i]);
    }
    CHECK_TEXT(buffer_string(&line), expected);
    CHECK_TEXT(buffer_string(&launch.input), input);
    buffer_free(&line);
    launch_free(&launch);
}

static void test_commands(void)
{
    Ask first = {.prompt = "嗨", .can = CAN_READ};
    Ask more = {.prompt = "嗨", .session = "s1", .model = "m1", .effort = "high", .can = CAN_EDIT};
    check_command("claude", first, "-p --output-format stream-json --verbose --strict-mcp-config "
                  "--disable-slash-commands --permission-prompts none --tools Read,Glob,Grep", "嗨");
    check_command("claude", more, "-p --output-format stream-json --verbose --strict-mcp-config "
                  "--disable-slash-commands --permission-prompts none "
                  "--tools Read,Glob,Grep,Edit,Write --permission-mode acceptEdits "
                  "--model m1 --effort high --resume s1", "嗨");
    check_command("codex", first, "--ask-for-approval never exec --json --skip-git-repo-check "
                  "-c sandbox_mode=\"read-only\" -c windows.sandbox=\"unelevated\" "
                  "--ignore-user-config -c features.plugins=false -c features.apps=false -", "嗨");
    check_command("codex", more, "--ask-for-approval never exec resume --json --skip-git-repo-check "
                  "-c sandbox_mode=\"workspace-write\" -c windows.sandbox=\"unelevated\" "
                  "--ignore-user-config -c features.plugins=false -c features.apps=false "
                  "-c model_reasoning_effort=\"high\" -m m1 s1 -", "嗨");
    check_command("agy", first, "--input-format stream-json --output-format stream-json --settings "
                  "{\"permissions\":{\"deny\":[\"mcp(*)\",\"execute_url(*)\",\"command(*)\","
                  "\"write_file(*)\"]}}",
                  "{\"event\":\"user\",\"message\":{\"content\":\"嗨\"}}\n");
    check_command("agy", more, "--input-format stream-json --output-format stream-json --settings "
                  "{\"permissions\":{\"deny\":[\"mcp(*)\",\"execute_url(*)\",\"command(*)\"]}} "
                  "--mode accept-edits "
                  "--model m1 --effort high --conversation s1",
                  "{\"event\":\"user\",\"message\":{\"content\":\"嗨\"}}\n");
    check_command("opencode", more, "run --standalone --format json --auto --model m1 --session s1",
                  "嗨");
    check_command("grok", first, "--output-format streaming-messages-json --no-auto-update "
                  "--deny MCPTool(*) --tools read_file,grep,list_dir --prompt-file", "嗨");
    check_command("grok", more, "--output-format streaming-messages-json --no-auto-update "
                  "--deny MCPTool(*) --permission-mode acceptEdits --disallowed-tools run_terminal_cmd "
                  "--model m1 --effort high --resume s1 --prompt-file", "嗨");
    first.command = "\"C:\\my tools\\ask.exe\" --model  small \"a b\"";
    check_command("custom", first, "--model small a b", "嗨");
}

/* A quick way to give an AI some events and look at the result. */
static Reply read_events(const char *ai, const char *text)
{
    Reply reply = {.folder = "C:\\work\\demo"};
    char *copy = copy_text(text);
    for (char *line = copy; *line != '\0';) {
        char *end = line + strcspn(line, "\n");
        bool more = *end == '\n';
        *end = '\0';
        Json event = json_parse(line);
        CHECK(event.begin != NULL);
        ai_find(ai)->event(&reply, event);
        line = end + more;
    }
    free(copy);
    return reply;
}

static Reply read_recording(const char *folder, const char *ai)
{
    Buffer path = {0};
    Buffer text = {0};
    buffer_format(&path, "%s/%s.jsonl", folder, ai);
    CHECK(file_read(path.data, &text) == FILE_OK);
    Reply reply = read_events(ai, buffer_string(&text));
    buffer_free(&path);
    buffer_free(&text);
    return reply;
}

static void check_reply(Reply *reply, const char *session, const char *text,
                        const char *changed, const char *ran)
{
    CHECK(reply->finished && reply->failure == FAIL_NONE);
    CHECK_TEXT(reply->session, session);
    CHECK_TEXT(buffer_string(&reply->text), text);
    CHECK_TEXT(reply->changed.count == 0 ? "" : reply->changed.items[0], changed);
    CHECK(reply->changed.count <= 1);
    Buffer all = {0};
    for (size_t i = 0; i < reply->ran.count; i++) {
        buffer_format(&all, "%s%s", i == 0 ? "" : " | ", reply->ran.items[i]);
    }
    CHECK_TEXT(buffer_string(&all), ran);
    buffer_free(&all);
    reply_free(reply);
}

/* Counts come from separate short chats. The first OpenCode step has made-up counts. */
static void test_recordings(const char *folder)
{
    Reply reply = read_recording(folder, "claude");
    CHECK(reply.tokens.known && reply.tokens.input == 4479 && reply.tokens.output == 4);
    check_reply(&reply, "session-1",
                "I created clauto.txt containing \"ok\" in the working folder, and "
                "`python --version` ran successfully and printed Python 3.12.2, so nothing was "
                "blocked.", "clauto.txt", "python --version");
    reply = read_recording(folder, "codex");
    CHECK(reply.tokens.known && reply.tokens.input == 11252 && reply.tokens.output == 5);
    check_reply(&reply, "thread-1", "I read notes.txt, created made.txt containing `ok`, and "
                "remembered “pineapple.”", "", "Get-Content -LiteralPath notes.txt | "
                "Set-Content -LiteralPath made.txt -Value 'ok' -NoNewline");
    /* The deny rules stopped the command, and the link to a local file became a plain name. */
    reply = read_recording(folder, "agy");
    CHECK(reply.tokens.known && reply.tokens.input == 11657 && reply.tokens.output == 33);
    check_reply(&reply, "conversation-1", "creating agyed.txt worked, but running "
                "`python --version` was blocked by a permission deny rule.", "agyed.txt",
                "python --version（沒有成功）");
    reply = read_recording(folder, "opencode");
    CHECK(reply.tokens.known && reply.tokens.input == 8320 && reply.tokens.output == 35);
    check_reply(&reply, "ses_1", "我成功建立了 `ocauto.txt`（內容為 ok），也成功執行 "
                "`python --version`（顯示 Python 3.12.2），沒有任何步驟被阻擋。", "ocauto.txt",
                "python --version");
}

static void check_no_tokens(const char *ai, const char *events)
{
    Reply reply = read_events(ai, events);
    CHECK(reply.finished && !reply.tokens.known);
    reply_free(&reply);
}

static void test_tokens(void)
{
    Reply reply = read_events("grok",
        "{\"type\":\"result\",\"subtype\":\"success\",\"usage\":"
        "{\"input_tokens\":2,\"output_tokens\":0}}");
    CHECK(reply.tokens.known && reply.tokens.input == 2 && reply.tokens.output == 0);
    reply_free(&reply);

    /* Use the total even when input alone would give a different answer. */
    reply = read_events("agy",
        "{\"event\":\"result\",\"result\":{\"status\":\"SUCCESS\",\"usage\":"
        "{\"input_tokens\":7,\"output_tokens\":6,\"total_tokens\":23,\"thinking_tokens\":5}}}");
    CHECK(reply.tokens.known && reply.tokens.input == 17 && reply.tokens.output == 6);
    reply_free(&reply);
    reply = read_events("agy",
        "{\"event\":\"result\",\"result\":{\"status\":\"SUCCESS\",\"usage\":"
        "{\"input_tokens\":7,\"output_tokens\":6,\"cache_read_tokens\":4}}}");
    CHECK(reply.tokens.known && reply.tokens.input == 7 && reply.tokens.output == 6);
    reply_free(&reply);

    check_no_tokens("codex", "{\"type\":\"turn.completed\"}");
    check_no_tokens("codex", "{\"type\":\"turn.completed\",\"usage\":{\"input_tokens\":1}}");
    check_no_tokens("codex", "{\"type\":\"turn.completed\",\"usage\":"
                    "{\"input_tokens\":0,\"output_tokens\":\"2\"}}");
    check_no_tokens("agy", "{\"event\":\"result\",\"result\":{\"status\":\"SUCCESS\",\"usage\":"
                    "{\"input_tokens\":2,\"output_tokens\":3,\"total_tokens\":1}}}");
    check_no_tokens("agy", "{\"event\":\"result\",\"result\":{\"status\":\"SUCCESS\",\"usage\":"
                    "{\"input_tokens\":2,\"output_tokens\":3,\"total_tokens\":null}}}");
    check_no_tokens("claude", "{\"type\":\"result\",\"subtype\":\"success\",\"usage\":"
                    "{\"cache_read_input_tokens\":4,\"output_tokens\":3}}");
    check_no_tokens("claude", "{\"type\":\"result\",\"subtype\":\"success\",\"usage\":"
                    "{\"input_tokens\":3,\"output_tokens\":0,\"cache_read_input_tokens\":-1}}");
    check_no_tokens("claude", "{\"type\":\"result\",\"subtype\":\"success\",\"usage\":"
                    "{\"input_tokens\":18446744073709551615,\"output_tokens\":1,"
                    "\"cache_creation_input_tokens\":1}}");

    /* One missing step makes the total unknown, even when the next one has counts. */
    check_no_tokens("opencode",
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"tool-calls\"}}\n"
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"stop\","
        "\"tokens\":{\"input\":7,\"output\":5}}}");
    check_no_tokens("opencode",
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"tool-calls\","
        "\"tokens\":{\"input\":7,\"output\":5}}}\n"
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"stop\",\"tokens\":{\"input\":0}}}");
    check_no_tokens("opencode",
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"stop\",\"tokens\":"
        "{\"input\":0,\"output\":18446744073709551615,\"reasoning\":1}}}");
    check_no_tokens("opencode",
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"tool-calls\",\"tokens\":"
        "{\"input\":18446744073709551615,\"output\":0}}}\n"
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"stop\","
        "\"tokens\":{\"input\":1,\"output\":1}}}");
}

static void test_details(void)
{
    /* What is shown while the AI works. */
    Reply reply = read_events("claude",
        "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"1\","
        "\"name\":\"Read\",\"input\":{\"file_path\":\"C:\\\\work\\\\demo\\\\src\\\\a.c\"}}]}}");
#ifdef _WIN32
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 src/a.c");
#else
    CHECK_TEXT(buffer_string(&reply.status), "正在讀取 src\\a.c");
#endif
    CHECK(!reply.finished);
    reply_free(&reply);

    /* A failed edit did not change the file. */
    reply = read_events("claude",
        "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"1\","
        "\"name\":\"Edit\",\"input\":{\"file_path\":\"a.c\"}}]}}\n"
        "{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"tool_result\","
        "\"tool_use_id\":\"1\",\"is_error\":true}]}}");
    CHECK(reply.changed.count == 0);
    reply_free(&reply);

    /* Codex puts a command with special characters between quotes: C:\a.exe "$x" */
    reply = read_events("codex",
        "{\"type\":\"item.completed\",\"item\":{\"type\":\"command_execution\",\"command\":"
        "\"\\\"C:\\\\\\\\powershell.exe\\\" -Command "
        "\\\"C:\\\\\\\\a.exe \\\\\\\"\\\\$x\\\\\\\"\\\"\",\"exit_code\":0}}\n"
        "{\"type\":\"item.completed\",\"item\":{\"type\":\"command_execution\",\"command\":"
        "\"bash -lc 'grep \\\\. a.c'\",\"exit_code\":0}}");
    CHECK(reply.ran.count == 2);
    CHECK_TEXT(reply.ran.items[0], "C:\\a.exe \"$x\"");
    CHECK_TEXT(reply.ran.items[1], "grep \\. a.c");
    reply_free(&reply);

    /* An id that looks like an option is never used. */
    reply = read_events("codex", "{\"type\":\"thread.started\",\"thread_id\":\"--bad\"}");
    CHECK(reply.session == NULL);
    reply_free(&reply);

    /* Words before a tool call are a remark. The answer comes after it. */
    reply = read_events("opencode",
        "{\"type\":\"step_start\",\"sessionID\":\"s\"}\n"
        "{\"type\":\"text\",\"part\":{\"text\":\"先看看\"}}\n"
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"tool-calls\"}}\n"
        "{\"type\":\"step_start\"}\n"
        "{\"type\":\"text\",\"part\":{\"text\":\"第一段\"}}\n"
        "{\"type\":\"text\",\"part\":{\"text\":\"\\u001b[31m第二段\\u001b[0m [a.c](file:///a.c)\\u202e\"}}\n"
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"stop\"}}");
    CHECK_TEXT(buffer_string(&reply.text), "第一段\n第二段 a.c");
    reply_free(&reply);

    /* Text without a preceding step_start is still cleaned and has no leading blank line. */
    reply = read_events("opencode",
        "{\"type\":\"text\",\"part\":{\"text\":\"  \\u001b[31m直接回答\\u001b[0m  \"}}\n"
        "{\"type\":\"step_finish\",\"part\":{\"reason\":\"stop\"}}");
    CHECK_TEXT(buffer_string(&reply.text), "直接回答");
    reply_free(&reply);

    /* Unknown tool names are cleaned before they are shown as the status. */
    reply = read_events("claude",
        "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"1\","
        "\"name\":\"\\u001b[31mmagic\\u001b[0m\\u202e\",\"input\":{}}]}}");
    CHECK_TEXT(buffer_string(&reply.status), "正在使用工具 magic");
    reply_free(&reply);

    /* Read files are collected on completion without duplicates and without clobbering status. */
    reply = read_events("claude",
        "{\"type\":\"assistant\",\"message\":{\"content\":["
        "{\"type\":\"tool_use\",\"id\":\"r1\",\"name\":\"Read\",\"input\":{\"file_path\":\"C:\\\\work\\\\demo\\\\a.c\"}},"
        "{\"type\":\"tool_use\",\"id\":\"r2\",\"name\":\"Read\",\"input\":{\"file_path\":\"C:\\\\work\\\\demo\\\\a.c\"}},"
        "{\"type\":\"tool_use\",\"id\":\"r3\",\"name\":\"Read\",\"input\":{\"file_path\":\"C:\\\\work\\\\demo\\\\missing.c\"}},"
        "{\"type\":\"tool_use\",\"id\":\"g1\",\"name\":\"Grep\",\"input\":{\"pattern\":\"main\"}},"
        "{\"type\":\"tool_use\",\"id\":\"e1\",\"name\":\"Edit\",\"input\":{\"file_path\":\"C:\\\\work\\\\demo\\\\b.c\"}}]}}\n"
        "{\"type\":\"user\",\"message\":{\"content\":["
        "{\"type\":\"tool_result\",\"tool_use_id\":\"r1\",\"is_error\":false},"
        "{\"type\":\"tool_result\",\"tool_use_id\":\"r2\",\"is_error\":false},"
        "{\"type\":\"tool_result\",\"tool_use_id\":\"r3\",\"is_error\":true},"
        "{\"type\":\"tool_result\",\"tool_use_id\":\"g1\",\"is_error\":false}]}}");
    CHECK(reply.read.count == 1);
    CHECK_TEXT(reply.read.items[0], "a.c");
    CHECK_TEXT(buffer_string(&reply.status), "正在修改 b.c");
    reply_free(&reply);

    /* Antigravity, OpenCode and Grok read events are collected too, while list_dir is not. */
    reply = read_events("agy",
        "{\"event\":\"step_update\",\"step_update\":{\"step_type\":\"tool\",\"state\":\"ACTIVE\","
        "\"tool_name\":\"read_file\",\"tool_info\":{\"parameters\":{\"Path\":\"C:\\\\work\\\\demo\\\\x.c\"}}}}\n"
        "{\"event\":\"step_update\",\"step_update\":{\"step_type\":\"tool\",\"state\":\"DONE\","
        "\"tool_name\":\"read_file\",\"tool_info\":{\"parameters\":{\"Path\":\"C:\\\\work\\\\demo\\\\x.c\"}}}}\n"
        "{\"event\":\"step_update\",\"step_update\":{\"step_type\":\"tool\",\"state\":\"DONE\","
        "\"tool_name\":\"view_file\",\"tool_info\":{\"parameters\":{\"AbsolutePath\":\"C:\\\\work\\\\demo\\\\y.c\"}}}}\n"
        "{\"event\":\"step_update\",\"step_update\":{\"step_type\":\"tool\",\"state\":\"DONE\","
        "\"tool_name\":\"list_dir\",\"tool_info\":{\"parameters\":{\"DirectoryPath\":\"C:\\\\work\\\\demo\"}}}}");
    CHECK(reply.read.count == 2);
    CHECK_TEXT(reply.read.items[0], "x.c");
    CHECK_TEXT(reply.read.items[1], "y.c");
    reply_free(&reply);

    reply = read_events("opencode",
        "{\"type\":\"tool_use\",\"part\":{\"tool\":\"read\",\"state\":{\"status\":\"completed\","
        "\"input\":{\"filePath\":\"C:\\\\work\\\\demo\\\\oc.c\"}}}}");
    CHECK(reply.read.count == 1);
    CHECK_TEXT(reply.read.items[0], "oc.c");
    reply_free(&reply);

    reply = read_events("grok",
        "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"1\","
        "\"name\":\"read_file\",\"input\":{\"path\":\"C:\\\\work\\\\demo\\\\gr.c\"}}]}}\n"
        "{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"tool_result\","
        "\"tool_use_id\":\"1\",\"is_error\":false}]}}");
    CHECK(reply.read.count == 1);
    CHECK_TEXT(reply.read.items[0], "gr.c");
    reply_free(&reply);
}

static void check_failure(const char *ai, const char *events, Failure failure, const char *error)
{
    Reply reply = read_events(ai, events);
    CHECK(!reply.finished);
    CHECK(reply.failure == failure);
    CHECK_TEXT(buffer_string(&reply.error), error);
    reply_free(&reply);
}

static void test_failures(void)
{
    check_failure("claude", "{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":true,"
                  "\"result\":\"Invalid API key · Please run /login\"}", FAIL_LOGIN,
                  "Invalid API key · Please run /login");
    check_failure("claude", "{\"type\":\"result\",\"subtype\":\"success\",\"is_error\":true,"
                  "\"result\":\"You've hit your limit · resets 3am\"}", FAIL_QUOTA,
                  "You've hit your limit · resets 3am");
    check_failure("codex", "{\"type\":\"error\",\"message\":\"Reconnecting... 1/5\"}\n"
                  "{\"type\":\"turn.failed\",\"error\":{\"message\":\"{\\\"error\\\":{\\\"message\\\":"
                  "\\\"The 'x' model is not supported when using Codex with a ChatGPT account.\\\"}}\"}}",
                  FAIL_MODEL, "The 'x' model is not supported when using Codex with a ChatGPT "
                  "account.");
    check_failure("agy", "{\"event\":\"result\",\"result\":{\"status\":\"ERROR\",\"error\":"
                  "{\"message\":\"RESOURCE_EXHAUSTED: try later\"}}}", FAIL_QUOTA,
                  "RESOURCE_EXHAUSTED: try later");
    check_failure("opencode", "{\"type\":\"error\",\"error\":{\"name\":\"APIError\",\"data\":"
                  "{\"message\":\"status 401\"}}}", FAIL_LOGIN, "status 401");
    check_failure("grok", "{\"type\":\"error\",\"message\":\"Not signed in.\"}", FAIL_LOGIN,
                  "Not signed in.");
    check_failure("codex", "{\"type\":\"turn.failed\",\"error\":{\"message\":\"took 14290 ms\"}}",
                  FAIL_OTHER, "took 14290 ms");
}

/* The list has each AI once, good names and login text, and the ACP rows. */
static void test_list(void)
{
    static const char *const first[] = {"claude", "codex", "agy", "opencode", "grok"};
    size_t acp_count = 0;
    CHECK(AI_COUNT == 40);
    for (size_t i = 0; i < 5; i++) {
        CHECK_TEXT(ais[i].id, first[i]);
    }
    CHECK_TEXT(ais[AI_COUNT - 2].id, "acp");
    CHECK_TEXT(ais[AI_COUNT - 1].id, "custom");

    for (size_t i = 0; i < AI_COUNT; i++) {
        const Ai *ai = &ais[i];
        CHECK(ai->id != NULL && ai->id[0] != '\0');
        if (ai->id == NULL) {
            continue;
        }
        size_t length = strlen(ai->id) + 1;
        CHECK(ai_find(ai->id) == ai);
        for (const char *p = ai->id; *p != '\0'; p++) {
            CHECK((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-');
        }
        for (size_t j = 0; j < AI_COUNT; j++) {
            if (j == i) {
                continue;
            }
            CHECK(!text_same(ai->id, ais[j].id, length));
            CHECK(ais[j].name != NULL && !text_same(ai->id, ais[j].name, length));
        }
        if (ai->acp == NULL) {
            continue;
        }
        acp_count++;
        if (ai->program != NULL) {
            CHECK(ai->prepare == NULL && ai->event == NULL);
        }
        CHECK(ai->name != NULL && ai->name[0] != '\0');
        CHECK(ai->login[0] != NULL && ai->login[0][0] != '\0');
        CHECK(ai->login[1] != NULL && ai->login[1][0] != '\0');
        if (ai->login[1] == NULL) {
            continue;
        }
        for (const char *p = ai->login[1]; *p != '\0';) {
            Glyph glyph = text_glyph(p);
            CHECK(glyph.code < 0x3000);
            p += glyph.bytes;
        }
    }
    CHECK(acp_count >= 30);
}

/* The last command in the list is the one that people see. */
static void test_newest_command(void)
{
    Reply reply = {0};
    reply_ran(&reply, "make test", TOOL_FAILED);
    reply_ran(&reply, "cat a.c", TOOL_DONE);
    reply_ran(&reply, "make test", TOOL_STARTED);
    CHECK(reply.ran.count == 2 && strcmp(reply.ran.items[1], "cat a.c") == 0);
    reply_ran(&reply, "make test", TOOL_FAILED);
    CHECK(reply.ran.count == 2);
    CHECK_TEXT(reply.ran.items[0], "cat a.c");
    CHECK_TEXT(reply.ran.items[1], "make test（沒有成功）");
    reply_ran(&reply, "make test", TOOL_DONE);
    reply_ran(&reply, "make test", TOOL_FAILED);
    CHECK(reply.ran.count == 3 && ran_failed(reply.ran.items[2]) != 0);
    CHECK_TEXT(reply.ran.items[1], "make test");
    CHECK(ran_failed(reply.ran.items[1]) == 0);

    /* There is room for 100 of them. The oldest ones have to go. */
    for (int i = 0; i < 150; i++) {
        Buffer command = {0};
        buffer_format(&command, "echo %d", i);
        reply_ran(&reply, command.data, i == 149 ? TOOL_FAILED : TOOL_DONE);
        buffer_free(&command);
    }
    CHECK(reply.ran.count == 100);
    CHECK_TEXT(reply.ran.items[0], "echo 50");
    CHECK_TEXT(reply.ran.items[99], "echo 149（沒有成功）");
    reply_free(&reply);
}

/* A failure without a name must not leave a success as the last command. */
static void test_unnamed_command(void)
{
    Reply reply = {0};
    reply_ran(&reply, "pwd", TOOL_DONE);
    reply_ran(&reply, "", TOOL_STARTED);
    reply_ran(&reply, "", TOOL_DONE);
    CHECK(reply.ran.count == 1 && strcmp(reply.ran.items[0], "pwd") == 0);
    reply_ran(&reply, "", TOOL_FAILED);
    CHECK(reply.ran.count == 2
          && strcmp(reply.ran.items[1], "（沒有名稱的指令）（沒有成功）") == 0);
    lang_english = true;
    reply_ran(&reply, " \t ", TOOL_FAILED);
    lang_english = false;
    CHECK(reply.ran.count == 3
          && strcmp(reply.ran.items[2], "(unnamed command) (failed)") == 0);
    reply_free(&reply);
}

#define CLAUDE_STARTS(id, command) "{\"type\":\"assistant\",\"message\":{\"content\":[{" \
    "\"type\":\"tool_use\",\"id\":\"" id "\",\"name\":\"Bash\"," \
    "\"input\":{\"command\":\"" command "\"}}]}}\n"
#define CLAUDE_ENDS(id) "{\"type\":\"user\",\"message\":{\"content\":[{" \
    "\"type\":\"tool_result\",\"tool_use_id\":\"" id "\",\"is_error\":false}]}}\n"
#define CODEX(event) "{\"type\":\"item." event "\",\"item\":{\"id\":\"1\"," \
    "\"type\":\"command_execution\",\"command\":\"make\",\"exit_code\":0}}\n"
#define AGY(state) "{\"event\":\"step_update\",\"step_update\":{\"step_type\":\"tool\"," \
    "\"state\":\"" state "\",\"tool_name\":\"edit_file\"," \
    "\"tool_info\":{\"parameters\":{\"Path\":\"a.c\"}}}}\n"

static void check_status(const char *ai, const char *events, const char *status, size_t ran,
                         size_t changed)
{
    Reply reply = read_events(ai, events);
    CHECK_TEXT(buffer_string(&reply.status), status);
    CHECK(reply.ran.count == ran && reply.changed.count == changed);
    reply_free(&reply);
}

/* The chat room must not say that something is running and that it is done. */
static void test_status_ends(void)
{
    for (int state = TOOL_STARTED; state <= TOOL_FAILED; state++) {
        Reply command = {0};
        reply_ran(&command, "make", (ToolState)state);
        CHECK(command.acted && command.command_started);
        reply_free(&command);
        command.no_commands = true;
        reply_ran(&command, "make", (ToolState)state);
        CHECK(!command.command_started);
        reply_free(&command);
    }
    check_status("claude", CLAUDE_STARTS("1", "make"), "正在執行 make", 0, 0);
    check_status("claude", CLAUDE_STARTS("1", "make") CLAUDE_ENDS("1"), "", 1, 0);
    /* The other one still runs, no matter which one finishes first. */
    check_status("claude", CLAUDE_STARTS("1", "make") CLAUDE_STARTS("2", "ctest") CLAUDE_ENDS("1"),
                 "正在執行 ctest", 1, 0);
    check_status("claude", CLAUDE_STARTS("1", "make") CLAUDE_STARTS("2", "ctest") CLAUDE_ENDS("2"),
                 "正在執行 make", 1, 0);
    check_status("claude", CLAUDE_STARTS("1", "make") CLAUDE_STARTS("2", "ctest")
                 CLAUDE_ENDS("2") CLAUDE_ENDS("1"), "", 2, 0);
    /* Two identical commands keep the status until both have ended. */
    check_status("claude", CLAUDE_STARTS("1", "make") CLAUDE_STARTS("2", "make") CLAUDE_ENDS("1"),
                 "正在執行 make", 1, 0);
    check_status("claude", CLAUDE_STARTS("1", "make") CLAUDE_STARTS("2", "make")
                 CLAUDE_ENDS("1") CLAUDE_ENDS("2"), "", 1, 0);
    check_status("codex", CODEX("started"), "正在執行 make", 0, 0);
    check_status("codex", CODEX("started") CODEX("completed"), "", 1, 0);
    check_status("agy", AGY("ACTIVE"), "正在修改 a.c", 0, 0);
    check_status("agy", AGY("ACTIVE") AGY("DONE"), "", 0, 1);

    /* A remark is shown temporarily and never pushed into doing. */
    Reply reply = read_events("claude",
        "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\","
        "\"text\":\"先看一下\"}]}}\n");
    CHECK_TEXT(buffer_string(&reply.status), "先看一下");
    CHECK(reply.doing.count == 0);
    reply_free(&reply);

    check_status("claude",
        "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"text\","
        "\"text\":\"先看一下\"}]}}\n"
        CLAUDE_STARTS("1", "make") CLAUDE_ENDS("1"), "", 1, 0);

    /* Starting with an empty target is ignored so OpenCode pending({}) -> completed(cmd) clears. */
    check_status("opencode",
        "{\"type\":\"tool_use\",\"part\":{\"tool\":\"bash\","
        "\"state\":{\"status\":\"pending\",\"input\":{}}}}\n", "", 0, 0);
    check_status("opencode",
        "{\"type\":\"tool_use\",\"part\":{\"tool\":\"bash\","
        "\"state\":{\"status\":\"pending\",\"input\":{}}}}\n"
        "{\"type\":\"tool_use\",\"part\":{\"tool\":\"bash\","
        "\"state\":{\"status\":\"completed\",\"input\":{\"command\":\"ls\"}}}}\n", "", 1, 0);

    /* reply_free clears doing so nothing leaks into a later turn or backup. */
    reply = read_events("claude", CLAUDE_STARTS("1", "make"));
    CHECK(reply.doing.count == 1);
    reply_free(&reply);
    CHECK(reply.doing.count == 0 && reply.status.size == 0);
}

int main(int argc, char **argv)
{
    test_list();
    test_commands();
    test_recordings(argc > 1 ? argv[1] : "tests/events");
    test_tokens();
    test_details();
    test_newest_command();
    test_unnamed_command();
    test_status_ends();
    test_failures();
    return check_failures != 0;
}
