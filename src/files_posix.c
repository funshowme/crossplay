#include "files.h"

#include <dirent.h>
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

static bool write_all(int file, const char *data, size_t size)
{
    size_t done = 0;
    while (done < size) {
        ssize_t count = write(file, data + done, size - done);
        if (count > 0) {
            done += (size_t)count;
        } else if (count == 0 || errno != EINTR) {
            break;
        }
    }
    return done == size;
}

static bool put(int file, const char *data, size_t size)
{
    if (file < 0) {
        return false;
    }
    bool ok = write_all(file, data, size);
    return close(file) == 0 && ok;
}

bool file_write(const char *path, const char *data, size_t size)
{
    return put(open_new(path, O_TRUNC | O_NOFOLLOW), data, size);
}

bool file_append(const char *path, const char *data, size_t size)
{
    return put(open_new(path, O_APPEND | O_NOFOLLOW), data, size);
}

/* Keep the folder open until the rename, so even a change of its name cannot send the
   temporary file or the cleanup through a link. */
static bool replace_in(int folder, const char *name, const char *data, size_t size)
{
    struct stat before;
    if (fstatat(folder, name, &before, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(before.st_mode)) {
        return false;
    }
    char temp[64];
    int file;
    unsigned number = 0;
    do {
        snprintf(temp, sizeof(temp), ".crossplay-%lu-%u.tmp", (unsigned long)getpid(), ++number);
        file = openat(folder, temp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    } while (file < 0 && errno == EEXIST);
    if (file < 0) {
        return false;
    }
    bool ok = write_all(file, data, size) && fchmod(file, before.st_mode & 07777) == 0
        && fsync(file) == 0;
    struct stat now;
    if (close(file) == 0 && ok && fstatat(folder, name, &now, AT_SYMLINK_NOFOLLOW) == 0
        && now.st_dev == before.st_dev && now.st_ino == before.st_ino
        && renameat(folder, temp, folder, name) == 0) {
        return true;
    }
    unlinkat(folder, temp, 0);
    return false;
}

bool file_replace(const char *path, const char *data, size_t size)
{
    const char *slash = strrchr(path, '/');
    char *parent = slash == NULL ? copy_text(".")
        : copy_bytes(path, slash == path ? 1 : (size_t)(slash - path));
    int folder = open(parent, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    free(parent);
    if (folder < 0) {
        return false;
    }
    bool ok = replace_in(folder, slash == NULL ? path : slash + 1, data, size);
    close(folder);
    return ok;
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

char *file_resolve(const char *path)
{
    return realpath(path, NULL);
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

struct FolderReader {
    DIR *dir;
};

FolderReader *folder_open(const char *project, const char *relative)
{
    int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    int file = open(project, flags);
    /* O_NOFOLLOW protects only the last part of a path. */
    while (file >= 0 && *relative != '\0') {
        size_t length = strcspn(relative, "/");
        char *name = copy_bytes(relative, length);
        int next = openat(file, name, flags);
        free(name);
        close(file);
        file = next;
        relative += length + (relative[length] == '/');
    }
    if (file < 0) {
        return NULL;
    }
    DIR *dir = fdopendir(file);
    if (dir == NULL) {
        close(file);
        return NULL;
    }
    FolderReader *reader = must_realloc(NULL, sizeof(*reader));
    reader->dir = dir;
    return reader;
}

FileResult folder_next(FolderReader *reader, FolderEntry *entry)
{
    struct dirent *item;
    do {
        errno = 0;
        item = readdir(reader->dir);
        if (item == NULL) {
            return errno == 0 ? FILE_MISSING : FILE_ERROR;
        }
    } while (strcmp(item->d_name, ".") == 0 || strcmp(item->d_name, "..") == 0);

    *entry = (FolderEntry){0};
    struct stat info;
    if (fstatat(dirfd(reader->dir), item->d_name, &info, AT_SYMLINK_NOFOLLOW) != 0) {
        /* Someone may have removed it between readdir and fstatat. */
        return errno == EACCES ? FILE_ERROR : FILE_OK;
    }
    if (S_ISREG(info.st_mode) || S_ISLNK(info.st_mode) || S_ISDIR(info.st_mode)) {
        entry->name = item->d_name;
        entry->folder = S_ISDIR(info.st_mode);
        entry->size = (uint64_t)info.st_size;
#ifdef __APPLE__
        struct timespec modified = info.st_mtimespec;
#else
        struct timespec modified = info.st_mtim;
#endif
        entry->modified = (uint64_t)modified.tv_sec * 1000000000 + (uint64_t)modified.tv_nsec;
    }
    return FILE_OK;
}

void folder_close(FolderReader *reader)
{
    closedir(reader->dir);
    free(reader);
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
