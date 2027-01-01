#include "files.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

FileResult file_read(const char *path, Buffer *text)
{
    /* Something like /dev/zero never ends, and a pipe may never have a writer. */
    int file = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (file < 0) {
        return errno == ENOENT || errno == ENOTDIR ? FILE_MISSING : FILE_ERROR;
    }
    struct stat info;
    if (fstat(file, &info) != 0 || !S_ISREG(info.st_mode)) {
        close(file);
        return FILE_ERROR;
    }
    char bytes[4096];
    ssize_t count;
    while ((count = read(file, bytes, sizeof(bytes))) != 0) {
        if (count > 0) {
            buffer_add(text, bytes, (size_t)count);
        } else if (errno != EINTR) {
            break;
        }
    }
    close(file);
    return count == 0 ? FILE_OK : FILE_ERROR;
}

static int open_new(const char *path, int flags)
{
    /* Conversations are private, so only the owner may read them. */
    return open(path, O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0600);
}

static bool put(int file, const char *data, size_t size)
{
    if (file < 0) {
        return false;
    }
    size_t done = 0;
    while (done < size) {
        ssize_t count = write(file, data + done, size - done);
        if (count > 0) {
            done += (size_t)count;
        } else if (count == 0 || errno != EINTR) {
            break;
        }
    }
    return close(file) == 0 && done == size;
}

bool file_write(const char *path, const char *data, size_t size)
{
    return put(open_new(path, O_TRUNC | O_NOFOLLOW), data, size);
}

bool file_append(const char *path, const char *data, size_t size)
{
    return put(open_new(path, O_APPEND), data, size);
}

FileResult file_create(const char *path, const char *data, size_t size)
{
    int file = open_new(path, O_EXCL);
    if (file < 0) {
        return errno == EEXIST ? FILE_EXISTS : FILE_ERROR;
    }
    if (!put(file, data, size)) {
        unlink(path);
        return FILE_ERROR;
    }
    return FILE_OK;
}

FileResult file_move(const char *from, const char *to)
{
    /* rename replaces what is there, so first take the name with an empty file. */
    FileResult result = file_create(to, "", 0);
    if (result == FILE_OK && rename(from, to) != 0) {
        unlink(to);
        result = FILE_ERROR;
    }
    return result;
}

void file_remove(const char *path)
{
    unlink(path);
}

bool file_is_link(const char *path)
{
    struct stat info;
    return lstat(path, &info) == 0 && S_ISLNK(info.st_mode);
}

bool folder_create(const char *path)
{
    struct stat info;
    return (mkdir(path, 0700) == 0 || errno == EEXIST) && stat(path, &info) == 0
        && S_ISDIR(info.st_mode);
}

char *folder_resolve(const char *path)
{
    struct stat info;
    return stat(path, &info) == 0 && S_ISDIR(info.st_mode) ? realpath(path, NULL) : NULL;
}

FileResult file_lock(const char *path, FileLock *lock)
{
    int file = open_new(path, O_NOFOLLOW);
    if (file < 0) {
        return FILE_ERROR;
    }
    /* The system drops the lock if we crash, so it can never be left behind. */
    if (flock(file, LOCK_EX | LOCK_NB) == -1) {
        FileResult result = errno == EWOULDBLOCK ? FILE_BUSY : FILE_ERROR;
        close(file);
        return result;
    }
    *lock = file;
    return FILE_OK;
}

void file_unlock(FileLock lock)
{
    close(lock);
}
