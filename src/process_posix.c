#include "process.h"
#include "buffer.h"

#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static bool open_pipe(int ends[2], int read_flags)
{
    return pipe(ends) == 0
        && fcntl(ends[0], F_SETFD, FD_CLOEXEC) != -1
        && fcntl(ends[1], F_SETFD, FD_CLOEXEC) != -1
        && fcntl(ends[0], F_SETFL, read_flags) != -1;
}

static void launch_child(int pipes[3][2], const char *folder, const char *path,
                         char *const args[], int input)
{
    /* A new session has no terminal, so the program cannot disturb the chat screen. */
    if (setsid() != -1 && signal(SIGPIPE, SIG_DFL) != SIG_ERR && chdir(folder) == 0
        && dup2(input, STDIN_FILENO) != -1 && dup2(pipes[0][1], STDOUT_FILENO) != -1
        && dup2(pipes[1][1], STDERR_FILENO) != -1) {
        /* The path has a "/", so nothing is searched in the project folder. */
        execvp(path, args);
    }
    /* Tell the parent that the program did not start. */
    char failed = 1;
    while (write(pipes[2][1], &failed, 1) == -1 && errno == EINTR) {
    }
    _exit(125);
}

static bool start(Process *process, const char *folder, char *const args[], int input)
{
    int pipes[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}};
    bool ok = false;
    char *path = process_find(args[0]);
    if (path == NULL || !open_pipe(pipes[0], O_NONBLOCK) || !open_pipe(pipes[1], O_NONBLOCK)
        || !open_pipe(pipes[2], 0)) {
        goto done;
    }
    /* crossplay has one thread. The third pipe closes by itself when exec succeeds. */
    pid_t child = fork();
    if (child == -1) {
        goto done;
    }
    if (child == 0) {
        launch_child(pipes, folder, path, args, input);
    }
    close(pipes[2][1]);
    pipes[2][1] = -1;
    char failed;
    ssize_t count;
    do {
        count = read(pipes[2][0], &failed, 1);
    } while (count == -1 && errno == EINTR);
    if (count != 0) {
        kill(child, SIGKILL);
        while (waitpid(child, NULL, 0) == -1 && errno == EINTR) {
        }
        goto done;
    }
    process->child = child;
    process->input = -1;
    process->output[0] = pipes[0][0];
    process->output[1] = pipes[1][0];
    pipes[0][0] = pipes[1][0] = -1;
    ok = true;

done:
    free(path);
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 2; j++) {
            if (pipes[i][j] != -1) {
                close(pipes[i][j]);
            }
        }
    }
    return ok;
}

bool process_start(Process *process, const char *folder, char *const args[],
                   const char *input, size_t size)
{
    /* A file never blocks us when the program does not read all of its input. */
    FILE *file = tmpfile();
    if (file == NULL) {
        return false;
    }
    bool ok = fwrite(input, 1, size, file) == size && fseek(file, 0, SEEK_SET) == 0
        && start(process, folder, args, fileno(file));
    fclose(file);
    return ok;
}

bool process_talk(Process *process, const char *folder, char *const args[])
{
    int ends[2] = {-1, -1};
    bool ok = open_pipe(ends, 0) && fcntl(ends[1], F_SETFL, O_NONBLOCK) != -1
        && start(process, folder, args, ends[0]);
    if (ends[0] != -1) {
        close(ends[0]);
    }
    if (ok) {
        process->input = ends[1];
    } else if (ends[1] != -1) {
        close(ends[1]);
    }
    return ok;
}

int process_write(Process *process, const char *bytes, size_t length)
{
    if (process->input == -1) {
        return PROCESS_READ_ERROR;
    }
    /* The reader may have left. Ignore SIGPIPE for this write only. */
    struct sigaction ignore = {.sa_handler = SIG_IGN}, before;
    sigemptyset(&ignore.sa_mask);
    if (sigaction(SIGPIPE, &ignore, &before) == -1) {
        return PROCESS_READ_ERROR;
    }
    ssize_t count = write(process->input, bytes, length > 65536 ? 65536 : length);
    int error = errno;
    sigaction(SIGPIPE, &before, NULL);
    if (count < 0) {
        return error == EINTR || error == EAGAIN || error == EWOULDBLOCK ? 0 : PROCESS_READ_ERROR;
    }
    return (int)count;
}

void process_end_input(Process *process)
{
    if (process->input != -1) {
        close(process->input);
        process->input = -1;
    }
}

int process_read(Process *process, int stream, char *buffer, size_t capacity)
{
    ssize_t count = read(process->output[stream], buffer, capacity);
    if (count == -1) {
        return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK
            ? PROCESS_READ_IDLE : PROCESS_READ_ERROR;
    }
    return (int)count;
}

int process_status(Process *process, int *exit_code)
{
    siginfo_t info = {0};
    /* Keep the child's PID reserved until process_close has cleared the group. */
    if (waitid(P_PID, (id_t)process->child, &info, WEXITED | WNOHANG | WNOWAIT) == -1) {
        return errno == EINTR ? 0 : -1;
    }
    if (info.si_pid == 0) {
        return 0;
    }
    *exit_code = info.si_code == CLD_EXITED ? info.si_status : 128 + info.si_status;
    return 1;
}

void process_cancel(Process *process)
{
    /* setsid made the child the leader of its own group. */
    kill(-process->child, SIGKILL);
}

void process_close(Process *process)
{
    process_end_input(process);
    process_cancel(process);
    close(process->output[0]);
    close(process->output[1]);
    while (waitpid(process->child, NULL, 0) == -1 && errno == EINTR) {
    }
}

static bool can_run(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode) && access(path, X_OK) == 0;
}

/* The program starts in another folder, so a path from here has to be complete. */
static char *full_path(const char *program)
{
    char *here = *program == '/' ? NULL : realpath(".", NULL);
    Buffer path = {0};
    buffer_format(&path, "%s%s%s", here == NULL ? "" : here, here == NULL ? "" : "/", program);
    free(here);
    return path.data;
}

/* A downloaded project could hide a fake program. So only full paths listed in PATH are
   searched, because all others depend on the folder. */
char *process_find(const char *program)
{
    if (strchr(program, '/') != NULL) {
        return can_run(program) ? full_path(program) : NULL;
    }
    const char *folder = getenv("PATH");
    while (folder != NULL && *folder != '\0') {
        size_t length = strcspn(folder, ":");
        Buffer path = {0};
        buffer_add(&path, folder, length);
        buffer_format(&path, "/%s", program);
        if (*folder == '/' && can_run(path.data)) {
            return path.data;
        }
        buffer_free(&path);
        folder += length + (folder[length] == ':');
    }
    return NULL;
}

char *process_getenv(const char *name)
{
    const char *value = getenv(name);
    return value == NULL || *value == '\0' ? NULL : copy_text(value);
}

void process_setenv(const char *name, const char *value)
{
    if (value == NULL) {
        unsetenv(name);
    } else {
        setenv(name, value, 1);
    }
}

char *process_user(void)
{
    char *name = process_getenv("USER");
    if (name != NULL) {
        return name;
    }
    name = process_getenv("LOGNAME");
    if (name != NULL) {
        return name;
    }
    struct passwd *pw = getpwuid(getuid());
    return pw != NULL && pw->pw_name != NULL && *pw->pw_name != '\0'
        ? copy_text(pw->pw_name) : NULL;
}

uint64_t process_now_ms(void)
{
    struct timespec time = {0};
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint64_t)time.tv_sec * 1000 + (uint64_t)time.tv_nsec / 1000000;
}

void process_sleep(unsigned milliseconds)
{
    const struct timespec delay = {
        .tv_sec = (time_t)(milliseconds / 1000),
        .tv_nsec = (long)(milliseconds % 1000) * 1000000
    };
    nanosleep(&delay, NULL);
}
