/* Checks on every computer how Crossplay understands the paths of Windows. The disk is not real. */

#include "check.h"
#include "files.h"
#include "text.h"

#include <stdbool.h>
#include <string.h>

/* These rules are not public, so this is a copy of them that sees the disk below. */
static char *disk_resolve(const char *path);
static bool disk_is_link(const char *path);
#define file_resolve disk_resolve
#define file_is_link disk_is_link
#include "../src/acp.c"

/* What is there, and the name that Windows gives it. Z: is a folder on another computer, and S:
   is a folder on C:. */
static const struct {
    const char *path;
    const char *real;
} disk[] = {
    {"C:\\", "\\\\?\\C:\\"}, {"C:\\proj", "\\\\?\\C:\\proj"},
    {"C:\\proj\\src", "\\\\?\\C:\\proj\\src"}, {"C:\\proj\\out", "\\\\?\\D:\\other"},
    {"C:\\alias", "\\\\?\\C:\\proj"}, {"\\\\?\\C:\\proj", "\\\\?\\C:\\proj"},
    {"D:\\", "\\\\?\\D:\\"}, {"D:\\other", "\\\\?\\D:\\other"}, {"S:\\", "\\\\?\\C:\\proj"},
    {"Z:\\", "\\\\?\\UNC\\pc\\disk\\"}, {"\\\\?\\Z:\\", "\\\\?\\UNC\\pc\\disk\\"},
    {"Z:\\proj", "\\\\?\\UNC\\pc\\disk\\proj"}, {"\\\\pc\\disk", "\\\\?\\UNC\\pc\\disk\\"},
    {"\\\\pc\\disk\\proj", "\\\\?\\UNC\\pc\\disk\\proj"},
    {"\\\\pc\\disk\\proj\\out", "\\\\?\\UNC\\pc\\disk\\other"},
    {"\\\\firm\\all\\proj", "\\\\?\\UNC\\pc\\disk\\proj"}, {"\\", "\\\\?\\C:\\"}
};

static int strangers;           /* how often it looked at a computer that nobody knows */

/* Windows takes both kinds of slashes, and many of them in a row. */
static char *clean(const char *path)
{
    Buffer out = {0};
    for (const char *p = path; *p != '\0'; p++) {
        char letter = *p == '/' ? '\\' : *p;
        if (letter != '\\' || out.size < 2 || out.data[out.size - 1] != '\\') {
            buffer_add(&out, &letter, 1);
        }
    }
    return out.data;
}

static char *disk_resolve(const char *path)
{
    char *name = clean(path);
    char *real = NULL;
    strangers += strstr(name, "evil") != NULL;
    for (size_t i = 0; real == NULL && i < sizeof(disk) / sizeof(*disk); i++) {
        if (strlen(name) == strlen(disk[i].path)
            && text_same(name, disk[i].path, strlen(name))) {
            real = copy_text(disk[i].real);
        }
    }
    free(name);
    return real;
}

static bool disk_is_link(const char *path)
{
    char *name = clean(path);
    bool link = strcmp(name, "C:\\proj\\lost") == 0;
    free(name);
    return link;
}

int main(void)
{
    static const struct {
        const char *folder;
        const char *path;
        bool inside;
    } cases[] = {
        {"C:\\proj", "C:\\proj\\src\\a.c", true},
        {"C:\\proj", "c:/PROJ/new/a.c", true},
        {"C:\\proj", "src\\a.c", true},
        {"C:\\proj", "file:///C:/proj/a.c", true},
        {"C:\\proj", "C:\\alias\\a.c", true},
        {"C:\\alias", "C:\\proj\\a.c", true},
        {"C:\\proj", "C:\\proj\\..\\a.c", false},
        {"C:\\proj", "..\\a.c", false},
        {"C:\\proj", "C:\\project\\a.c", false},
        {"C:\\proj", "D:\\proj\\a.c", false},
        {"C:\\proj", "C:xproj\\a.c", false},
        {"C:\\proj", "\\proj\\a.c", false},

        /* Another way to write it, for long paths. */
        {"C:\\proj", "\\\\?\\C:\\proj\\a.c", true},
        {"\\\\?\\C:\\proj", "C:\\proj\\a.c", true},
        {"C:\\proj", "\\\\?\\C:\\other\\a.c", false},
        {"C:\\proj", "\\\\?\\proj\\a.c", false},
        {"C:\\proj", "/?/C:/proj/a.c", false},

        /* Links that lead out of the project, or to nothing. */
        {"C:\\proj", "C:\\proj\\out", false},
        {"C:\\proj", "out\\a.c", false},
        {"C:\\proj", "lost\\a.c", false},

        /* Whole drives. */
        {"C:\\", "C:\\new.c", true},
        {"D:\\", "new.c", true},
        {"D:\\", "\\\\?\\D:\\new.c", true},
        {"D:\\", "C:\\new.c", false},
        {"S:\\", "S:\\new.c", true},
        {"S:\\", "C:\\proj\\a.c", true},
        {"Z:\\", "Z:\\new.c", true},
        {"Z:\\", "\\\\?\\Z:\\new.c", true},
        {"Z:\\proj", "Z:\\proj\\a.c", true},
        {"Z:\\proj", "\\\\pc\\disk\\proj\\a.c", true},
        {"Z:\\proj", "Z:\\other\\a.c", false},

        /* Folders on another computer. */
        {"\\\\pc\\disk\\proj", "\\\\PC\\disk\\proj\\src\\a.c", true},
        {"\\\\pc\\disk\\proj", "//pc/disk/proj/a.c", true},
        {"\\\\pc\\disk\\proj", "src\\a.c", true},
        {"\\\\pc\\disk\\proj", "\\\\?\\UNC\\pc\\disk\\proj\\a.c", true},
        {"\\\\?\\UNC\\pc\\disk\\proj", "\\\\pc\\disk\\proj\\a.c", true},
        {"\\\\firm\\all\\proj", "\\\\firm\\all\\proj\\a.c", true},
        {"\\\\firm\\all\\proj", "\\\\pc\\disk\\proj\\a.c", true},
        {"\\\\pc\\disk\\proj", "out\\a.c", false},
        {"\\\\pc\\disk\\proj", "\\pc\\disk\\proj\\a.c", false},
        {"\\\\pc\\disk\\proj", "\\\\?\\pc\\disk\\proj\\a.c", false},
        {"\\\\pc\\disk\\proj", "\\\\pc\\disk\\other\\a.c", false},
        /* ".." stops at the folder that the other computer shares. */
        {"\\\\pc\\disk\\proj", "..\\..\\..\\pc\\disk\\proj\\a.c", false},

        /* Windows would log in to this computer just to look. */
        {"C:\\proj", "\\\\evil\\disk\\a.c", false},
        {"C:\\proj", "//evil/disk/a.c", false},
        {"C:\\proj", "\\\\?\\UNC\\evil\\disk\\a.c", false},
        {"C:\\proj", "file:////evil/disk/a.c", false},
        {"\\\\pc\\disk\\proj", "\\\\evil\\disk\\proj\\a.c", false}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        if (path_inside_folder(cases[i].folder, cases[i].path) != cases[i].inside) {
            fprintf(stderr, "%s in %s\n", cases[i].path, cases[i].folder);
            CHECK(false);
        }
    }
    CHECK(strangers == 0);

    Buffer tidy = {0};
    CHECK(normalize_path(&tidy, "C:\\a\\\\.\\b/..\\c\\", true));
    CHECK_TEXT(buffer_string(&tidy), "c:/a/c");
    buffer_free(&tidy);
    return check_failures != 0;
}
