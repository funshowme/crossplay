/* Files that must never replace something else. */

#include "check.h"
#include "files.h"

#include <stdlib.h>
#ifndef _WIN32
#include <dirent.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static const char *work;    /* a folder that is empty when the tests start */

static char *path_of(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", work, name);
    return path.data;
}

static void check_file(const char *path, const char *expected)
{
    Buffer text = {0};
    CHECK(file_read(path, &text) == FILE_OK);
    CHECK_TEXT(buffer_string(&text), expected);
    buffer_free(&text);
}

static bool is_missing(const char *path)
{
    Buffer text = {0};
    bool missing = file_read(path, &text) == FILE_MISSING;
    buffer_free(&text);
    return missing;
}

static void test_create(void)
{
    char *path = path_of("新 檔案.txt");
    char *folder = path_of("folder");
    char *nowhere = path_of("no-such-folder/a.txt");
    CHECK(file_create(path, "one", 3) == FILE_OK);
    check_file(path, "one");
    CHECK(file_create(path, "two", 3) == FILE_EXISTS);
    check_file(path, "one");
    CHECK(folder_create(folder));
    CHECK(file_create(folder, "two", 3) == FILE_EXISTS);
    CHECK(file_create(nowhere, "two", 3) == FILE_ERROR);
    free(path);
    free(folder);
    free(nowhere);
}

static void test_move(void)
{
    char *from = path_of("from.txt");
    char *to = path_of("到 這裡.txt");
    char *nowhere = path_of("no-such-folder/b.txt");
    CHECK(file_write(from, "first", 5));
    CHECK(file_move(from, to) == FILE_OK);
    CHECK(is_missing(from));
    check_file(to, "first");
    CHECK(file_write(from, "second", 6));
    char *folder = path_of("folder");
    CHECK(folder_create(folder) && file_move(from, folder) == FILE_EXISTS);
    free(folder);
    CHECK(file_move(from, to) == FILE_EXISTS);
    check_file(from, "second");
    check_file(to, "first");
    CHECK(file_move(from, nowhere) == FILE_ERROR);
    check_file(from, "second");
    /* When there is nothing to move, nothing may appear at the new place either. */
    file_remove(from);
    file_remove(to);
    CHECK(file_move(from, to) == FILE_ERROR);
    CHECK(is_missing(to));
    free(from);
    free(to);
    free(nowhere);
}

static void test_replace(void)
{
    char *path = path_of("換 檔.ini");
    CHECK(!file_replace(path, "new", 3));
    CHECK(is_missing(path));
    CHECK(file_create(path, "old", 3) == FILE_OK);
#ifndef _WIN32
    CHECK(chmod(path, 0640) == 0);
#endif
    CHECK(file_replace(path, "newer", 5));
    check_file(path, "newer");
#ifndef _WIN32
    struct stat info;
    CHECK(stat(path, &info) == 0 && (info.st_mode & 0777) == 0640);
#else
    /* A reader that does not share deletes keeps the temporary file from taking the name. */
    FileLock lock;
    if (file_lock(path, &lock) == FILE_OK) {
        CHECK(!file_replace(path, "other", 5));
        file_unlock(lock);
        check_file(path, "newer");
    } else {
        CHECK(false);
    }
#endif
    CHECK(file_replace(path, "", 0));
    check_file(path, "");
    CHECK(!file_replace(work, "other", 5));
    free(path);
}

#ifndef _WIN32
/* Allow the first four bytes to reach the disk and make the next write fail. */
static void test_short_write(void)
{
    char *folder = path_of("short");
    char *path = path_of("short/team.ini");
    CHECK(folder_create(folder) && file_create(path, "keep", 4) == FILE_OK);
    struct rlimit previous;
    if (getrlimit(RLIMIT_FSIZE, &previous) == 0) {
        struct rlimit small = previous;
        small.rlim_cur = 4;
        void (*handler)(int) = signal(SIGXFSZ, SIG_IGN);
        CHECK(handler != SIG_ERR);
        if (handler != SIG_ERR && setrlimit(RLIMIT_FSIZE, &small) == 0) {
            bool replaced = file_replace(path, "too long", 8);
            CHECK(setrlimit(RLIMIT_FSIZE, &previous) == 0);
            CHECK(!replaced);
        } else {
            CHECK(false);
        }
        if (handler != SIG_ERR) {
            signal(SIGXFSZ, handler);
        }
    } else {
        CHECK(false);
    }
    check_file(path, "keep");
    DIR *dir = opendir(folder);
    CHECK(dir != NULL);
    if (dir != NULL) {
        for (struct dirent *entry; (entry = readdir(dir)) != NULL;) {
            CHECK(strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0
                  || strcmp(entry->d_name, "team.ini") == 0);
        }
        closedir(dir);
    }
    free(folder);
    free(path);
}

/* A link would lead the text to a file somewhere else. */
static void test_links(void)
{
    char *target = path_of("target.txt");
    char *link = path_of("link.txt");
    char *broken = path_of("broken.txt");
    char *from = path_of("chat.txt");
    CHECK(file_write(target, "keep", 4));
    CHECK(file_write(from, "chat", 4));
    CHECK(symlink("target.txt", link) == 0);
    CHECK(symlink("nothing.txt", broken) == 0);
    CHECK(file_create(link, "bad", 3) == FILE_EXISTS);
    CHECK(file_create(broken, "bad", 3) == FILE_EXISTS);
    CHECK(file_move(from, link) == FILE_EXISTS);
    CHECK(file_move(from, broken) == FILE_EXISTS);
    CHECK(!file_write(link, "bad", 3));
    CHECK(!file_write(broken, "bad", 3));
    CHECK(!file_append(link, "bad", 3));
    CHECK(!file_replace(link, "bad", 3));
    CHECK(!file_replace(broken, "bad", 3));
    char *alias = path_of("alias");
    char *through = path_of("alias/target.txt");
    CHECK(symlink(".", alias) == 0);
    CHECK(!file_replace(through, "bad", 3));
    free(through);
    free(alias);
    CHECK(file_is_link(link) && file_is_link(broken) && !file_is_link(target));
    FileLock lock;
    CHECK(file_lock(broken, &lock) == FILE_ERROR);
    char *nothing = path_of("nothing.txt");
    CHECK(is_missing(nothing));
    free(nothing);
    /* Reading what a link leads to is fine, but not from something that never ends. */
    check_file(link, "keep");
    char *zero = path_of("zero.txt");
    Buffer text = {0};
    CHECK(symlink("/dev/zero", zero) == 0);
    CHECK(file_read(zero, &text) == FILE_ERROR && text.size == 0);
    buffer_free(&text);
    free(zero);
    check_file(target, "keep");
    check_file(from, "chat");
    free(target);
    free(link);
    free(broken);
    free(from);
}
#endif

/* test_files FOLDER */
int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    work = argv[1];
    CHECK(folder_create(work));
    test_create();
    test_move();
    test_replace();
#ifndef _WIN32
    test_short_write();
    test_links();
#endif
    return check_failures != 0;
}
