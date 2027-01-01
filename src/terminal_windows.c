#include "terminal.h"
#include "process.h"
#include "text.h"
#include "win_utf.h"

#include <stdlib.h>
#include <string.h>

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#ifndef DISABLE_NEWLINE_AUTO_RETURN
#define DISABLE_NEWLINE_AUTO_RETURN 0x0008
#endif
#ifndef ENABLE_VIRTUAL_TERMINAL_INPUT
#define ENABLE_VIRTUAL_TERMINAL_INPUT 0x0200
#endif

static DWORD old_input;
static DWORD old_output;
static bool started;

static HANDLE handle_of(int stream)
{
    return GetStdHandle(stream == TO_ERROR ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
}

void terminal_write(int stream, const char *text, size_t length)
{
    HANDLE output = handle_of(stream);
    DWORD mode;
    DWORD count;
    if (!GetConsoleMode(output, &mode)) {
        while (length != 0 && WriteFile(output, text, length > 65536 ? 65536 : (DWORD)length,
                                        &count, NULL) && count != 0) {
            text += count;
            length -= count;
        }
        return;
    }
    if (length == 0) {
        return;
    }
    int size = MultiByteToWideChar(CP_UTF8, 0, text, (int)length, NULL, 0);
    wchar_t *wide = must_realloc(NULL, (size_t)size * sizeof(*wide));
    MultiByteToWideChar(CP_UTF8, 0, text, (int)length, wide, size);
    for (int done = 0; done < size;) {
        int part = size - done > 8000 ? 8000 : size - done;
        /* Do not cut a character that needs two units in half. */
        part -= part > 1 && wide[done + part - 1] >= 0xd800 && wide[done + part - 1] <= 0xdbff;
        if (!WriteConsoleW(output, wide + done, (DWORD)part, &count, NULL) || count == 0) {
            break;
        }
        done += (int)count;
    }
    free(wide);
}

bool terminal_interactive(void)
{
    DWORD mode;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode)
        && GetConsoleMode(handle_of(TO_OUTPUT), &mode);
}

bool terminal_colors(int stream)
{
    char *no_color = process_getenv("NO_COLOR");
    free(no_color);
    DWORD mode;
    return no_color == NULL && GetConsoleMode(handle_of(stream), &mode)
        && SetConsoleMode(handle_of(stream), mode | ENABLE_PROCESSED_OUTPUT
                          | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

void terminal_size(int *width, int *height)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    *width = 80;
    *height = 24;
    if (GetConsoleScreenBufferInfo(handle_of(TO_OUTPUT), &info)) {
        *width = info.srWindow.Right - info.srWindow.Left + 1;
        *height = info.srWindow.Bottom - info.srWindow.Top + 1;
    }
}

bool terminal_ask(const char *question, Buffer *answer)
{
    terminal_write(TO_OUTPUT, question, strlen(question));
    wchar_t line[512];
    DWORD count;
    if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), line, 511, &count, NULL) || count == 0) {
        return false;
    }
    line[count] = L'\0';
    line[wcscspn(line, L"\r\n")] = L'\0';
    char *text = win_to_utf8(line);
    if (text == NULL) {
        return false;
    }
    buffer_text(answer, text);
    free(text);
    return true;
}

/* Prints a symbol, looks how far the cursor moved and removes the symbol again. */
static bool draws_symbols_wide(HANDLE output)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    DWORD count;
    WriteConsoleW(output, L"\r\u2500", 2, &count, NULL);
    bool wide = GetConsoleScreenBufferInfo(output, &info) && info.dwCursorPosition.X > 1;
    WriteConsoleW(output, L"\r  \r", 4, &count, NULL);
    return wide;
}

bool terminal_start(void)
{
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE output = handle_of(TO_OUTPUT);
    if (!GetConsoleMode(input, &old_input) || !GetConsoleMode(output, &old_output)
        || !SetConsoleMode(output, old_output | ENABLE_PROCESSED_OUTPUT
                           | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN)) {
        return false;
    }
    DWORD mode = old_input | ENABLE_VIRTUAL_TERMINAL_INPUT;
    mode &= ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT
                     | ENABLE_MOUSE_INPUT);
    if (!SetConsoleMode(input, mode)) {
        SetConsoleMode(output, old_output);
        return false;
    }
    text_wide_symbols(draws_symbols_wide(output));
    started = true;
    return true;
}

void terminal_stop(void)
{
    if (started) {
        SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), old_input);
        SetConsoleMode(handle_of(TO_OUTPUT), old_output);
        started = false;
    }
}

int terminal_read(char *bytes, size_t capacity, unsigned milliseconds)
{
    static wchar_t first_half;
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    if (WaitForSingleObject(input, milliseconds) != WAIT_OBJECT_0) {
        return 0;
    }
    INPUT_RECORD records[128];
    DWORD count;
    /* A UTF-16 unit never needs more than three bytes. */
    DWORD most = capacity / 3 < 128 ? (DWORD)(capacity / 3) : 128;
    if (!ReadConsoleInputW(input, records, most, &count)) {
        return -1;
    }
    wchar_t text[130];
    int length = 0;
    for (DWORD i = 0; i < count; i++) {
        const KEY_EVENT_RECORD *key = &records[i].Event.KeyEvent;
        /* Characters typed as Alt and a number arrive when Alt is released. */
        if (records[i].EventType != KEY_EVENT || key->uChar.UnicodeChar == 0
            || (!key->bKeyDown && key->wVirtualKeyCode != VK_MENU)) {
            continue;
        }
        wchar_t unit = key->uChar.UnicodeChar;
        if (unit >= 0xd800 && unit <= 0xdbff) {
            first_half = unit;
            continue;
        }
        bool second_half = unit >= 0xdc00 && unit <= 0xdfff;
        if (second_half && first_half != 0) {
            text[length++] = first_half;
        }
        /* A half without the other one is not a character. */
        if (!second_half || first_half != 0) {
            text[length++] = unit;
        }
        first_half = 0;
    }
    return length == 0 ? 0 : WideCharToMultiByte(CP_UTF8, 0, text, length, bytes, (int)capacity,
                                                 NULL, NULL);
}
