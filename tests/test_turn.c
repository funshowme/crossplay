/* Running AI turns end-to-end with mock_ai, covering ACP handshakes, permissions,
   cancellation, timeouts, custom commands, and failure reporting. */

#include "check.h"
#include "files.h"
#include "lang.h"
#include "turn.h"

#include <stdlib.h>

static char *mock_path;
static char *work;
static char *folder;

static char *path_of(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", folder, name);
    return path.data;
}

static bool exists(const char *name)
{
    Buffer text = {0};
    char *path = path_of(name);
    bool found = file_read(path, &text) != FILE_MISSING;
    buffer_free(&text);
    free(path);
    return found;
}

static void write_text(const char *name, const char *text)
{
    char *path = path_of(name);
    CHECK(file_write(path, text, strlen(text)));
    free(path);
}

static Buffer read_text(const char *name)
{
    Buffer text = {0};
    char *path = path_of(name);
    file_read(path, &text);
    buffer_text(&text, "");
    free(path);
    return text;
}

static bool contains(const char *name, const char *needle)
{
    Buffer text = read_text(name);
    bool found = strstr(text.data, needle) != NULL;
    buffer_free(&text);
    return found;
}

static void new_project(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", work, name);
    folder_create(path.data);
    free(folder);
    folder = folder_resolve(path.data);
    buffer_free(&path);
    char *data = path_of(".crossplay");
    folder_create(data);
    free(data);
    char *mock = path_of("mock");
    folder_create(mock);
    process_setenv("MOCK_FOLDER", mock);
    free(mock);
}

static Ai make_acp_ai(const char *acp_args)
{
    return (Ai){
        .id = "mock_acp",
        .name = "Mock ACP",
        .program = mock_path,
        .acp = acp_args
    };
}

static void run_to_end(Turn *turn, uint64_t cap_ms)
{
    uint64_t start = process_now_ms();
    while (turn->working && process_now_ms() - start < cap_ms) {
        if (!turn_poll(turn)) {
            process_sleep(10);
        }
    }
    CHECK(!turn->working);
}

static void wait_for_text(Turn *turn, uint64_t cap_ms)
{
    uint64_t start = process_now_ms();
    while (turn->working && turn->reply.text.size == 0 && process_now_ms() - start < cap_ms) {
        if (!turn_poll(turn)) {
            process_sleep(10);
        }
    }
    CHECK(turn->reply.text.size != 0);
}

static void test_normal_and_tools(void)
{
    new_project("normal");
    write_text("mock/acp-1.txt",
               "!thought hidden plan\n"
               "preliminary\n"
               "!read notes.txt\n"
               "!write out.txt\n"
               "!run echo hi\n"
               "!usage {\"inputTokens\":120,\"outputTokens\":45}\n"
               "final answer\n");
    Ai ai = make_acp_ai("--extra acp");
    Ask ask = {.prompt = "Please help", .can = CAN_RUN};
    Turn turn;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);

    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK(turn.reply.finished);
    CHECK_TEXT(buffer_string(&turn.reply.text), "final answer");
    CHECK(turn.reply.session == NULL);  /* agent advertised neither resume nor loadSession */
    CHECK(turn.reply.read.count == 1 && strcmp(turn.reply.read.items[0], "notes.txt") == 0);
    CHECK(turn.reply.changed.count == 1 && strcmp(turn.reply.changed.items[0], "out.txt") == 0);
    CHECK(turn.reply.ran.count == 1 && strcmp(turn.reply.ran.items[0], "echo hi") == 0);
    CHECK(turn.reply.tokens.known && turn.reply.tokens.input == 120
          && turn.reply.tokens.output == 45);
    CHECK(exists("out.txt"));
    CHECK(contains("mock/acp-1.args", "--extra\nacp\n"));
    CHECK(contains("mock/acp-1.input", "\"method\":\"initialize\""));
    CHECK(contains("mock/acp-1.input", "\"method\":\"session/prompt\""));
    CHECK(contains("mock/acp-1.input", "Please help"));
    turn_free(&turn);
}

static void test_large_prompt_write(void)
{
    new_project("large");
    write_text("mock/acp-1.txt", "got it\n");
    /* Exceeds the 64 KiB pipe buffer so turn_poll has to flush acp.out across calls. */
    Buffer big = {0};
    for (int i = 0; i < 4000; i++) {
        buffer_text(&big, "0123456789abcdef0123456789abcdef");
    }
    buffer_text(&big, "TAIL_MARKER");
    Ai ai = make_acp_ai("acp");
    Ask ask = {.prompt = big.data, .can = CAN_READ};
    Turn turn;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);

    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK(turn.reply.finished);
    CHECK_TEXT(buffer_string(&turn.reply.text), "got it");
    CHECK(contains("mock/acp-1.input", "TAIL_MARKER"));
    turn_free(&turn);
    buffer_free(&big);
}

static void test_custom_acp_and_plain(void)
{
    new_project("custom");
    write_text("mock/acp-1.txt", "from custom acp\n");
    Buffer cmd = {0};
    buffer_format(&cmd, "\"%s\" --acp", mock_path);
    Ai custom_acp = {.id = "custom_acp", .name = "Custom ACP", .program = NULL, .acp = ""};
    Ask ask = {.prompt = "hello", .command = cmd.data, .can = CAN_READ};
    Turn turn;
    turn_start(&turn, &custom_acp, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK(turn.reply.finished);
    CHECK_TEXT(buffer_string(&turn.reply.text), "from custom acp");
    turn_free(&turn);

    /* Empty command for custom ACP fails as missing, even when ai->acp is non-empty. */
    Ai custom_acp_flag = {.id = "custom_acp2", .name = "Custom ACP", .program = NULL,
                          .acp = "--acp"};
    Ask empty_ask = {.prompt = "hello", .command = "   ", .can = CAN_READ};
    turn_start(&turn, &custom_acp_flag, &empty_ask, folder, 5000);
    CHECK(!turn.working && turn.reply.failure == FAIL_MISSING);
    turn_free(&turn);

    /* Plain text custom AI (acp == NULL, event == NULL) keeps working unchanged. */
    write_text("mock/custom-1.txt", "plain reply\n");
    buffer_clear(&cmd);
    buffer_format(&cmd, "\"%s\"", mock_path);
    Ask plain_ask = {.prompt = "hi", .command = cmd.data, .can = CAN_READ};
    turn_start(&turn, ai_find("custom"), &plain_ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK(turn.reply.finished);
    CHECK_TEXT(buffer_string(&turn.reply.text), "plain reply");
    turn_free(&turn);
    buffer_free(&cmd);
}

static void test_linger_stopped_after_one_second(void)
{
    new_project("linger");
    write_text("mock/acp-1.txt", "done quickly\n!hang\n");
    Ai ai = make_acp_ai("acp");
    Ask ask = {.prompt = "say hi", .can = CAN_READ};
    uint64_t started = process_now_ms();
    Turn turn;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 6000);
    uint64_t elapsed = process_now_ms() - started;

    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK(turn.reply.finished);
    CHECK_TEXT(buffer_string(&turn.reply.text), "done quickly");
    CHECK(elapsed < 4000);
    turn_free(&turn);
}

static void test_permissions(void)
{
    new_project("perm");
    Ai ai = make_acp_ai("acp");

    /* CAN_RUN allows execute. */
    write_text("mock/acp-1.txt", "!ask execute echo ok\n");
    Ask ask = {.prompt = "run", .can = CAN_RUN};
    Turn turn;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&turn.reply.text), "ALLOWED:execute:echo ok");
    CHECK(turn.reply.ran.count == 1);
    CHECK(contains("mock/acp-1.input", "\"optionId\":\"allow_once\""));
    turn_free(&turn);

    /* CAN_EDIT allows edit inside project, denies outside and denies execute. */
    write_text("mock/acp-2.txt", "!ask edit inside.txt\n");
    ask.can = CAN_EDIT;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&turn.reply.text), "ALLOWED:edit:inside.txt");
    CHECK(exists("inside.txt"));
    turn_free(&turn);

    write_text("mock/acp-3.txt", "!ask edit ../escape.txt\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&turn.reply.text), "DENIED:edit:../escape.txt");
    CHECK(!exists("../escape.txt"));
    CHECK(contains("mock/acp-3.input", "\"optionId\":\"reject_once\""));
    turn_free(&turn);

    write_text("mock/acp-4.txt", "!ask execute rm -rf /\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&turn.reply.text), "DENIED:execute:rm -rf /");
    CHECK(turn.reply.ran.count == 0);
    turn_free(&turn);

    /* CAN_READ allows inside read, denies outside read and denies edit. */
    write_text("mock/acp-5.txt",
               "!ask read readme.md\n!ask read ../secret.txt\n!ask edit nope.txt\n");
    ask.can = CAN_READ;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&turn.reply.text),
               "ALLOWED:read:readme.md\nDENIED:read:../secret.txt\nDENIED:edit:nope.txt");
    CHECK(turn.reply.read.count == 1);
    CHECK(!exists("nope.txt"));
    turn_free(&turn);
}

static void test_cancel_and_timeout(void)
{
    new_project("cancel");
    Ai ai = make_acp_ai("acp");

    /* Graceful cancel via turn_stop: sends session/cancel and finishes without blocking. */
    write_text("mock/acp-1.txt", "working\n!wait_cancel\n");
    Ask ask = {.prompt = "slow", .can = CAN_READ};
    Turn turn;
    turn_start(&turn, &ai, &ask, folder, 10000);
    wait_for_text(&turn, 5000);

    uint64_t t0 = process_now_ms();
    turn_stop(&turn);
    CHECK(process_now_ms() - t0 < 500);
    while (turn.working && process_now_ms() - t0 < 5000) {
        uint64_t p0 = process_now_ms();
        bool got = turn_poll(&turn);
        CHECK(process_now_ms() - p0 < 500);
        if (!got) {
            process_sleep(10);
        }
    }
    CHECK(!turn.working);
    CHECK(turn.reply.failure == FAIL_STOPPED);
    CHECK(contains("mock/acp-1.input", "\"method\":\"session/cancel\""));
    turn_free(&turn);

    /* Unresponsive agent ignores session/cancel: killed after ~2s, turn_poll stays non-blocking. */
    write_text("mock/acp-2.txt", "stuck\n!ignore_cancel\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    wait_for_text(&turn, 5000);
    t0 = process_now_ms();
    turn_stop(&turn);
    while (turn.working && process_now_ms() - t0 < 6000) {
        uint64_t p0 = process_now_ms();
        bool got = turn_poll(&turn);
        CHECK(process_now_ms() - p0 < 500);
        if (!got) {
            process_sleep(10);
        }
    }
    uint64_t elapsed = process_now_ms() - t0;
    CHECK(!turn.working);
    CHECK(turn.reply.failure == FAIL_STOPPED);
    CHECK(elapsed < 5000);
    CHECK(contains("mock/acp-2.input", "\"method\":\"session/cancel\""));
    turn_free(&turn);

    /* Timeout sends session/cancel and fails with FAIL_TIMEOUT. */
    write_text("mock/acp-3.txt", "waiting\n!wait_cancel\n");
    turn_start(&turn, &ai, &ask, folder, 400);
    run_to_end(&turn, 5000);
    CHECK(turn.reply.failure == FAIL_TIMEOUT);
    CHECK(contains("mock/acp-3.input", "\"method\":\"session/cancel\""));
    turn_free(&turn);
}

static void test_resume_and_load(void)
{
    new_project("session");
    Ai ai = make_acp_ai("acp");

    /* session/resume */
    write_text("mock/acp-1.txt", "!resume\nfirst\n");
    write_text("mock/acp-2.txt", "!resume\nsecond\n");
    Ask ask = {.prompt = "turn 1", .can = CAN_READ};
    Turn turn;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(turn.reply.session, "acp-session-1");
    char *saved = copy_text(turn.reply.session);
    turn_free(&turn);

    ask.prompt = "turn 2";
    ask.session = saved;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&turn.reply.text), "second");
    CHECK_TEXT(turn.reply.session, saved);
    CHECK(contains("mock/acp-2.input", "\"method\":\"session/resume\""));
    turn_free(&turn);

    /* session/load ignores replayed history */
    write_text("mock/acp-3.txt", "!load\n!replay old replayed text\nfresh reply\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK_TEXT(buffer_string(&turn.reply.text), "fresh reply");
    CHECK(contains("mock/acp-3.input", "\"method\":\"session/load\""));
    turn_free(&turn);

    /* Resume failure reports failure so room can retry with full context. */
    write_text("mock/acp-4.txt", "!resume\n!fail_resume\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_OTHER);
    turn_free(&turn);
    free(saved);
}

static void test_modes_models_and_login(void)
{
    new_project("options");
    Ai ai = make_acp_ai("acp");

    /* Legacy modes: CAN_READ switches to plan. */
    write_text("mock/acp-1.txt", "!modes\nok\n");
    Ask ask = {.prompt = "look", .can = CAN_READ};
    Turn turn;
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK(contains("mock/acp-1.input", "\"method\":\"session/set_mode\""));
    CHECK(contains("mock/acp-1.input", "\"modeId\":\"plan\""));
    turn_free(&turn);

    /* configOptions: CAN_READ mode + model + thought_level effort. */
    write_text("mock/acp-2.txt", "!config\nok\n");
    Ask rich = {.prompt = "think", .can = CAN_READ, .model = "smart", .effort = "high"};
    turn_start(&turn, &ai, &rich, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_NONE);
    CHECK(contains("mock/acp-2.input", "\"configId\":\"mode\",\"value\":\"read-only\""));
    CHECK(contains("mock/acp-2.input", "\"configId\":\"model\",\"value\":\"smart\""));
    CHECK(contains("mock/acp-2.input", "\"configId\":\"thought\",\"value\":\"high\""));
    turn_free(&turn);

    /* Unknown model fails with FAIL_MODEL. */
    write_text("mock/acp-3.txt", "!config\nok\n");
    Ask bad_model = {.prompt = "hi", .can = CAN_READ, .model = "missing-model"};
    turn_start(&turn, &ai, &bad_model, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_MODEL);
    turn_free(&turn);

    /* Not logged in (-32000) fails with FAIL_LOGIN. */
    write_text("mock/acp-4.txt", "!auth_required\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_LOGIN);
    CHECK(turn.reply.error.size != 0);
    turn_free(&turn);
}

static void test_failures(void)
{
    new_project("fail");
    lang_english = true;
    Ai ai = make_acp_ai("acp");
    Ask ask = {.prompt = "hi", .can = CAN_READ};
    Turn turn;

    /* Crash in the middle of an answer. */
    write_text("mock/acp-1.txt", "half way\n!exit 1\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_OTHER);
    CHECK(!turn.reply.finished);
    CHECK(strstr(buffer_string(&turn.reply.error), "middle of the answer") != NULL);
    turn_free(&turn);

    /* Never answers initialize -> stops at init_limit as FAIL_OTHER, not FAIL_TIMEOUT. */
    write_text("mock/acp-2.txt", "!no_init\n");
    uint64_t t0 = process_now_ms();
    turn_start(&turn, &ai, &ask, folder, 10000);
    CHECK(turn.init_limit == 60000);
    turn.init_limit = 300;
    run_to_end(&turn, 5000);
    CHECK(process_now_ms() - t0 < 3000);
    CHECK(turn.reply.failure == FAIL_OTHER);
    CHECK(strstr(buffer_string(&turn.reply.error), "initialize") != NULL);
    turn_free(&turn);

    /* Only prints broken JSON -> clear explanation. */
    write_text("mock/acp-3.txt", "!garbage\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_OTHER);
    CHECK(strstr(buffer_string(&turn.reply.error), "invalid JSON") != NULL);
    turn_free(&turn);

    /* Unsupported protocol version -> clear explanation. */
    write_text("mock/acp-4.txt", "!bad_version\n");
    turn_start(&turn, &ai, &ask, folder, 10000);
    run_to_end(&turn, 10000);
    CHECK(turn.reply.failure == FAIL_OTHER);
    CHECK(strstr(buffer_string(&turn.reply.error), "version 2") != NULL);
    turn_free(&turn);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "Usage: %s MOCK-PROGRAM WORK-FOLDER\n", argv[0]);
        return 2;
    }
    mock_path = argv[1];
    folder_create(argv[2]);
    work = folder_resolve(argv[2]);
    CHECK(work != NULL);

    test_normal_and_tools();
    test_large_prompt_write();
    test_custom_acp_and_plain();
    test_linger_stopped_after_one_second();
    test_permissions();
    test_cancel_and_timeout();
    test_resume_and_load();
    test_modes_models_and_login();
    test_failures();

    free(folder);
    free(work);
    return check_failures != 0;
}
