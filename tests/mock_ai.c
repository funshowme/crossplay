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
        print_event(change
            ? "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":$,"
              "\"name\":\"Write\",\"input\":{\"file_path\":$}}]},\"parent_tool_use_id\":null}"
            : "{\"type\":\"assistant\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":$,"
              "\"name\":\"Bash\",\"input\":{\"command\":$}}]},\"parent_tool_use_id\":null}",
            id, target);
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

static void save_call(const char *folder, int number, int argc, char **argv)
{
    Buffer path = {0};
    Buffer text = {0};
    buffer_format(&path, "%s/%s-%d.args", folder, ai, number);
    for (int i = 1; i < argc; i++) {
        buffer_format(&text, "%s\n", argv[i]);
    }
    file_write(path.data, buffer_string(&text), text.size);
    buffer_clear(&text);
    if (is("grok")) {
        file_read(argv[argc - 1], &text);   /* after --prompt-file */
    }
    char bytes[4096];
    size_t count;
    while ((count = fread(bytes, 1, sizeof(bytes), stdin)) != 0) {
        buffer_add(&text, bytes, count);
    }
    buffer_clear(&path);
    buffer_format(&path, "%s/%s-%d.input", folder, ai, number);
    file_write(path.data, buffer_string(&text), text.size);
    buffer_free(&path);
    buffer_free(&text);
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
    ai = has_argument(argc, argv, "exec") ? "codex"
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
    save_call(folder, number, argc, argv);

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
    start();
    int result = play(script.data);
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
