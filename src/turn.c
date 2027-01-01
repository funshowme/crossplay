#include "turn.h"
#include "files.h"
#include "lang.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

enum {
    MAX_LINE = 32 * 1024 * 1024,
    MAX_PROBLEMS = 4096,
    QUIET_MS = 500,         /* wait for late output after the program exited */
    FINISH_MS = 10000       /* the longest wait for the exit or for the end of the output */
};

static bool write_input_file(Turn *turn, Launch *launch, const char *folder)
{
    static unsigned number;
    Buffer path = {0};
    FileResult result;
    /* A crash can leave such a file behind. Nothing that is already there is replaced. */
    do {
        buffer_clear(&path);
        buffer_format(&path, "%s/.crossplay/prompt-%u.txt", folder, ++number);
        result = file_create(path.data, buffer_string(&launch->input), launch->input.size);
    } while (result == FILE_EXISTS);
    if (result != FILE_OK) {
        buffer_free(&path);
        return false;
    }
    launch_add(launch, path.data);
    buffer_clear(&launch->input);
    turn->input_file = path.data;
    return true;
}

static void remove_input_file(Turn *turn)
{
    if (turn->input_file != NULL) {
        file_remove(turn->input_file);
    }
    free(turn->input_file);
    turn->input_file = NULL;
}

/* A path in team.ini such as ./bot starts at the project, where the program will run. */
static void find_in_project(Launch *launch, const char *folder)
{
    const char *program = launch->count == 0 ? "" : launch->args[0];
#ifdef _WIN32
    bool relative = strpbrk(program, "/\\") != NULL && strchr("/\\", *program) == NULL
        && program[1] != ':';
#else
    bool relative = strchr(program, '/') != NULL && *program != '/';
#endif
    if (relative) {
        Buffer path = {0};
        buffer_format(&path, "%s/%s", folder, program);
        free(launch->args[0]);
        launch->args[0] = path.data;
    }
}

void turn_start(Turn *turn, const Ai *ai, const Ask *ask, const char *folder, uint64_t limit_ms)
{
    *turn = (Turn){.ai = ai, .limit = limit_ms, .started = process_now_ms()};
    turn->reply.folder = folder;
    Launch launch;
    launch_ask(&launch, ai, ask);
    if (ai->program == NULL) {
        find_in_project(&launch, folder);
    }
    char *path = launch.count == 0 ? NULL : process_find(launch.args[0]);
    if (path == NULL) {
        turn->reply.failure = FAIL_MISSING;
        launch_free(&launch);
        return;
    }
    free(path);
    if (launch.input_file && !write_input_file(turn, &launch, folder)) {
        turn->input_failed = true;
        turn->reply.failure = FAIL_OTHER;
        buffer_text(&turn->reply.error, T("沒辦法把訊息寫進 .crossplay 資料夾，"
                    "請確認磁碟還有空間，而且你可以在那裡建立檔案",
                    "The message could not be written into the .crossplay folder. Please check that "
                    "the disk has space and that you can create files there"));
        launch_free(&launch);
        return;
    }
    if (launch.variable != NULL) {
        process_setenv(launch.variable, launch.value);
    }
    turn->working = process_start(&turn->process, folder, launch.args,
                                  buffer_string(&launch.input), launch.input.size);
    if (launch.variable != NULL) {
        process_setenv(launch.variable, NULL);
    }
    launch_free(&launch);
    if (!turn->working) {
        remove_input_file(turn);
        turn->reply.failure = FAIL_OTHER;
        buffer_text(&turn->reply.error, T("程式無法啟動", "The program could not be started"));
    }
}

static void handle_line(Turn *turn)
{
    if (turn->line.size != 0 && !turn->too_long) {
        Json event = json_parse(turn->line.data);
        if (event.begin != NULL && *event.begin == '{') {
            turn->ai->event(&turn->reply, event);
        }
    }
    turn->too_long = false;
    buffer_clear(&turn->line);
}

static void handle_output(Turn *turn, const char *bytes, size_t length)
{
    if (turn->ai->event == NULL) {
        if (turn->line.size < MAX_LINE) {
            buffer_add(&turn->line, bytes, length);
        }
        return;
    }
    while (length != 0) {
        const char *newline = memchr(bytes, '\n', length);
        size_t part = newline == NULL ? length : (size_t)(newline - bytes);
        if (turn->line.size + part > MAX_LINE) {
            turn->too_long = true;
            buffer_clear(&turn->line);
        }
        if (!turn->too_long) {
            buffer_add(&turn->line, bytes, part);
        }
        if (newline != NULL) {
            handle_line(turn);
            part++;
        }
        bytes += part;
        length -= part;
    }
}

static void keep_problems(Turn *turn, const char *bytes, size_t length)
{
    buffer_add(&turn->problems, bytes, length);
    if (turn->ai->no_commands != NULL
        && strstr(buffer_string(&turn->problems), turn->ai->no_commands) != NULL) {
        turn->reply.no_commands = true;
    }
    if (turn->problems.size > MAX_PROBLEMS * 2) {
        size_t extra = turn->problems.size - MAX_PROBLEMS;
        memmove(turn->problems.data, turn->problems.data + extra, MAX_PROBLEMS + 1);
        turn->problems.size = MAX_PROBLEMS;
    }
}

/* Finds the line of stderr that explains the problem best: one that says "error", or the last. */
static void explain(Turn *turn)
{
    Buffer clean = {0};
    text_clean(&clean, buffer_string(&turn->problems), turn->problems.size);
    const char *best = NULL;
    size_t best_length = 0;
    for (const char *line = buffer_string(&clean); *line != '\0';) {
        size_t length = strcspn(line, "\n");
        const char *next = line + length + (line[length] == '\n');
        const char *text = text_trim(line, &length);
        bool says_error = false;
        for (size_t i = 0; i + 5 <= length && !says_error; i++) {
            says_error = text_same(text + i, "error", 5);
        }
        if (length != 0) {
            best = text;
            best_length = length;
        }
        if (says_error) {
            break;
        }
        line = next;
    }
    if (best != NULL) {
        char *message = copy_bytes(best, best_length);
        reply_error(&turn->reply, message);
        free(message);
        reply_error(&turn->reply, clean.data);
    }
    buffer_free(&clean);
}

/* Decides between an answer and a failure once the program is gone. */
static void finish(Turn *turn, int exit_code)
{
    Reply *reply = &turn->reply;
    process_close(&turn->process);
    remove_input_file(turn);
    turn->working = false;
    if (turn->ai->event == NULL) {
        Buffer clean = {0};
        text_clean(&clean, buffer_string(&turn->line), turn->line.size);
        size_t length = clean.size;
        const char *text = text_trim(buffer_string(&clean), &length);
        buffer_add(&reply->text, text, length);
        reply->finished = exit_code == 0 && length != 0;
        buffer_free(&clean);
    } else {
        handle_line(turn);
        /* Without a final event the text may be usable, but earlier steps are only a subtotal. */
        if (!reply->finished) {
            reply->tokens = (Tokens){0};
        }
    }
    if (turn->stopped != FAIL_NONE) {
        reply->failure = turn->stopped;
    } else if (reply->finished || (exit_code == 0 && reply->text.size != 0)) {
        /* Problems on the way do not matter when there is an answer in the end. */
        reply->failure = FAIL_NONE;
    } else {
        explain(turn);
        if (reply->failure == FAIL_NONE) {
            reply->failure = FAIL_OTHER;
        }
    }
}

bool turn_poll(Turn *turn)
{
    if (!turn->working) {
        return false;
    }
    uint64_t now = process_now_ms();
    bool received = false;
    char bytes[16384];
    for (int stream = 0; stream < 2; stream++) {
        /* A limit per call keeps the screen alive when an AI prints very much. */
        for (int i = 0; i < 64 && !turn->ended[stream]; i++) {
            int count = process_read(&turn->process, stream, bytes, sizeof(bytes));
            if (count == PROCESS_READ_IDLE) {
                break;
            }
            if (count <= 0) {
                turn->ended[stream] = true;
            } else if (stream == 0) {
                handle_output(turn, bytes, (size_t)count);
            } else {
                keep_problems(turn, bytes, (size_t)count);
            }
            received = true;
        }
    }
    if (received || turn->quiet_since == 0) {
        turn->quiet_since = now;
    }
    int exit_code = 0;
    int status = process_status(&turn->process, &exit_code);
    if (status != 0 && turn->exited == 0) {
        turn->exited = now;
    }
    /* Something the AI started may keep the output open or even go on printing, so do not
       wait for the end of it. */
    bool done = (turn->ended[0] && turn->ended[1]) || now - turn->quiet_since >= QUIET_MS
        || now - turn->exited >= FINISH_MS || turn->stopped != FAIL_NONE;
    if (status != 0 && done) {
        finish(turn, exit_code);
        return true;
    }
    if (turn->reply.finished && now - turn->quiet_since >= FINISH_MS) {
        finish(turn, 0);
        return true;
    }
    if (turn->stopped == FAIL_NONE && now - turn->started >= turn->limit) {
        turn->stopped = FAIL_TIMEOUT;
        process_cancel(&turn->process);
    }
    return received;
}

void turn_stop(Turn *turn)
{
    if (turn->working && turn->stopped == FAIL_NONE) {
        turn->stopped = FAIL_STOPPED;
        process_cancel(&turn->process);
    }
}

void turn_free(Turn *turn)
{
    if (turn->working) {
        process_close(&turn->process);
    }
    remove_input_file(turn);
    reply_free(&turn->reply);
    buffer_free(&turn->line);
    buffer_free(&turn->problems);
    *turn = (Turn){0};
}
