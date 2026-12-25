/* Checks terminal_posix.c in a real pseudo terminal. This test plays both sides: the human
   who types, and the program that reads. */

#include "check.h"
#include "terminal.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

int main(void)
{
    int human = posix_openpt(O_RDWR | O_NOCTTY);
    if (human < 0 || grantpt(human) != 0 || unlockpt(human) != 0) {
        fprintf(stderr, "This system has no pseudo terminals.\n");
        return 1;
    }
    int program = open(ptsname(human), O_RDWR | O_NOCTTY);
    CHECK(program >= 0);
    const struct winsize size = {.ws_row = 20, .ws_col = 70};
    CHECK(ioctl(human, TIOCSWINSZ, &size) == 0);
    CHECK(dup2(program, STDIN_FILENO) != -1 && dup2(program, STDOUT_FILENO) != -1);
    close(program);

    int width, height;
    terminal_size(&width, &height);
    CHECK(width == 70 && height == 20);
    CHECK(terminal_interactive());

    struct termios before, after;
    CHECK(tcgetattr(STDIN_FILENO, &before) == 0);
    CHECK(terminal_start());
    char bytes[16];
    CHECK(terminal_read(bytes, sizeof(bytes), 20) == 0);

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
    terminal_write(TO_OUTPUT, "好\n", strlen("好\n"));
    char seen[16] = "";
    CHECK(read(human, seen, sizeof(seen) - 1) > 0);
    CHECK_TEXT(seen, "好\r\n");

    terminal_stop();
    CHECK(tcgetattr(STDIN_FILENO, &after) == 0);
    CHECK(before.c_iflag == after.c_iflag);
    CHECK(before.c_oflag == after.c_oflag);
    /* Only what terminal_start changes. macOS adds a mark of its own here (PENDIN), because
       text may have been typed in the meantime. */
    const tcflag_t changed = ICANON | ECHO | IEXTEN | ISIG;
    CHECK((before.c_lflag & changed) == (after.c_lflag & changed));

    CHECK(terminal_start());
    close(human);
    CHECK(terminal_read(bytes, sizeof(bytes), 5000) == -1);
    return check_failures != 0;
}
