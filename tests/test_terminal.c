/* Checks terminal.c and terminal_posix.c. On POSIX it uses real pseudo terminals for mode
   changes, palette detection, OSC 52 copy, signal wakeup and exit/crash restoration. */

#include "check.h"
#include "process.h"
#include "terminal.h"

#include <stdlib.h>
#include <string.h>

static void check_base64(const char *input, size_t length, const char *expected)
{
    Buffer out = {0};
    terminal_base64(&out, input, length);
    CHECK_TEXT(buffer_string(&out), expected);
    buffer_free(&out);
}

static void test_base64(void)
{
    check_base64("", 0, "");
    check_base64("f", 1, "Zg==");
    check_base64("fo", 2, "Zm8=");
    check_base64("foo", 3, "Zm9v");
    check_base64("foobar", 6, "Zm9vYmFy");
    check_base64("你好", strlen("你好"), "5L2g5aW9");
    check_base64("\x00\xff\xfe", 3, "AP/+");
}

#ifndef _WIN32

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static const char expected_enter[] =
    "\x1b[?1049h\x1b[?7l\x1b[?2004h\x1b[?1000h\x1b[?1006h";
static const char expected_leave[] =
    "\x1b[?1006l\x1b[?1000l\x1b[?2004l\x1b[?1049l\x1b[?7h\x1b[0m\x1b[?25h";

static bool open_pty(int *human, int *slave, unsigned short cols, unsigned short rows)
{
    *human = posix_openpt(O_RDWR | O_NOCTTY);
    if (*human < 0 || grantpt(*human) != 0 || unlockpt(*human) != 0) {
        return false;
    }
    *slave = open(ptsname(*human), O_RDWR | O_NOCTTY);
    if (*slave < 0) {
        close(*human);
        return false;
    }
    const struct winsize size = {.ws_row = rows, .ws_col = cols};
    return ioctl(*human, TIOCSWINSZ, &size) == 0;
}

static void drain_fd(int fd, Buffer *out, int wait_ms)
{
    for (;;) {
        fd_set set;
        FD_ZERO(&set);
        FD_SET(fd, &set);
        struct timeval tv = {.tv_sec = wait_ms / 1000, .tv_usec = (wait_ms % 1000) * 1000};
        if (select(fd + 1, &set, NULL, NULL, &tv) <= 0) {
            return;
        }
        char chunk[256];
        ssize_t count = read(fd, chunk, sizeof(chunk));
        if (count <= 0) {
            return;
        }
        buffer_add(out, chunk, (size_t)count);
        wait_ms = 5;
    }
}

static void check_termios_restored(const struct termios *before, const struct termios *after)
{
    CHECK(before->c_iflag == after->c_iflag);
    CHECK(before->c_oflag == after->c_oflag);
    /* Only what terminal_start changes. macOS adds PENDIN when bytes arrived in the meantime. */
    const tcflag_t changed = ICANON | ECHO | IEXTEN | ISIG;
    CHECK((before->c_lflag & changed) == (after->c_lflag & changed));
}

static volatile sig_atomic_t child_stopped;

static void on_child_term(int number)
{
    (void)number;
    child_stopped = 1;
    terminal_wake();
}

typedef enum {
    END_STOP,
    END_RETURN,
    END_EXIT,
    END_SIGTERM,
    END_SIGSEGV,
    END_ABORT
} EndKind;

static int run_end_child(EndKind kind)
{
    if (!terminal_start()) {
        _exit(99);
    }
    switch (kind) {
    case END_STOP:
        terminal_stop();
        terminal_stop();
        _exit(0);
    case END_RETURN:
        return 42;
    case END_EXIT:
        exit(17);
    case END_SIGTERM: {
        child_stopped = 0;
        struct sigaction action = {.sa_handler = on_child_term};
        sigemptyset(&action.sa_mask);
        sigaction(SIGTERM, &action, NULL);
        terminal_write(TO_OUTPUT, "READY", 5);
        char bytes[16];
        while (!child_stopped) {
            if (terminal_read(bytes, sizeof(bytes), -1) < 0) {
                break;
            }
        }
        terminal_stop();
        _exit(child_stopped ? 130 : 98);
    }
    case END_SIGSEGV: {
        struct rlimit zero = {0, 0};
        setrlimit(RLIMIT_CORE, &zero);
        raise(SIGSEGV);
        _exit(97);
    }
    case END_ABORT: {
        struct rlimit zero = {0, 0};
        setrlimit(RLIMIT_CORE, &zero);
        abort();
    }
    }
    return 96;
}

/* Runs one child process on a fresh pty and verifies mode, restore codes and exit status. */
static bool test_child_end(EndKind kind, int *child_exit_out)
{
    int human = -1;
    int slave = -1;
    CHECK(open_pty(&human, &slave, 80, 24));
    if (human < 0 || slave < 0) {
        return false;
    }
    struct termios before;
    CHECK(tcgetattr(slave, &before) == 0);

    pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        close(human);
        setsid();
        dup2(slave, STDIN_FILENO);
        dup2(slave, STDOUT_FILENO);
        close(slave);
        /* Avoid printing crash reports to the test stderr. */
        int null_fd = open("/dev/null", O_WRONLY);
        if (null_fd >= 0) {
            dup2(null_fd, STDERR_FILENO);
            close(null_fd);
        }
        *child_exit_out = run_end_child(kind);
        return true;
    }

    Buffer seen = {0};
    bool sent_term = false;
    uint64_t term_at = 0;
    int status = 0;
    bool exited = false;
    uint64_t start = process_now_ms();
    while (!exited && process_now_ms() - start < 5000) {
        drain_fd(human, &seen, 15);
        if (kind == END_SIGTERM && !sent_term && strstr(buffer_string(&seen), "READY") != NULL) {
            term_at = process_now_ms();
            kill(pid, SIGTERM);
            sent_term = true;
        }
        pid_t done = waitpid(pid, &status, WNOHANG);
        if (done == pid) {
            exited = true;
        }
    }
    CHECK(exited);
    if (!exited) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
    drain_fd(human, &seen, 50);

    struct termios after;
    CHECK(tcgetattr(slave, &after) == 0);
    check_termios_restored(&before, &after);
    CHECK(strstr(buffer_string(&seen), expected_enter) != NULL);
    CHECK(strstr(buffer_string(&seen), expected_leave) != NULL);

    switch (kind) {
    case END_STOP: {
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
        /* Calling terminal_stop twice must only emit the leave sequence once. */
        const char *first = strstr(buffer_string(&seen), expected_leave);
        CHECK(first != NULL && strstr(first + 1, expected_leave) == NULL);
        break;
    }
    case END_RETURN:
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 42);
        break;
    case END_EXIT:
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 17);
        break;
    case END_SIGTERM:
        CHECK(sent_term && process_now_ms() - term_at < 1000);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 130);
        break;
    case END_SIGSEGV:
#if defined(__SANITIZE_ADDRESS__)
        /* ASan handles SIGSEGV itself and exits with a non-zero status or signal. */
        CHECK((WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV)
              || (WIFEXITED(status) && WEXITSTATUS(status) != 0));
#else
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
#endif
        break;
    case END_ABORT:
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
        break;
    }

    buffer_free(&seen);
    close(slave);
    close(human);
    return false;
}

static void test_sigwinch_wake(void)
{
    int human = -1;
    int slave = -1;
    CHECK(open_pty(&human, &slave, 70, 20));
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        close(human);
        setsid();
        ioctl(slave, TIOCSCTTY, 0);
        dup2(slave, STDIN_FILENO);
        dup2(slave, STDOUT_FILENO);
        close(slave);
        if (!terminal_start()) {
            _exit(99);
        }
        terminal_write(TO_OUTPUT, "WAIT", 4);
        char bytes[16];
        int count = terminal_read(bytes, sizeof(bytes), -1);
        int width = 0, height = 0;
        terminal_size(&width, &height);
        terminal_stop();
        _exit(count == 0 && width == 105 && height == 33 ? 0 : 1);
    }

    Buffer seen = {0};
    bool resized = false;
    uint64_t sent_at = 0;
    int status = 0;
    bool exited = false;
    uint64_t start = process_now_ms();
    while (!exited && process_now_ms() - start < 5000) {
        drain_fd(human, &seen, 15);
        if (!resized && strstr(buffer_string(&seen), "WAIT") != NULL) {
            const struct winsize bigger = {.ws_row = 33, .ws_col = 105};
            CHECK(ioctl(human, TIOCSWINSZ, &bigger) == 0);
            sent_at = process_now_ms();
            resized = true;
        }
        if (waitpid(pid, &status, WNOHANG) == pid) {
            exited = true;
        }
    }
    CHECK(exited && resized && process_now_ms() - sent_at < 1000);
    if (!exited) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    buffer_free(&seen);
    close(slave);
    close(human);
}

/* macOS waits in terminal_stop until somebody has read everything that was printed. A real
   terminal always does, and here another process has to. */
static void stop_while_reading(int human, Buffer *seen)
{
    int result[2];
    if (pipe(result) != 0) {
        CHECK(false);
        return;
    }
    pid_t pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
        Buffer text = {0};
        drain_fd(human, &text, 5000);
        ssize_t count = write(result[1], buffer_string(&text), text.size);
        _exit(count == (ssize_t)text.size ? 0 : 1);
    }
    close(result[1]);
    if (pid < 0) {
        close(result[0]);       /* nobody would read */
        return;
    }
    terminal_stop();
    drain_fd(result[0], seen, 5000);
    close(result[0]);
    int status = 1;
    CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

static void test_palette_and_pty(void)
{
    int saved_in = dup(STDIN_FILENO);
    int saved_out = dup(STDOUT_FILENO);
    int human = -1;
    int slave = -1;
    CHECK(open_pty(&human, &slave, 70, 20));
    CHECK(dup2(slave, STDIN_FILENO) != -1 && dup2(slave, STDOUT_FILENO) != -1);
    close(slave);

    int width, height;
    terminal_size(&width, &height);
    CHECK(width == 70 && height == 20);
    CHECK(terminal_interactive());

    /* Palette detection with NO_COLOR, TERM, COLORTERM, WT_SESSION and Apple_Terminal. */
    process_setenv("NO_COLOR", NULL);
    process_setenv("COLORTERM", NULL);
    process_setenv("WT_SESSION", NULL);
    process_setenv("TERM_PROGRAM", NULL);
    process_setenv("TERM", "xterm-256color");
    CHECK(terminal_colors(TO_OUTPUT));
    CHECK(terminal_palette() == COLORS_256);

    process_setenv("NO_COLOR", "");
    CHECK(terminal_colors(TO_OUTPUT));
    CHECK(terminal_palette() == COLORS_256);

    process_setenv("NO_COLOR", "1");
    CHECK(!terminal_colors(TO_OUTPUT));
    CHECK(terminal_palette() == COLORS_NONE);
    process_setenv("NO_COLOR", NULL);

    process_setenv("TERM", "dumb");
    CHECK(!terminal_colors(TO_OUTPUT));
    CHECK(terminal_palette() == COLORS_NONE);

    process_setenv("TERM", "xterm-256color");
    process_setenv("TERM_PROGRAM", "Apple_Terminal");
    CHECK(terminal_palette() == COLORS_256);
    process_setenv("TERM_PROGRAM", NULL);

    process_setenv("COLORTERM", "truecolor");
    CHECK(terminal_palette() == COLORS_RGB);
    process_setenv("COLORTERM", "24bit");
    CHECK(terminal_palette() == COLORS_RGB);
    process_setenv("COLORTERM", NULL);

    process_setenv("WT_SESSION", "abc");
    CHECK(terminal_palette() == COLORS_RGB);
    process_setenv("WT_SESSION", NULL);

    static const char *const rgb_terms[] = {
        "xterm-kitty", "xterm-ghostty", "alacritty", "foot", "wezterm", "tmux-direct"
    };
    for (size_t i = 0; i < sizeof(rgb_terms) / sizeof(*rgb_terms); i++) {
        process_setenv("TERM", rgb_terms[i]);
        CHECK(terminal_palette() == COLORS_RGB);
    }

    /* OSC 52 clipboard output on POSIX (non-Apple_Terminal). */
    Buffer seen = {0};
    terminal_copy("hello 中", strlen("hello 中"));
    drain_fd(human, &seen, 50);
    CHECK_TEXT(buffer_string(&seen), "\x1b]52;c;aGVsbG8g5Lit\x07");

    /* Calling terminal_stop before terminal_start is a safe no-op. */
    terminal_stop();

    bool had_fd[64] = {false};
    for (int fd = 3; fd < 64; fd++) {
        had_fd[fd] = fcntl(fd, F_GETFD) != -1;
    }

    struct termios before, after;
    CHECK(tcgetattr(STDIN_FILENO, &before) == 0);
    CHECK(terminal_start());
    /* Any fd opened by terminal_start (the wake pipe) must be close-on-exec and non-blocking. */
    int opened = 0;
    for (int fd = 3; fd < 64; fd++) {
        int flags = fcntl(fd, F_GETFD);
        if (!had_fd[fd] && flags != -1) {
            opened++;
            CHECK((flags & FD_CLOEXEC) != 0);
            int status_flags = fcntl(fd, F_GETFL);
            CHECK(status_flags != -1 && (status_flags & O_NONBLOCK) != 0);
        }
    }
    CHECK(opened == 2);
    buffer_clear(&seen);
    drain_fd(human, &seen, 50);
    CHECK_TEXT(buffer_string(&seen), expected_enter);

    char bytes[16];
    CHECK(terminal_read(bytes, sizeof(bytes), 20) == 0);

    /* Calling terminal_wake BEFORE terminal_read(-1) wakes it immediately. */
    terminal_wake();
    uint64_t t0 = process_now_ms();
    CHECK(terminal_read(bytes, sizeof(bytes), -1) == 0);
    CHECK(process_now_ms() - t0 < 500);

    /* Every key arrives as it is: Ctrl+C is no signal, and Enter does not become a new line. */
    CHECK(write(human, "a\x03\r", 3) == 3);
    size_t length = 0;
    int count = 1;
    while (length < 3 && count > 0) {
        count = terminal_read(bytes + length, sizeof(bytes) - length, 5000);
        length += count > 0 ? (size_t)count : 0;
    }
    CHECK(length == 3 && memcmp(bytes, "a\x03\r", 3) == 0);

    /* The human sees only what the program prints, and not the keys again. */
    buffer_clear(&seen);
    terminal_write(TO_OUTPUT, "好\n", strlen("好\n"));
    drain_fd(human, &seen, 50);
    CHECK_TEXT(buffer_string(&seen), "好\r\n");

    buffer_clear(&seen);
    stop_while_reading(human, &seen);
    CHECK_TEXT(buffer_string(&seen), expected_leave);
    CHECK(tcgetattr(STDIN_FILENO, &after) == 0);
    check_termios_restored(&before, &after);

    /* Closing the master side makes terminal_read return -1 instead of spinning. */
    CHECK(terminal_start());
    close(human);
    CHECK(terminal_read(bytes, sizeof(bytes), 5000) == -1);
    terminal_stop();

    buffer_free(&seen);
    dup2(saved_in, STDIN_FILENO);
    dup2(saved_out, STDOUT_FILENO);
    close(saved_in);
    close(saved_out);
}

#endif

int main(void)
{
    test_base64();
#ifndef _WIN32
    static const EndKind ends[] = {
        END_STOP, END_RETURN, END_EXIT, END_SIGTERM, END_SIGSEGV, END_ABORT
    };
    for (size_t i = 0; i < sizeof(ends) / sizeof(*ends); i++) {
        int child_exit = 0;
        if (test_child_end(ends[i], &child_exit)) {
            return child_exit;
        }
    }
    test_sigwinch_wake();
    test_palette_and_pty();
#endif
    return check_failures != 0;
}
