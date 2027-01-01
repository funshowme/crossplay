#ifndef CROSSPLAY_FILES_H
#define CROSSPLAY_FILES_H

#include "buffer.h"

#include <stdbool.h>

#ifdef _WIN32
#include <windows.h>
typedef HANDLE FileLock;
#else
typedef int FileLock;
#endif

typedef enum { FILE_OK, FILE_MISSING, FILE_EXISTS, FILE_BUSY, FILE_ERROR } FileResult;

/* All paths are UTF-8. "/" works as a separator on every platform. */
FileResult file_read(const char *path, Buffer *text);
/* Refuses to write through a link on Linux and macOS, because a downloaded project could use
   one to replace a file somewhere else. */
bool file_write(const char *path, const char *data, size_t size);
bool file_append(const char *path, const char *data, size_t size);
/* These two never replace anything, not even a link. FILE_EXISTS means that the new name is
   already taken. */
FileResult file_create(const char *path, const char *data, size_t size);
FileResult file_move(const char *from, const char *to);
void file_remove(const char *path);
/* Always false on Windows, where only few people can make links. */
bool file_is_link(const char *path);
/* Also succeeds when the folder is already there. */
bool folder_create(const char *path);
/* Returns the full path of an existing folder, or NULL. The caller frees it. */
char *folder_resolve(const char *path);

/* FILE_BUSY means another running program holds the lock. */
FileResult file_lock(const char *path, FileLock *lock);
void file_unlock(FileLock lock);

#endif
