#include "terminal.h"
#include "process.h"
#include "text.h"
#include "win_utf.h"

#include <limits.h>
#include <stdio.h>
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
#ifndef ENABLE_QUICK_EDIT_MODE
#define ENABLE_QUICK_EDIT_MODE 0x0040
#endif
#ifndef ENABLE_EXTENDED_FLAGS
#define ENABLE_EXTENDED_FLAGS 0x0080
#endif

static const char enter_screen[] =
    "\x1b[?1049h\x1b[?7l\x1b[?2004h\x1b[?1000h\x1b[?1006h";
static const char leave_screen[] =
    "\x1b[?1006l\x1b[?1000l\x1b[?2004l\x1b[?1049l\x1b[?7h\x1b[0m\x1b[?25h";

static DWORD old_input;
static DWORD old_output;
static volatile LONG started;
static void *volatile wake_event;
static LPTOP_LEVEL_EXCEPTION_FILTER old_filter;
static bool atexit_done;

static char pending[4096];
static size_t pending_length;
static DWORD last_buttons;
static wchar_t first_half;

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
    if (length == 0 || length > (size_t)INT_MAX) {
        return;
    }
    int size = MultiByteToWideChar(CP_UTF8, 0, text, (int)length, NULL, 0);
    if (size <= 0) {
        return;
    }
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
    bool disabled = no_color != NULL;
    free(no_color);
    DWORD mode;
    return !disabled && GetConsoleMode(handle_of(stream), &mode)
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

/* Prints a symbol on the empty alternate screen, looks how far the cursor moved and clears it. */
static bool draws_symbols_wide(HANDLE output)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    DWORD count;
    WriteConsoleW(output, L"\r\u2500", 2, &count, NULL);
    bool wide = GetConsoleScreenBufferInfo(output, &info) && info.dwCursorPosition.X > 1;
    WriteConsoleW(output, L"\r  \r", 4, &count, NULL);
    return wide;
}

static bool restore_now(void)
{
    if (InterlockedExchange(&started, 0) == 0) {
        return false;
    }
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE output = handle_of(TO_OUTPUT);
    DWORD count;
    WriteConsoleA(output, leave_screen, (DWORD)(sizeof(leave_screen) - 1), &count, NULL);
    SetConsoleMode(input, old_input | ENABLE_EXTENDED_FLAGS);
    SetConsoleMode(output, old_output);
    return true;
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS *info)
{
    if (restore_now()) {
        SetUnhandledExceptionFilter(old_filter);
    }
    return old_filter != NULL ? old_filter(info) : EXCEPTION_CONTINUE_SEARCH;
}

static HANDLE get_wake_event(void)
{
    HANDLE event = InterlockedCompareExchangePointer(&wake_event, NULL, NULL);
    if (event != NULL) {
        return event;
    }
    HANDLE created = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (created == NULL) {
        return NULL;
    }
    HANDLE existing = InterlockedCompareExchangePointer(&wake_event, created, NULL);
    if (existing != NULL) {
        CloseHandle(created);
        return existing;
    }
    return created;
}

void terminal_wake(void)
{
    HANDLE event = get_wake_event();
    if (event != NULL) {
        SetEvent(event);
    }
}

bool terminal_start(void)
{
    if (InterlockedCompareExchange(&started, 0, 0) != 0) {
        return true;
    }
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE output = handle_of(TO_OUTPUT);
    if (!GetConsoleMode(input, &old_input) || !GetConsoleMode(output, &old_output)) {
        return false;
    }
    if (get_wake_event() == NULL) {
        return false;
    }
    if (!SetConsoleMode(output, old_output | ENABLE_PROCESSED_OUTPUT
                        | ENABLE_VIRTUAL_TERMINAL_PROCESSING | DISABLE_NEWLINE_AUTO_RETURN)) {
        return false;
    }
    DWORD mode = old_input | ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_WINDOW_INPUT
        | ENABLE_MOUSE_INPUT | ENABLE_EXTENDED_FLAGS;
    mode &= ~(DWORD)(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT | ENABLE_PROCESSED_INPUT
                     | ENABLE_QUICK_EDIT_MODE);
    if (!SetConsoleMode(input, mode)) {
        SetConsoleMode(output, old_output);
        return false;
    }
    pending_length = 0;
    last_buttons = 0;
    first_half = 0;
    DWORD count;
    WriteConsoleA(output, enter_screen, (DWORD)(sizeof(enter_screen) - 1), &count, NULL);
    text_wide_symbols(draws_symbols_wide(output));
    old_filter = SetUnhandledExceptionFilter(on_crash);
    if (!atexit_done) {
        atexit(terminal_stop);
        atexit_done = true;
    }
    InterlockedExchange(&started, 1);
    return true;
}

void terminal_stop(void)
{
    if (restore_now()) {
        SetUnhandledExceptionFilter(old_filter);
    }
}

static size_t append_bytes(char *out, size_t capacity, size_t used, const char *data, size_t length)
{
    size_t direct = used < capacity ? capacity - used : 0;
    if (direct > length) {
        direct = length;
    }
    if (direct != 0) {
        memcpy(out + used, data, direct);
        used += direct;
    }
    size_t extra = length - direct;
    if (extra != 0 && pending_length + extra <= sizeof(pending)) {
        memcpy(pending + pending_length, data + direct, extra);
        pending_length += extra;
    }
    return used;
}

/* Turns a legacy console mouse event into an SGR sequence so keys.c reads both kinds the same. */
static size_t add_mouse(char *out, size_t capacity, size_t used, const MOUSE_EVENT_RECORD *mouse)
{
    CONSOLE_SCREEN_BUFFER_INFO info;
    int left = 0;
    int top = 0;
    if (GetConsoleScreenBufferInfo(handle_of(TO_OUTPUT), &info)) {
        left = info.srWindow.Left;
        top = info.srWindow.Top;
    }
    int x = (int)mouse->dwMousePosition.X - left + 1;
    int y = (int)mouse->dwMousePosition.Y - top + 1;
    if (x < 1) {
        x = 1;
    }
    if (y < 1) {
        y = 1;
    }
    int button = -1;
    if ((mouse->dwEventFlags & MOUSE_WHEELED) != 0) {
        short delta = (short)HIWORD(mouse->dwButtonState);
        if (delta != 0) {
            button = delta > 0 ? 64 : 65;
        }
    } else {
        bool down = (mouse->dwButtonState & FROM_LEFT_1ST_BUTTON_PRESSED) != 0;
        bool was = (last_buttons & FROM_LEFT_1ST_BUTTON_PRESSED) != 0;
        last_buttons = mouse->dwButtonState;
        if (down && !was && (mouse->dwEventFlags == 0 || mouse->dwEventFlags == DOUBLE_CLICK)) {
            button = 0;
        }
    }
    if (button < 0) {
        return used;
    }
    char code[32];
    int length = snprintf(code, sizeof(code), "\x1b[<%d;%d;%dM", button, x, y);
    return length > 0 ? append_bytes(out, capacity, used, code, (size_t)length) : used;
}

static size_t add_key(char *out, size_t capacity, size_t used, const KEY_EVENT_RECORD *key)
{
    /* Characters typed as Alt and a number arrive when Alt is released. */
    if (key->uChar.UnicodeChar == 0 || (!key->bKeyDown && key->wVirtualKeyCode != VK_MENU)) {
        return used;
    }
    wchar_t unit = key->uChar.UnicodeChar;
    if (unit >= 0xd800 && unit <= 0xdbff) {
        first_half = unit;
        return used;
    }
    wchar_t text[2];
    int length = 0;
    bool second_half = unit >= 0xdc00 && unit <= 0xdfff;
    if (second_half && first_half != 0) {
        text[length++] = first_half;
    }
    /* A half without the other one is not a character. */
    if (!second_half || first_half != 0) {
        text[length++] = unit;
    }
    first_half = 0;
    if (length == 0) {
        return used;
    }
    char utf8[8];
    int count = WideCharToMultiByte(CP_UTF8, 0, text, length, utf8, (int)sizeof(utf8), NULL, NULL);
    return count > 0 ? append_bytes(out, capacity, used, utf8, (size_t)count) : used;
}

int terminal_read(char *bytes, size_t capacity, int milliseconds)
{
    if (pending_length != 0) {
        size_t take = pending_length < capacity ? pending_length : capacity;
        memcpy(bytes, pending, take);
        memmove(pending, pending + take, pending_length - take);
        pending_length -= take;
        return (int)take;
    }
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    uint64_t deadline = milliseconds > 0 ? process_now_ms() + (uint64_t)milliseconds : 0;
    for (;;) {
        DWORD wait_ms = INFINITE;
        if (milliseconds == 0) {
            wait_ms = 0;
        } else if (milliseconds > 0) {
            uint64_t now = process_now_ms();
            if (now >= deadline) {
                return 0;
            }
            wait_ms = (DWORD)(deadline - now);
        }
        HANDLE event = get_wake_event();
        DWORD result;
        if (event != NULL) {
            HANDLE handles[2] = {event, input};
            result = WaitForMultipleObjects(2, handles, FALSE, wait_ms);
            if (result == WAIT_OBJECT_0) {
                return 0;
            }
            if (result == WAIT_TIMEOUT) {
                return 0;
            }
            if (result != WAIT_OBJECT_0 + 1) {
                return -1;
            }
        } else {
            result = WaitForSingleObject(input, wait_ms);
            if (result == WAIT_TIMEOUT) {
                return 0;
            }
            if (result != WAIT_OBJECT_0) {
                return -1;
            }
        }
        INPUT_RECORD records[128];
        DWORD count = 0;
        if (!ReadConsoleInputW(input, records, 128, &count) || count == 0) {
            return -1;
        }
        size_t used = 0;
        bool resized = false;
        for (DWORD i = 0; i < count; i++) {
            if (records[i].EventType == WINDOW_BUFFER_SIZE_EVENT) {
                resized = true;
            } else if (records[i].EventType == KEY_EVENT) {
                used = add_key(bytes, capacity, used, &records[i].Event.KeyEvent);
            } else if (records[i].EventType == MOUSE_EVENT) {
                used = add_mouse(bytes, capacity, used, &records[i].Event.MouseEvent);
            }
        }
        if (used != 0) {
            if (resized && event != NULL) {
                SetEvent(event);
            }
            return (int)used;
        }
        if (resized || milliseconds == 0) {
            return 0;
        }
    }
}

void terminal_copy(const char *text, size_t length)
{
    if (length > (size_t)INT_MAX) {
        return;
    }
    int wide_len = length == 0 ? 0
        : MultiByteToWideChar(CP_UTF8, 0, text, (int)length, NULL, 0);
    if (length != 0 && wide_len <= 0) {
        return;
    }
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, ((size_t)wide_len + 1) * sizeof(wchar_t));
    if (memory == NULL) {
        return;
    }
    wchar_t *dest = GlobalLock(memory);
    if (dest == NULL) {
        GlobalFree(memory);
        return;
    }
    if (wide_len > 0) {
        MultiByteToWideChar(CP_UTF8, 0, text, (int)length, dest, wide_len);
    }
    dest[wide_len] = L'\0';
    GlobalUnlock(memory);
    if (!OpenClipboard(NULL)) {
        GlobalFree(memory);
        return;
    }
    EmptyClipboard();
    if (SetClipboardData(CF_UNICODETEXT, memory) == NULL) {
        GlobalFree(memory);
    }
    CloseClipboard();
}
