#include "files.h"
#include "win_utf.h"

#include <stdlib.h>
#include <string.h>

enum { TRIES = 20 };

/* Virus scanners and other programs often open a new file for a moment. Waits a little
   when that was the problem, and returns whether it makes sense to try once more. */
static bool try_again(int *tries)
{
    if (GetLastError() != ERROR_SHARING_VIOLATION || --*tries <= 0) {
        return false;
    }
    Sleep(25);
    return true;
}

static HANDLE open_file(const char *path, DWORD access, DWORD share, DWORD disposition, int tries)
{
    wchar_t *wide = win_to_wide(path);
    if (wide == NULL) {
        SetLastError(ERROR_INVALID_NAME);
        return INVALID_HANDLE_VALUE;
    }
    HANDLE file;
    do {
        /* A new file must not appear where a broken link leads to. */
        file = CreateFileW(wide, access, share, NULL, disposition, FILE_ATTRIBUTE_NORMAL
                           | (disposition == CREATE_NEW ? FILE_FLAG_OPEN_REPARSE_POINT : 0), NULL);
    } while (file == INVALID_HANDLE_VALUE && try_again(&tries));
    DWORD error = GetLastError();
    free(wide);
    SetLastError(error);
    return file;
}

FileResult file_read(const char *path, Buffer *text)
{
    HANDLE file = open_file(path, GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, OPEN_EXISTING,
                            TRIES);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? FILE_MISSING
                                                                             : FILE_ERROR;
    }
    char bytes[4096];
    DWORD count = 0;
    BOOL ok;
    while ((ok = ReadFile(file, bytes, sizeof(bytes), &count, NULL)) && count != 0) {
        buffer_add(text, bytes, count);
    }
    CloseHandle(file);
    return ok ? FILE_OK : FILE_ERROR;
}

static bool put(HANDLE file, const char *data, size_t size)
{
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    bool ok = size <= MAXDWORD && WriteFile(file, data, (DWORD)size, &written, NULL)
        && written == size;
    return CloseHandle(file) && ok;
}

bool file_write(const char *path, const char *data, size_t size)
{
    return put(open_file(path, GENERIC_WRITE, 0, CREATE_ALWAYS, TRIES), data, size);
}

bool file_append(const char *path, const char *data, size_t size)
{
    return put(open_file(path, FILE_APPEND_DATA, FILE_SHARE_READ, OPEN_ALWAYS, TRIES), data, size);
}

/* Says why something new could not get its name. For a folder that has it already, Windows
   may only say that the access was denied. */
static FileResult last_result(const char *path)
{
    DWORD error = GetLastError();
    bool exists = error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS;
    if (error == ERROR_ACCESS_DENIED) {
        wchar_t *wide = win_to_wide(path);
        exists = wide != NULL && GetFileAttributesW(wide) != INVALID_FILE_ATTRIBUTES;
        free(wide);
    }
    return exists ? FILE_EXISTS : FILE_ERROR;
}

FileResult file_create(const char *path, const char *data, size_t size)
{
    HANDLE file = open_file(path, GENERIC_WRITE, 0, CREATE_NEW, TRIES);
    if (file == INVALID_HANDLE_VALUE) {
        return last_result(path);
    }
    if (!put(file, data, size)) {
        file_remove(path);
        return FILE_ERROR;
    }
    return FILE_OK;
}

FileResult file_move(const char *from, const char *to)
{
    wchar_t *source = win_to_wide(from);
    wchar_t *target = win_to_wide(to);
    int tries = TRIES;
    FileResult result = FILE_ERROR;
    if (source != NULL && target != NULL) {
        bool ok;
        do {
            ok = MoveFileW(source, target);
        } while (!ok && try_again(&tries));
        result = ok ? FILE_OK : last_result(to);
    }
    free(source);
    free(target);
    return result;
}

void file_remove(const char *path)
{
    wchar_t *wide = win_to_wide(path);
    int tries = TRIES;
    while (wide != NULL && !DeleteFileW(wide) && try_again(&tries)) {
    }
    free(wide);
}

bool file_is_link(const char *path)
{
    /* Files in a cloud folder look almost like links here, so do not guess. */
    (void)path;
    return false;
}

bool folder_create(const char *path)
{
    wchar_t *wide = win_to_wide(path);
    if (wide == NULL) {
        return false;
    }
    bool ok = CreateDirectoryW(wide, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
    DWORD attributes = GetFileAttributesW(wide);
    free(wide);
    return ok && attributes != INVALID_FILE_ATTRIBUTES
        && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

char *folder_resolve(const char *path)
{
    wchar_t *wide = win_to_wide(path);
    if (wide == NULL) {
        return NULL;
    }
    char *result = NULL;
    DWORD attributes = GetFileAttributesW(wide);
    DWORD capacity = GetFullPathNameW(wide, 0, NULL, NULL);
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0
        && capacity != 0) {
        wchar_t *full = must_realloc(NULL, capacity * sizeof(*full));
        DWORD length = GetFullPathNameW(wide, capacity, full, NULL);
        if (length != 0 && length < capacity) {
            /* Keep the separator only for a drive root such as C:\ */
            while (length > 3 && (full[length - 1] == L'\\' || full[length - 1] == L'/')) {
                full[--length] = L'\0';
            }
            result = win_to_utf8(full);
        }
        free(full);
    }
    free(wide);
    return result;
}

FileResult file_lock(const char *path, FileLock *lock)
{
    /* No sharing, so a second program cannot open the file. Windows closes it if we crash. */
    HANDLE file = open_file(path, GENERIC_WRITE, 0, OPEN_ALWAYS, 1);
    if (file == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_SHARING_VIOLATION ? FILE_BUSY : FILE_ERROR;
    }
    *lock = file;
    return FILE_OK;
}

void file_unlock(FileLock lock)
{
    CloseHandle(lock);
}
