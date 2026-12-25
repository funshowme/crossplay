#include "terminal.h"
#include "process.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

static struct termios old_mode;
static bool started;

void terminal_write(int stream, const char *text, size_t length)
{
    while (length != 0) {
        ssize_t count = write(stream == TO_ERROR ? STDERR_FILENO : STDOUT_FILENO, text, length);
        if (count > 0) {
            text += count;
            length -= (size_t)count;
        } else if (count == 0 || (errno != EINTR && errno != EAGAIN)) {
            return;
        }
    }
}

bool terminal_interactive(void)
{
    return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
}

bool terminal_colors(int stream)
{
    char *no_color = process_getenv("NO_COLOR");
    free(no_color);
    const char *term = getenv("TERM");
    return no_color == NULL && term != NULL && strcmp(term, "dumb") != 0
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

bool terminal_start(void)
{
    if (tcgetattr(STDIN_FILENO, &old_mode) != 0) {
        return false;
    }
    struct termios mode = old_mode;
    mode.c_lflag &= ~(tcflag_t)(ICANON | ECHO | IEXTEN | ISIG);
    mode.c_iflag &= ~(tcflag_t)(IXON | ICRNL | INLCR | IGNCR);
    mode.c_cc[VMIN] = 1;
    mode.c_cc[VTIME] = 0;
    started = tcsetattr(STDIN_FILENO, TCSAFLUSH, &mode) == 0;
    return started;
}

void terminal_stop(void)
{
    if (started) {
        while (tcsetattr(STDIN_FILENO, TCSADRAIN, &old_mode) != 0 && errno == EINTR) {
        }
        started = false;
    }
}

int terminal_read(char *bytes, size_t capacity, unsigned milliseconds)
{
    /* Not poll, because the manual of macOS says that it does not support terminals. */
    fd_set input;
    FD_ZERO(&input);
    FD_SET(STDIN_FILENO, &input);
    struct timeval wait = {
        .tv_sec = (time_t)(milliseconds / 1000),
        .tv_usec = (suseconds_t)(milliseconds % 1000 * 1000)
    };
    int ready = select(STDIN_FILENO + 1, &input, NULL, NULL, &wait);
    if (ready == 0 || (ready < 0 && errno == EINTR)) {
        return 0;
    }
    ssize_t count = ready < 0 ? -1 : read(STDIN_FILENO, bytes, capacity);
    return count > 0 ? (int)count : count < 0 && errno == EINTR ? 0 : -1;
}
