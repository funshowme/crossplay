/* What the project looks like before and after a command, with real folders and files. */

#include "check.h"
#include "ai.h"
#include "files.h"
#include "watch.h"

#include <stdlib.h>
#ifdef _WIN32
#include "win_utf.h"
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

static const char *work;
static char *project;

static char *path_of(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", project, name);
    return path.data;
}

static void choose(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", work, name);
    free(project);
    project = path.data;
    CHECK(folder_create(project));
}

static void folder(const char *name)
{
    char *path = path_of(name);
    CHECK(folder_create(path));
    free(path);
}

static void put(const char *name, const char *text)
{
    char *path = path_of(name);
    CHECK(file_write(path, text, strlen(text)));
    free(path);
}

/* Give the file an old date, also when it was just copied into the project.
   tenths is how many tenths of a second. */
static void set_time(const char *name, unsigned tenths)
{
    char *path = path_of(name);
#ifdef _WIN32
    wchar_t *wide = win_to_wide(path);
    HANDLE file = CreateFileW(wide, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, NULL);
    FILETIME modified = {tenths * 1000000, 30000000};
    CHECK(file != INVALID_HANDLE_VALUE && SetFileTime(file, NULL, NULL, &modified));
    CloseHandle(file);
    free(wide);
#else
    struct timespec times[] = {{1000000000, 0}, {1000000000, (long)tenths * 100000000}};
    CHECK(utimensat(AT_FDCWD, path, times, 0) == 0);
#endif
    free(path);
}

static void make_files(const char *prefix, int count)
{
    for (int i = 0; i < count; i++) {
        Buffer name = {0};
        buffer_format(&name, "%s%03d", prefix, i);
        put(name.data, "a");
        buffer_free(&name);
    }
}

static void finish(Watch *watch, unsigned slice)
{
    while (!watch_step(watch, slice)) {
        CHECK(watch_busy(watch));
    }
    CHECK(!watch_busy(watch));
}

static Watch before(void)
{
    Watch watch;
    watch_start(&watch, project);
    finish(&watch, 2000);
    CHECK(watch.walk != NULL);
    return watch;
}

static void compare(Watch *watch, List *changed, unsigned slice)
{
    watch_compare(watch, changed);
    finish(watch, slice);
    watch_free(watch);
}

static void expect(const List *changed, const char *expected)
{
    Buffer names = {0};
    for (size_t i = 0; i < changed->count; i++) {
        buffer_format(&names, "%s%s", i == 0 ? "" : "|", changed->items[i]);
    }
    CHECK_TEXT(buffer_string(&names), expected);
    buffer_free(&names);
}

static void after(Watch *watch, const char *expected)
{
    List changed = {0};
    compare(watch, &changed, 2000);
    expect(&changed, expected);
    list_free(&changed);
}

static void test_changes(void)
{
    choose("changes");
    put("same", "one");
    put("before", "name");
    put("gone", "bye");
    put("edited", "one");
    set_time("edited", 1);
    put("precise", "small");
    set_time("precise", 1);
    Watch watch = before();
    put("edited", "two lines\nhere");
    set_time("edited", 1);    /* different size, same time */
    put("copied", "old");
    set_time("copied", 1);
    set_time("precise", 2);    /* same second, different time */
    char *from = path_of("before");
    char *to = path_of("after");
    char *gone = path_of("gone");
    CHECK(file_move(from, to) == FILE_OK);
    file_remove(gone);
    free(from);
    free(to);
    free(gone);
    after(&watch, "after|copied|edited|precise");

    watch = before();
    after(&watch, "");
}

static void test_names(void)
{
    choose("names");
    Watch watch = before();
    folder("資 料");
    put("資 料/有 空格.txt", "hello");
    put("a.c", "one");
    put("b.c", "two");
#ifndef _WIN32
    put("new\nline", "three");
    put("bad\x01\x1b[31mname", "four");
#ifndef __APPLE__
    put("x\xff.txt", "five");
#endif
#endif
    Reply reply = {.folder = project};
    reply_changed(&reply, "./a.c", TOOL_DONE);
    reply_changed(&reply, "a.c", TOOL_DONE);
#ifdef _WIN32
    reply_changed(&reply, ".\\A.C", TOOL_DONE);
#endif
    char *absolute = path_of("b.c");
    reply_changed(&reply, absolute, TOOL_DONE);
    free(absolute);
    CHECK(reply.changed.count == 2);
    compare(&watch, &reply.changed, 0);
#ifdef _WIN32
    expect(&reply.changed, "a.c|b.c|資 料/有 空格.txt");
#elif defined(__APPLE__)
    expect(&reply.changed, "a.c|b.c|badname|new line|資 料/有 空格.txt");
#else
    expect(&reply.changed, "a.c|b.c|badname|new line|x\xef\xbf\xbd.txt|資 料/有 空格.txt");
#endif
    reply_free(&reply);

    choose("leading-dot");
    watch = before();
    put("a.c", "new");
    List changed = {0};
    list_add(&changed, "./a.c");
    compare(&watch, &changed, 0);
    expect(&changed, "./a.c");
    list_free(&changed);
#ifndef _WIN32
    watch = before();
    put(" \n ", "new");
    after(&watch, "\xef\xbf\xbd");

    /* A folder with such a name must not look like the root of the disk. */
    choose("odd-folders");
    watch = before();
    folder("\x1b[31m");
    make_files("\x1b[31m/", 11);
    folder("  ");
    put("  /file", "new");
    after(&watch, "\xef\xbf\xbd/|\xef\xbf\xbd/file");
#endif
}

#ifdef _WIN32
/* Keep the path of the test folder out of the command line. */
static bool junction(wchar_t *command, const char *name)
{
    wchar_t *cwd = win_to_wide(work);
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION child;
    DWORD code = 1;
    if (cwd != NULL && CreateProcessW(NULL, command, NULL, NULL, FALSE, 0, NULL, cwd,
                                      &startup, &child)) {
        WaitForSingleObject(child.hProcess, INFINITE);
        GetExitCodeProcess(child.hProcess, &code);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
    }
    free(cwd);
    if (code != 0) {
        fprintf(stderr, "Skipping %s junction test: cmd /c mklink /J failed.\n", name);
    }
    return code == 0;
}

static void test_links(void)
{
    choose("links");
    folder("sub");
    folder("../outside");
    wchar_t root[] = L"cmd /c mklink /J project links";
    if (junction(root, "project")) {
        choose("project");
        CHECK(file_is_link(project));
        Watch watch = before();
        put("sub/new", "inside");
        after(&watch, "sub/new");
        choose("links");
    }

    Watch watch = before();
    wchar_t inner[] = L"cmd /c mklink /J links\\away outside";
    if (junction(inner, "nested")) {
        put("../outside/new", "outside");
        after(&watch, "away");    /* the junction itself, never its contents */
        FolderReader *reader = folder_open(project, "away");
        CHECK(reader == NULL);
        if (reader != NULL) {
            folder_close(reader);
        }
    } else {
        watch_free(&watch);
    }
}
#else
static void make_link(const char *name, const char *target)
{
    char *path = path_of(name);
    CHECK(symlink(target, path) == 0);
    free(path);
}

static void test_links(void)
{
    choose("links");
    folder("../outside");
    make_link("existing", "../outside");
    Watch watch = before();
    put("../outside/new", "not in this project");
    make_link("another", "../outside");
    make_link("loop", ".");
    make_link("broken", "missing");
    make_link("target", "../outside");    /* a file even though a folder would be grouped */
    char *pipe = path_of("pipe");
    CHECK(mkfifo(pipe, 0600) == 0);
    free(pipe);
    after(&watch, "another|broken|loop|target");

    /* The names of the child folders can wait for a later step. Even a parent we
       have read already could be a link by the time we open its child. */
    choose("swapped");
    folder("parent");
    folder("parent/child");
    folder("../outside/child");
    put("../outside/child/secret", "outside");
    watch = before();
    List changed = {0};
    watch_compare(&watch, &changed);
    while (watch.entries < 2 && !watch_step(&watch, 0)) {
    }
    CHECK(watch.entries == 2 && watch_busy(&watch));
    char *parent = path_of("parent");
    char *old = path_of("../old-parent");
    CHECK(rename(parent, old) == 0);
    make_link("parent", "../outside");
    finish(&watch, 0);
    expect(&changed, "");
    list_free(&changed);
    watch_free(&watch);
    free(old);
    free(parent);
}

static void test_unreadable(void)
{
    choose("unreadable");
    folder("closed");
    put("closed/a", "a");
    char *path = path_of("closed");
    CHECK(chmod(path, 0) == 0);
    Watch watch = before();
    CHECK(chmod(path, 0700) == 0);
    put("open", "yes");
    after(&watch, "open");
    watch = before();
    CHECK(chmod(path, 0) == 0);
    put("open", "yes again");
    after(&watch, "open");
    CHECK(chmod(path, 0700) == 0);
    free(path);

    /* A folder vanished after we saw its name. If it comes back, we cannot say
       that all the files inside it are new. This also works as root. */
    choose("gone");
    folder("gone");
    watch_start(&watch, project);
    CHECK(!watch_step(&watch, 0) && watch.entries == 1);
    path = path_of("gone");
    CHECK(rmdir(path) == 0);
    free(path);
    finish(&watch, 0);
    folder("gone");
    put("gone/back", "old");
    put("new", "ok");
    after(&watch, "new");
}

static void test_deep(void)
{
    choose("deep");
    Buffer path = {0};
    for (int i = 0; i < 80; i++) {
        buffer_text(&path, "d");
        folder(path.data);
        buffer_text(&path, "/");
    }
    Watch watch = before();
    buffer_text(&path, "file");
    put(path.data, "a");
    after(&watch, path.data);
    buffer_free(&path);
}
#endif

static void test_skipped(void)
{
    choose("skipped");
    Watch watch = before();
    static const char *const hidden[] = {
        ".git", ".crossplay", "__pycache__", ".pytest_cache", ".mypy_cache", ".ruff_cache",
        ".cache", NULL
    };
    folder("sub");
    for (size_t i = 0; hidden[i] != NULL; i++) {
        Buffer path = {0};
        buffer_format(&path, "sub/%s", hidden[i]);
        folder(path.data);
        buffer_text(&path, "/file");
        put(path.data, "skip");
        buffer_free(&path);
    }
    put(".git", "worktree");
    put(".DS_Store", "skip");
    put("sub/.DS_Store", "skip");
    put("sub/.gitignore", "keep");
    put("sub/.cache.txt", "keep");
    after(&watch, "sub/.cache.txt|sub/.gitignore");
}

static void test_shallow(void)
{
    choose("shallow");
    static const char *const shallow[] = {
        "node_modules", ".venv", "venv", "target", ".next", ".nuxt", ".gradle", "Pods", NULL
    };
    folder("lib");
    folder("lib/venv");
    put("lib/venv/file", "one");
    set_time("lib/venv", 1);
    folder("lib/target");
    set_time("lib/target", 1);
    Watch watch = before();
    CHECK(watch.entries == 3);
    put("lib/venv/file", "longer");
    set_time("lib/venv", 1);
    set_time("lib/target", 2);
    for (size_t i = 0; shallow[i] != NULL; i++) {
        folder(shallow[i]);
    }
    after(&watch, ".gradle/|.next/|.nuxt/|.venv/|Pods/|lib/target/|node_modules/|target/|venv/");
}

static void test_together(void)
{
    choose("together");
    static const char *const groups[] = {
        "build", "dist", "out", "obj", "coverage", "build-linux", "cmake-build-debug", NULL
    };
    for (size_t i = 0; groups[i] != NULL; i++) {
        folder(groups[i]);
    }
    Watch watch = before();
    for (size_t i = 0; groups[i] != NULL; i++) {
        Buffer path = {0};
        buffer_format(&path, "%s/deep", groups[i]);
        folder(path.data);
        buffer_text(&path, "/file");
        put(path.data, "first");
        buffer_free(&path);
    }
    folder("building");
    put("building/file", "second");
    after(&watch, "build-linux/|build/|building/file|cmake-build-debug/|coverage/|dist/|obj/|out/");

    watch = before();
    put("build/deep/file", "third time");
    put("out/deep/file", "a tool made this one");
    List changed = {0};
    list_add(&changed, "out/deep/file");
    compare(&watch, &changed, 0);
    expect(&changed, "build/|out/deep/file");
    list_free(&changed);
}

static void test_counts(void)
{
    choose("counts");
    Watch watch = before();
    folder("a");
    folder("a/b");
    folder("c");
    make_files("a/b/", 11);
    make_files("a/", 9);   /* ten together with b/ */
    make_files("c/", 11);
    after(&watch, "a/000|a/001|a/002|a/003|a/004|a/005|a/006|a/007|a/008|a/b/|c/");

    /* Files named by tools stay on their own and do not count towards either limit. */
    choose("tools");
    watch = before();
    folder("a");
    make_files("a/", 11);
    make_files("z", 11);
    Reply reply = {0};
    reply_changed(&reply, "./z002", TOOL_DONE);
    reply_changed(&reply, "./a/008", TOOL_DONE);
    compare(&watch, &reply.changed, 0);
    CHECK(reply.changed.count == 22 && list_has(&reply.changed, "a/008")
          && list_has(&reply.changed, "z002") && !list_has(&reply.changed, "a/"));
    reply_free(&reply);

    choose("top");
    watch = before();
    folder("b");
    folder("a");
    make_files("b/", 10);
    make_files("a/", 10);
    put("file", "keep");
    after(&watch, "a/|b/|file");

    choose("many");
    watch = before();
    folder("dir");
    put("dir/file", "a");
    make_files("root", 20);
    after(&watch, "./|dir/");

    choose("many-folders");
    watch = before();
    for (int i = 0; i < 21; i++) {
        Buffer name = {0};
        buffer_format(&name, "%d", i);
        folder(name.data);
        buffer_text(&name, "/a");
        put(name.data, "a");
        buffer_free(&name);
    }
    after(&watch, "./");
}

/* Pretend the previous steps have nearly used up the budget. The result cannot depend
   on how quickly this computer reads the folder. */
static void test_limits(void)
{
    choose("limits");
    put("a", "a");
    put("b", "b");
    for (int pass = 1; pass <= 2; pass++) {
        for (int by_time = 0; by_time <= 1; by_time++) {
            Watch watch;
            List changed = {0};
            list_add(&changed, "by-tool");
            watch_start(&watch, project);
            if (pass == 2) {
                finish(&watch, 0);
                make_files(by_time ? "second" : "first", 3);
                watch_compare(&watch, &changed);
            }
            CHECK(!watch_step(&watch, 0));
            if (by_time) {
                watch.elapsed = 2000;
            } else {
                watch.entries = 100000;
            }
            finish(&watch, 0);
            CHECK(watch.walk == NULL);
            if (pass == 1) {
                put("later", "added");
                watch_compare(&watch, &changed);
                CHECK(!watch_busy(&watch));
            }
            expect(&changed, "by-tool");
            list_free(&changed);
            watch_free(&watch);
        }
    }
}

static void test_steps(void)
{
    choose("steps");
    make_files("file", 600);
    folder("sub");
    put("sub/old", "a");
    Watch all = before();
    Watch parts;
    watch_start(&parts, project);
    CHECK(!watch_step(&parts, 0) && parts.entries == 1);
    finish(&parts, 0);
    CHECK(parts.entries == 602 && parts.entries == all.entries);
    put("file599", "more");
    put("sub/old", "changed");
    put("sub/new", "first");
    put("file000", "bigger");
    List one = {0};
    List many = {0};
    compare(&all, &one, 2000);
    compare(&parts, &many, 0);
    expect(&one, "file000|file599|sub/new|sub/old");
    expect(&many, "file000|file599|sub/new|sub/old");
    list_free(&one);
    list_free(&many);

    /* Leaving in the middle of either walk must close the reader too. */
    watch_start(&parts, project);
    CHECK(!watch_step(&parts, 0));
    watch_free(&parts);
    parts = before();
    watch_compare(&parts, &many);
    CHECK(!watch_step(&parts, 0));
    watch_free(&parts);
    CHECK(many.count == 0);
}

/* test_watch FOLDER */
int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    work = argv[1];
    CHECK(folder_create(work));
    test_changes();
    test_names();
    test_links();
#ifndef _WIN32
    test_unreadable();
    test_deep();
#endif
    test_skipped();
    test_shallow();
    test_together();
    test_counts();
    test_limits();
    test_steps();
    free(project);
    return check_failures != 0;
}
