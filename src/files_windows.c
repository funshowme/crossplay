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

/* Cloud files have their own tags. If the system reports a reparse point without
   its tag, as Wine does for directory links, do not follow it. */
static bool link_tag(DWORD tag)
{
    return tag == 0 || IsReparseTagNameSurrogate(tag) != 0;
}

static bool link_name(const wchar_t *path)
{
    DWORD attributes = GetFileAttributesW(path);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        return false;
    }
    WIN32_FIND_DATAW info;
    HANDLE search = FindFirstFileW(path, &info);
    if (search == INVALID_HANDLE_VALUE) {
        return true;
    }
    FindClose(search);
    return link_tag(info.dwReserved0);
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
        if (access != GENERIC_READ && disposition != CREATE_NEW && link_name(wide)) {
            free(wide);
            SetLastError(ERROR_ACCESS_DENIED);
            return INVALID_HANDLE_VALUE;
        }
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

/* A rename keeps the permissions of the temporary file. Give it the original file's
   access list from the moment it is created. */
static bool replace(const char *path, const wchar_t *target, const char *data, size_t size)
{
    DWORD length = 0;
    GetFileSecurityW(target, DACL_SECURITY_INFORMATION, NULL, 0, &length);
    if (length == 0) {
        return false;
    }
    SECURITY_ATTRIBUTES security = {sizeof(security), must_realloc(NULL, length), FALSE};
    if (!GetFileSecurityW(target, DACL_SECURITY_INFORMATION, security.lpSecurityDescriptor,
                          length, &length)) {
        free(security.lpSecurityDescriptor);
        return false;
    }

    Buffer temp = {0};
    wchar_t *source = NULL;
    HANDLE file = INVALID_HANDLE_VALUE;
    unsigned number = 0;
    do {
        buffer_clear(&temp);
        buffer_format(&temp, "%s.%lu-%u.tmp", path, (unsigned long)GetCurrentProcessId(), ++number);
        free(source);
        source = win_to_wide(temp.data);
        if (source == NULL) {
            break;
        }
        file = CreateFileW(source, GENERIC_WRITE, 0, &security, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    } while (file == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_EXISTS);
    free(security.lpSecurityDescriptor);

    bool ok = false;
    if (file != INVALID_HANDLE_VALUE) {
        if (put(file, data, size)) {
            int tries = TRIES;
            do {
                if (link_name(target) || link_name(source)) {
                    break;
                }
                ok = MoveFileExW(source, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            } while (!ok && try_again(&tries));
        }
        if (!ok) {
            file_remove(temp.data);
        }
    }
    free(source);
    buffer_free(&temp);
    return ok;
}

bool file_replace(const char *path, const char *data, size_t size)
{
    wchar_t *target = win_to_wide(path);
    if (target == NULL) {
        return false;
    }
    DWORD attributes = GetFileAttributesW(target);
    bool ok = attributes != INVALID_FILE_ATTRIBUTES
        && !(attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY))
        && !link_name(target);
    wchar_t *name = target + wcslen(target);
    while (name > target && name[-1] != L'/' && name[-1] != L'\\') {
        name--;
    }
    if (ok && name > target + 1) {
        wchar_t slash = name[-1];
        name[-1] = L'\0';
        ok = !link_name(target);
        name[-1] = slash;
    }
    ok = ok && replace(path, target, data, size);
    free(target);
    return ok;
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
    wchar_t *wide = win_to_wide(path);
    bool link = wide != NULL && link_name(wide);
    free(wide);
    return link;
}

char *file_resolve(const char *path)
{
    wchar_t *wide = win_to_wide(path);
    if (wide == NULL) {
        return NULL;
    }
    /* This also opens folders, and files that somebody else is using. */
    HANDLE file = CreateFileW(wide, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(wide);
    if (file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    DWORD capacity = GetFinalPathNameByHandleW(file, NULL, 0, 0);
    wchar_t *full = must_realloc(NULL, ((size_t)capacity + 1) * sizeof(*full));
    DWORD length = GetFinalPathNameByHandleW(file, full, capacity + 1, 0);
    CloseHandle(file);
    char *result = length == 0 || length > capacity ? NULL : win_to_utf8(full);
    free(full);
    return result;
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

struct FolderReader {
    HANDLE search;
    WIN32_FIND_DATAW info;
    bool first;
    char *name;
};

FolderReader *folder_open(const char *project, const char *relative)
{
    Buffer path = {0};
    buffer_text(&path, project);
    for (;;) {
        if (path.size != 0 && strchr("/\\", path.data[path.size - 1]) == NULL) {
            buffer_text(&path, "\\");
        }
        if (*relative == '\0') {
            break;
        }
        size_t length = strcspn(relative, "/");
        buffer_add(&path, relative, length);
        /* The project itself may be a junction. Check only the folders inside it. */
        if (file_is_link(path.data)) {
            buffer_free(&path);
            return NULL;
        }
        relative += length + (relative[length] == '/');
    }
    buffer_text(&path, "*");
    wchar_t *wide = win_to_wide(path.data);
    buffer_free(&path);
    if (wide == NULL) {
        return NULL;
    }
    FolderReader *reader = must_realloc(NULL, sizeof(*reader));
    reader->search = FindFirstFileW(wide, &reader->info);
    DWORD error = GetLastError();
    free(wide);
    if (reader->search == INVALID_HANDLE_VALUE && error != ERROR_FILE_NOT_FOUND) {
        free(reader);
        return NULL;
    }
    reader->first = true;
    reader->name = NULL;
    return reader;
}

FileResult folder_next(FolderReader *reader, FolderEntry *entry)
{
    if (reader->search == INVALID_HANDLE_VALUE) {
        return FILE_MISSING;        /* an empty folder */
    }
    WIN32_FIND_DATAW *info = &reader->info;
    do {
        if (!reader->first && !FindNextFileW(reader->search, info)) {
            return GetLastError() == ERROR_NO_MORE_FILES ? FILE_MISSING : FILE_ERROR;
        }
        reader->first = false;
    } while (wcscmp(info->cFileName, L".") == 0 || wcscmp(info->cFileName, L"..") == 0);

    *entry = (FolderEntry){0};
    DWORD attributes = info->dwFileAttributes;
    if (!(attributes & FILE_ATTRIBUTE_DEVICE)) {
        bool link = (attributes & FILE_ATTRIBUTE_REPARSE_POINT) && link_tag(info->dwReserved0);
        free(reader->name);
        reader->name = win_to_utf8(info->cFileName);
        entry->name = reader->name;
        entry->folder = (attributes & FILE_ATTRIBUTE_DIRECTORY) && !link;
        entry->size = (uint64_t)info->nFileSizeHigh << 32 | info->nFileSizeLow;
        entry->modified = (uint64_t)info->ftLastWriteTime.dwHighDateTime << 32
            | info->ftLastWriteTime.dwLowDateTime;
    }
    return FILE_OK;
}

void folder_close(FolderReader *reader)
{
    if (reader->search != INVALID_HANDLE_VALUE) {
        FindClose(reader->search);
    }
    free(reader->name);
    free(reader);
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
