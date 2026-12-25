/* Starting, reading and stopping other programs. This program also plays the child:
   test_process CHILD-FOLDER runs the tests, test_process child ROLE is started by them. */

#include "check.h"
#include "files.h"
#include "process.h"

#include <stdlib.h>
#ifdef _WIN32
#include "win_utf.h"
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

static char *self;

static bool exists(const char *path)
{
    Buffer text = {0};
    bool found = file_read(path, &text) == FILE_OK;
    buffer_free(&text);
    return found;
}

static bool wait_for(const char *path)
{
    for (int i = 0; i < 500 && !exists(path); i++) {
        process_sleep(10);
    }
    return exists(path);
}

/* Starts a grandchild that writes a file later, if nobody stops it. */
static void start_grandchild(void)
{
#ifdef _WIN32
    wchar_t *program = win_to_wide(self);
    wchar_t command[] = L"test child late";
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION child;
    if (CreateProcessW(program, command, NULL, NULL, TRUE, 0, NULL, NULL, &startup, &child)) {
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
    }
    free(program);
#else
    if (fork() == 0) {
        execl(self, self, "child", "late", (char *)NULL);
        _exit(1);
    }
#endif
}

static int play_child(int argc, char **argv)
{
    const char *role = argv[2];
    if (strcmp(role, "echo") == 0) {
        for (int i = 3; i < argc; i++) {
            printf("[%s]", argv[i]);
        }
        printf("%s", exists("here.txt") ? "here:" : "elsewhere:");
        int byte;
        while ((byte = getchar()) != EOF) {
            putchar(byte);
        }
        fputs("problem", stderr);
        return 7;
    }
    if (strcmp(role, "stream") == 0) {
        puts("first");
        fflush(stdout);
        puts(wait_for("seen.txt") ? "second" : "nobody saw it");
        return 0;
    }
    if (strcmp(role, "tree") == 0) {
        start_grandchild();
        process_sleep(20000);
        return 0;
    }
    if (strcmp(role, "late") == 0) {
        file_write("started.txt", "", 0);
        process_sleep(700);
        file_write("survived.txt", "", 0);
        return 0;
    }
    char *value = process_getenv("CROSSPLAY_TEST_VALUE");
    printf("%s", value == NULL ? "(none)" : value);
    free(value);
    return 0;
}

/* Reads until the end, or until the wanted text is there. Returns the exit code or -1. */
static int read_all(Process *process, Buffer *output, Buffer *problems, const char *wanted)
{
    bool ended[2] = {false, false};
    uint64_t start = process_now_ms();
    while (process_now_ms() - start < 10000) {
        bool received = false;
        for (int stream = 0; stream < 2; stream++) {
            char bytes[8192];
            int count = ended[stream] ? PROCESS_READ_IDLE
                : process_read(process, stream, bytes, sizeof(bytes));
            if (count > 0) {
                buffer_add(stream == 0 ? output : problems, bytes, (size_t)count);
                received = true;
            } else if (count != PROCESS_READ_IDLE) {
                ended[stream] = true;
            }
        }
        if (wanted != NULL && strstr(buffer_string(output), wanted) != NULL) {
            return -1;
        }
        int code;
        if (ended[0] && ended[1] && process_status(process, &code) == 1) {
            return code;
        }
        process_sleep(received ? 0 : 5);
    }
    return -1;
}

static void test_arguments(const char *folder)
{
    char *args[] = {self, "child", "echo", "a \"b\" \\", "", "中文 $HOME %PATH%", "*", "c:\\d\\", NULL};
    Process process;
    Buffer output = {0};
    Buffer problems = {0};
    /* More than fits into a pipe, so writing it must not block. */
    Buffer input = {0};
    while (input.size < 300000) {
        buffer_text(&input, "測試0123456789");
    }
    CHECK(process_start(&process, folder, args, input.data, input.size));
    int code = read_all(&process, &output, &problems, NULL);
    process_close(&process);
    CHECK(code == 7);
    const char *expected = "[a \"b\" \\][][中文 $HOME %PATH%][*][c:\\d\\]here:";
    size_t length = strlen(expected);
    CHECK(strncmp(buffer_string(&output), expected, length) == 0);
    CHECK(output.size == length + input.size
          && memcmp(output.data + length, input.data, input.size) == 0);
    CHECK_TEXT(buffer_string(&problems), "problem");
    buffer_free(&input);
    buffer_free(&output);
    buffer_free(&problems);
}

/* Output has to arrive while the program is still running. */
static void test_stream(const char *folder)
{
    char *args[] = {self, "child", "stream", NULL};
    Process process;
    Buffer output = {0};
    Buffer problems = {0};
    CHECK(process_start(&process, folder, args, "", 0));
    read_all(&process, &output, &problems, "first");
    Buffer path = {0};
    buffer_format(&path, "%s/seen.txt", folder);
    file_write(path.data, "", 0);
    CHECK(read_all(&process, &output, &problems, NULL) == 0);
    CHECK(strstr(buffer_string(&output), "second") != NULL);
    process_close(&process);
    buffer_free(&path);
    buffer_free(&output);
}

static void test_cancel(const char *folder)
{
    char *args[] = {self, "child", "tree", NULL};
    Process process;
    Buffer started = {0};
    Buffer survived = {0};
    buffer_format(&started, "%s/started.txt", folder);
    buffer_format(&survived, "%s/survived.txt", folder);
    CHECK(process_start(&process, folder, args, "", 0));
    CHECK(wait_for(started.data));
    process_cancel(&process);
    Buffer output = {0};
    uint64_t start = process_now_ms();
    read_all(&process, &output, &output, NULL);
    CHECK(process_now_ms() - start < 3000);
    process_close(&process);
    process_sleep(1000);
    CHECK(!exists(survived.data));
    buffer_free(&started);
    buffer_free(&survived);
    buffer_free(&output);
}

static void test_find(const char *folder)
{
    char *path = process_find(self);
    CHECK(path != NULL);
    free(path);
    CHECK(process_find("crossplay-no-such-program") == NULL);
    char *args[] = {"crossplay-no-such-program", NULL};
    Process process;
    CHECK(!process_start(&process, folder, args, "", 0));

    process_setenv("CROSSPLAY_TEST_VALUE", "值 1");
    char *value = process_getenv("CROSSPLAY_TEST_VALUE");
    CHECK_TEXT(value, "值 1");
    free(value);
    char *child[] = {self, "child", "env", NULL};
    Buffer output = {0};
    CHECK(process_start(&process, folder, child, "", 0));
    process_setenv("CROSSPLAY_TEST_VALUE", NULL);
    CHECK(process_getenv("CROSSPLAY_TEST_VALUE") == NULL);
    read_all(&process, &output, &output, NULL);
    CHECK_TEXT(buffer_string(&output), "值 1");
    process_close(&process);
    buffer_free(&output);
}

#ifdef _WIN32
/* npm installs programs as small .cmd files. They must work without cmd.exe in between. */
static void test_npm_program(const char *folder)
{
    Buffer script = {0};
    Buffer path = {0};
    Buffer text = {0};
    buffer_format(&path, "%s/bin/real.exe", folder);
    CHECK(file_read(self, &text) == FILE_OK && file_write(path.data, text.data, text.size));
    buffer_clear(&path);
    buffer_format(&path, "%s/bin/npm-tool.cmd", folder);
    buffer_text(&script, "@ECHO off\r\nGOTO start\r\n:find_dp0\r\nSET dp0=%~dp0\r\nEXIT /b\r\n"
                ":start\r\nSETLOCAL\r\nCALL :find_dp0\r\n\"%dp0%\\real.exe\"   %*\r\n");
    CHECK(file_write(path.data, script.data, script.size));

    char *old = process_getenv("PATH");
    Buffer list = {0};
    buffer_format(&list, "%s\\bin;%s", folder, old);
    process_setenv("PATH", list.data);
    char *args[] = {"npm-tool", "child", "echo", "100% \"sure\" & ok", NULL};
    Process process;
    Buffer output = {0};
    CHECK(process_start(&process, folder, args, "", 0));
    Buffer problems = {0};
    CHECK(read_all(&process, &output, &problems, NULL) == 7);
    CHECK_TEXT(buffer_string(&output), "[100% \"sure\" & ok]here:");
    process_close(&process);
    process_setenv("PATH", old);
    free(old);
    buffer_free(&list);
    buffer_free(&output);
    buffer_free(&problems);
    buffer_free(&script);
    buffer_free(&path);
    buffer_free(&text);
}
#endif

static int run(int argc, char **argv)
{
    if (argc > 2 && strcmp(argv[1], "child") == 0) {
        self = argv[0];
        return play_child(argc, argv);
    }
    if (argc != 3) {
        return 2;
    }
    self = argv[1];
    folder_create(argv[2]);
    char *folder = folder_resolve(argv[2]);
    Buffer path = {0};
    buffer_format(&path, "%s/bin", folder);
    folder_create(path.data);
    buffer_clear(&path);
    buffer_format(&path, "%s/here.txt", folder);
    file_write(path.data, "", 0);
    buffer_free(&path);
    test_arguments(folder);
    test_stream(folder);
    test_cancel(folder);
    test_find(folder);
#ifdef _WIN32
    test_npm_program(folder);
#endif
    free(folder);
    return check_failures != 0;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **wide)
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    char **argv = win_arguments(argc, wide);
    wchar_t program[4096];
    /* argv[0] is only a word when a parent chose it freely. */
    GetModuleFileNameW(NULL, program, 4096);
    argv[0] = win_to_utf8(program);
    return run(argc, argv);
}
#else
int main(int argc, char **argv)
{
    return run(argc, argv);
}
#endif
