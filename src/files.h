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
/* A downloaded project must not use a link to write to a file somewhere else. */
bool file_write(const char *path, const char *data, size_t size);
bool file_append(const char *path, const char *data, size_t size);
/* Replaces an existing file only after writing its whole successor in the same folder. */
bool file_replace(const char *path, const char *data, size_t size);
/* These two never replace anything, not even a link. FILE_EXISTS means that the new name is
   already taken. */
FileResult file_create(const char *path, const char *data, size_t size);
FileResult file_move(const char *from, const char *to);
void file_remove(const char *path);
bool file_is_link(const char *path);
/* Follows every link in path. Returns NULL when nothing is there. The caller frees it. */
char *file_resolve(const char *path);
/* Also succeeds when the folder is already there. */
bool folder_create(const char *path);
/* Returns the full path of an existing folder, or NULL. The caller frees it. */
char *folder_resolve(const char *path);

/* FILE_BUSY means another running program holds the lock. */
FileResult file_lock(const char *path, FileLock *lock);
void file_unlock(FileLock lock);

#endif
