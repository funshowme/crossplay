#include "terminal.h"
#include "process.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

static const char enter_screen[] =
    "\x1b[?1049h\x1b[?7l\x1b[?2004h\x1b[?1000h\x1b[?1006h";
static const char leave_screen[] =
    "\x1b[?1006l\x1b[?1000l\x1b[?2004l\x1b[?1049l\x1b[?7h\x1b[0m\x1b[?25h";

static const int crash_signals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};
enum { CRASH_COUNT = (int)(sizeof(crash_signals) / sizeof(*crash_signals)) };

static struct termios old_mode;
static struct sigaction old_winch;
static struct sigaction old_crash[CRASH_COUNT];
static volatile sig_atomic_t started;
static volatile sig_atomic_t wake_write = -1;
static int wake_pipe[2] = {-1, -1};
static bool atexit_done;

static void write_raw(int fd, const char *text, size_t length)
{
    while (length != 0) {
        ssize_t count = write(fd, text, length);
        if (count > 0) {
            text += count;
            length -= (size_t)count;
        } else if (count == 0 || (errno != EINTR && errno != EAGAIN)) {
            return;
        }
    }
}

void terminal_write(int stream, const char *text, size_t length)
{
    write_raw(stream == TO_ERROR ? STDERR_FILENO : STDOUT_FILENO, text, length);
}

bool terminal_interactive(void)
{
    return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
}

bool terminal_colors(int stream)
{
    char *no_color = process_getenv("NO_COLOR");
    bool disabled = no_color != NULL;
    free(no_color);
    const char *term = getenv("TERM");
    return !disabled && term != NULL && strcmp(term, "dumb") != 0
        && isatty(stream == TO_ERROR ? STDERR_FILENO : STDOUT_FILENO);
}

void terminal_size(int *width, int *height)
{
    struct winsize size;
    *width = 80;
    *height = 24;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_col != 0 && size.ws_row != 0) {
        *width = size.ws_col;
        *height = size.ws_row;
    }
}

bool terminal_ask(const char *question, Buffer *answer)
{
    terminal_write(TO_OUTPUT, question, strlen(question));
    char line[1024];
    if (fgets(line, sizeof(line), stdin) == NULL) {
        return false;
    }
    buffer_add(answer, line, strcspn(line, "\r\n"));
    return true;
}

void terminal_wake(void)
{
    int fd = wake_write;
    if (fd >= 0) {
        int saved = errno;
        char byte = 1;
        ssize_t count = write(fd, &byte, 1);
        (void)count;
        errno = saved;
    }
}

static void on_winch(int number)
{
    (void)number;
    terminal_wake();
}

static void restore_now(int tc_action)
{
    if (!started) {
        return;
    }
    started = 0;
    write_raw(STDOUT_FILENO, leave_screen, sizeof(leave_screen) - 1);
    while (tcsetattr(STDIN_FILENO, tc_action, &old_mode) != 0 && errno == EINTR) {
    }
}

static void on_crash(int number)
{
    restore_now(TCSANOW);
    for (int i = 0; i < CRASH_COUNT; i++) {
        if (crash_signals[i] == number) {
            sigaction(number, &old_crash[i], NULL);
            break;
        }
    }
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, number);
    sigprocmask(SIG_UNBLOCK, &set, NULL);
    raise(number);
}

static bool open_wake_pipe(void)
{
    if (pipe(wake_pipe) != 0) {
        wake_pipe[0] = wake_pipe[1] = -1;
        return false;
    }
    for (int i = 0; i < 2; i++) {
        if (fcntl(wake_pipe[i], F_SETFD, FD_CLOEXEC) == -1
            || fcntl(wake_pipe[i], F_SETFL, O_NONBLOCK) == -1) {
            close(wake_pipe[0]);
            close(wake_pipe[1]);
            wake_pipe[0] = wake_pipe[1] = -1;
            return false;
        }
    }
    if (wake_pipe[0] >= FD_SETSIZE) {
        close(wake_pipe[0]);
        close(wake_pipe[1]);
        wake_pipe[0] = wake_pipe[1] = -1;
        return false;
    }
    wake_write = wake_pipe[1];
    return true;
}

static void close_wake_pipe(void)
{
    wake_write = -1;
    if (wake_pipe[0] != -1) {
        close(wake_pipe[0]);
        wake_pipe[0] = -1;
    }
    if (wake_pipe[1] != -1) {
        close(wake_pipe[1]);
        wake_pipe[1] = -1;
    }
}

bool terminal_start(void)
{
    if (started) {
        return true;
    }
    if (tcgetattr(STDIN_FILENO, &old_mode) != 0) {
        return false;
    }
    if (!open_wake_pipe()) {
        return false;
    }
    struct termios mode = old_mode;
    mode.c_lflag &= ~(tcflag_t)(ICANON | ECHO | IEXTEN | ISIG);
    mode.c_iflag &= ~(tcflag_t)(IXON | ICRNL | INLCR | IGNCR);
    mode.c_cc[VMIN] = 1;
    mode.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &mode) != 0) {
        close_wake_pipe();
        return false;
    }
    started = 1;

    struct sigaction winch = {.sa_handler = on_winch};
    sigemptyset(&winch.sa_mask);
    sigaction(SIGWINCH, &winch, &old_winch);

    struct sigaction crash = {.sa_handler = on_crash};
    sigemptyset(&crash.sa_mask);
    for (int i = 0; i < CRASH_COUNT; i++) {
        sigaction(crash_signals[i], &crash, &old_crash[i]);
    }
    if (!atexit_done) {
        atexit(terminal_stop);
        atexit_done = true;
    }
    write_raw(STDOUT_FILENO, enter_screen, sizeof(enter_screen) - 1);
    return true;
}

void terminal_stop(void)
{
    if (!started) {
        return;
    }
    restore_now(TCSADRAIN);
    sigaction(SIGWINCH, &old_winch, NULL);
    for (int i = 0; i < CRASH_COUNT; i++) {
        sigaction(crash_signals[i], &old_crash[i], NULL);
    }
    close_wake_pipe();
}

static void drain_wake(void)
{
    char junk[64];
    while (wake_pipe[0] != -1 && read(wake_pipe[0], junk, sizeof(junk)) > 0) {
    }
}

int terminal_read(char *bytes, size_t capacity, int milliseconds)
{
    /* Not poll, because the manual of macOS says that it does not support terminals. */
    fd_set input;
    FD_ZERO(&input);
    FD_SET(STDIN_FILENO, &input);
    int top = STDIN_FILENO;
    if (wake_pipe[0] != -1) {
        FD_SET(wake_pipe[0], &input);
        if (wake_pipe[0] > top) {
            top = wake_pipe[0];
        }
    }
    struct timeval wait = {0};
    struct timeval *limit = NULL;
    if (milliseconds >= 0) {
        wait.tv_sec = (time_t)(milliseconds / 1000);
        wait.tv_usec = (suseconds_t)(milliseconds % 1000 * 1000);
        limit = &wait;
    }
    int ready = select(top + 1, &input, NULL, NULL, limit);
    if (ready == 0 || (ready < 0 && errno == EINTR)) {
        return 0;
    }
    if (ready < 0) {
        return -1;
    }
    if (wake_pipe[0] != -1 && FD_ISSET(wake_pipe[0], &input)) {
        drain_wake();
        return 0;
    }
    if (capacity == 0) {
        return 0;
    }
    ssize_t count = read(STDIN_FILENO, bytes, capacity);
    if (count > 0) {
        return (int)count;
    }
    if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
        return 0;
    }
    return -1;
}

void terminal_copy(const char *text, size_t length)
{
#ifdef __APPLE__
    const char *program = getenv("TERM_PROGRAM");
    if (program != NULL && strcmp(program, "Apple_Terminal") == 0) {
        FILE *pipe_out = popen("/usr/bin/pbcopy", "w");
        if (pipe_out != NULL) {
            if (length != 0) {
                (void)fwrite(text, 1, length, pipe_out);
            }
            pclose(pipe_out);
        }
        return;
    }
#endif
    Buffer out = {0};
    buffer_text(&out, "\x1b]52;c;");
    terminal_base64(&out, text, length);
    buffer_text(&out, "\x07");
    terminal_write(TO_OUTPUT, out.data, out.size);
    buffer_free(&out);
}
