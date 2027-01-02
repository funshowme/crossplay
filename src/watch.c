#include "watch.h"
#include "ai.h"
#include "files.h"
#include "process.h"

#include <stdlib.h>
#include <string.h>

enum { MAX_ENTRIES = 100000, MAX_MS = 2000, PER_FOLDER = 10, TOTAL = 20 };

/* Finish reading a folder before visiting its children. Only one folder stays open,
   and going deeper takes no space on the C stack. */
typedef struct Level {
    struct Level *parent;
    size_t length;          /* where the path of this folder ends */
    bool listed;
    Buffer children;        /* names separated by NUL */
    size_t next;
    bool together;          /* show just this folder if anything in it changed */
    List names;             /* after grouping the children */
} Level;

typedef struct Walk {
    char *project;
    Buffer path;            /* relative to the project, always with '/' */
    Level *level;
    FolderReader *reader;

    uint64_t *marks;        /* first pass, including folders we could not read */
    size_t capacity;
    size_t count;

    List *changed;          /* NULL on the first pass, otherwise what the tools reported */
    List files;             /* files directly in the project folder */
    List folders;           /* its changed folders, in case we need a shorter list */
} Walk;

/* Hash the original bytes, before making the name fit on the screen. A folder we could
   not read has only a path. Files include the size and time too. */
static uint64_t mark(const char *path, const FolderEntry *entry)
{
    const uint64_t prime = UINT64_C(1099511628211);
    uint64_t hash = UINT64_C(14695981039346656037);
    for (; *path != '\0'; path++) {
        hash = (hash ^ (unsigned char)*path) * prime;
    }
    if (entry != NULL) {
        hash = (hash ^ (entry->folder ? 0 : entry->size)) * prime;
        hash = (hash ^ entry->modified) * prime;
    }
    hash ^= hash >> 32;
    return hash == 0 ? 1 : hash;
}

static uint64_t *slot(Walk *walk, uint64_t key)
{
    size_t i = (size_t)key & (walk->capacity - 1);
    while (walk->marks[i] != 0 && walk->marks[i] != key) {
        i = (i + 1) & (walk->capacity - 1);
    }
    return &walk->marks[i];
}

static void remember(Walk *walk, uint64_t key)
{
    if (walk->count * 2 >= walk->capacity) {
        uint64_t *old = walk->marks;
        size_t size = walk->capacity;
        walk->capacity = size == 0 ? 256 : size * 2;
        walk->marks = must_realloc(NULL, walk->capacity * sizeof(*walk->marks));
        memset(walk->marks, 0, walk->capacity * sizeof(*walk->marks));
        for (size_t i = 0; i < size; i++) {
            if (old[i] != 0) {
                *slot(walk, old[i]) = old[i];
            }
        }
        free(old);
    }
    *slot(walk, key) = key;
    walk->count++;
}

static bool known(Walk *walk, uint64_t key)
{
    return walk->capacity != 0 && *slot(walk, key) != 0;
}

static bool one_of(const char *name, const char *const choices[])
{
    for (size_t i = 0; choices[i] != NULL; i++) {
        if (strcmp(name, choices[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool group_folder(const char *name)
{
    static const char *const groups[] = {"build", "dist", "out", "obj", "coverage", NULL};
    return one_of(name, groups) || strncmp(name, "build-", 6) == 0
        || strncmp(name, "cmake-build-", 12) == 0;
}

/* Keep one extra name to tell when the list is too long. */
static void keep(List *list, const char *name, size_t limit)
{
    if (list->count <= limit && !list_has(list, name)) {
        list_add(list, name);
    }
}

static void add_name(Walk *walk, const char *name)
{
    Level *level = walk->level;
    if (level->parent != NULL) {
        keep(&level->names, name, PER_FOLDER);
        return;
    }
    const char *slash = strchr(name, '/');
    if (slash == NULL) {
        keep(&walk->files, name, TOTAL);
    } else {
        keep(&level->names, name, TOTAL);
        char *folder = copy_bytes(name, (size_t)(slash + 1 - name));
        keep(&walk->folders, folder, TOTAL);
        free(folder);
    }
}

static void note_change(Walk *walk)
{
    /* Still visit every entry for the limit, but stop formatting names as soon as
       we know the whole folder will be shown as one. */
    const Level *level = walk->level;
    if ((level->parent != NULL && level->names.count > PER_FOLDER)
        || (level->together && level->names.count != 0)
        || (level->parent == NULL && walk->files.count > TOTAL
            && strchr(walk->path.data, '/') == NULL)) {
        return;
    }
    Buffer short_path = {0};
    add_short_path(&short_path, NULL, walk->path.data);
    if (short_path.size != 0 && !has_short_path(walk->changed, short_path.data)) {
        add_name(walk, short_path.data);
    }
    buffer_free(&short_path);
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void add_missing(List *changed, const List *names)
{
    for (size_t i = 0; i < names->count; i++) {
        if (!has_short_path(changed, names->items[i])) {
            list_add(changed, names->items[i]);
        }
    }
}

static void publish(Walk *walk)
{
    List *names = &walk->level->names;
    List *files = &walk->files;
    if (names->count + files->count > TOTAL) {
        names = &walk->folders;
    }
    if (names->count + files->count > TOTAL) {
        /* If even the folders alone do not fit, ./ stands for the whole project. */
        if (names->count >= TOTAL) {
            list_free(names);
        }
        list_free(files);
        list_add(files, "./");
    }
    List *changed = walk->changed;
    add_missing(changed, files);
    add_missing(changed, names);
    if (changed->count > 1) {
        qsort(changed->items, changed->count, sizeof(*changed->items), by_name);
    }
}

static void enter(Walk *walk, bool together)
{
    Level *level = must_realloc(NULL, sizeof(*level));
    *level = (Level){.parent = walk->level, .length = walk->path.size, .together = together};
    walk->level = level;
}

static void free_level(Level *level)
{
    buffer_free(&level->children);
    list_free(&level->names);
    free(level);
}

static void append_name(Buffer *path, const char *name)
{
    if (path->size != 0) {
        buffer_text(path, "/");
    }
    buffer_text(path, name);
}

static void shorten(Buffer *path, size_t length)
{
    path->size = length;
    path->data[length] = '\0';
}

static void leave(Walk *walk)
{
    Level *level = walk->level;
    walk->level = level->parent;
    if (level->names.count > PER_FOLDER || (level->together && level->names.count != 0)) {
        buffer_text(&walk->path, "/");
        note_change(walk);
    } else {
        for (size_t i = 0; i < level->names.count; i++) {
            add_name(walk, level->names.items[i]);
        }
    }
    free_level(level);
    shorten(&walk->path, walk->level->length);
}

static void visit(Walk *walk, const FolderEntry *entry)
{
    static const char *const skip[] = {
        ".git", ".crossplay", "__pycache__", ".pytest_cache", ".mypy_cache", ".ruff_cache",
        ".cache", ".DS_Store", NULL
    };
    static const char *const shallow[] = {
        "node_modules", ".venv", "venv", "target", ".next", ".nuxt", ".gradle", "Pods", NULL
    };
    if (entry->name == NULL || one_of(entry->name, skip)) {
        return;
    }
    Level *level = walk->level;
    if (entry->folder && !one_of(entry->name, shallow)) {
        buffer_add(&level->children, entry->name, strlen(entry->name) + 1);
        return;
    }
    append_name(&walk->path, entry->name);
    if (entry->folder) {
        buffer_text(&walk->path, "/");
    }
    uint64_t key = mark(walk->path.data, entry);
    if (walk->changed == NULL) {
        remember(walk, key);
    } else if (!known(walk, key)) {
        note_change(walk);
    }
    shorten(&walk->path, level->length);
}

typedef enum { MORE, DONE, ABORT_WALK } Progress;

static Progress advance(Watch *watch)
{
    Walk *walk = watch->walk;
    Level *level = walk->level;
    if (!level->listed) {
        if (walk->reader == NULL) {
            walk->reader = folder_open(walk->project, buffer_string(&walk->path));
        }
        FolderEntry entry;
        FileResult result = walk->reader == NULL ? FILE_ERROR : folder_next(walk->reader, &entry);
        if (result == FILE_OK) {
            if (++watch->entries > MAX_ENTRIES) {
                return ABORT_WALK;
            }
            visit(walk, &entry);
            return MORE;
        }
        if (walk->reader != NULL) {
            folder_close(walk->reader);
            walk->reader = NULL;
        }
        level->listed = true;
        if (result == FILE_ERROR) {
            if (level->parent == NULL) {
                return ABORT_WALK;
            }
            if (walk->changed == NULL) {
                remember(walk, mark(walk->path.data, NULL));
            }
            buffer_clear(&level->children);
            list_free(&level->names);
        }
    }
    if (level->next < level->children.size) {
        const char *child = level->children.data + level->next;
        level->next += strlen(child) + 1;
        append_name(&walk->path, child);
        if (walk->changed != NULL && known(walk, mark(walk->path.data, NULL))) {
            shorten(&walk->path, level->length);
        } else {
            enter(walk, group_folder(child));
        }
        return MORE;
    }
    if (level->parent == NULL) {
        return DONE;
    }
    leave(walk);
    return MORE;
}

void watch_start(Watch *watch, const char *folder)
{
    Walk *walk = must_realloc(NULL, sizeof(*walk));
    *walk = (Walk){.project = copy_text(folder)};
    *watch = (Watch){.walk = walk};
    enter(walk, false);
}

void watch_compare(Watch *watch, List *changed)
{
    if (watch->walk != NULL) {
        watch->entries = 0;
        watch->elapsed = 0;
        watch->walk->changed = changed;
        enter(watch->walk, false);
    }
}

bool watch_busy(const Watch *watch)
{
    return watch->walk != NULL && watch->walk->level != NULL;
}

bool watch_step(Watch *watch, unsigned milliseconds)
{
    if (!watch_busy(watch)) {
        return true;
    }
    uint64_t start = process_now_ms();
    uint64_t spent;
    Progress progress;
    do {
        progress = advance(watch);
        spent = process_now_ms() - start;
    } while (progress == MORE && spent < milliseconds && watch->elapsed + spent < MAX_MS);
    watch->elapsed += spent;
    if (progress == ABORT_WALK || watch->elapsed >= MAX_MS) {
        watch_free(watch);
        return true;
    }
    if (progress == DONE) {
        if (watch->walk->changed != NULL) {
            publish(watch->walk);
        }
        free_level(watch->walk->level);
        watch->walk->level = NULL;
    }
    return progress == DONE;
}

void watch_free(Watch *watch)
{
    Walk *walk = watch->walk;
    if (walk != NULL) {
        if (walk->reader != NULL) {
            folder_close(walk->reader);
        }
        while (walk->level != NULL) {
            Level *level = walk->level;
            walk->level = level->parent;
            free_level(level);
        }
        free(walk->project);
        buffer_free(&walk->path);
        list_free(&walk->files);
        list_free(&walk->folders);
        free(walk->marks);
        free(walk);
    }
    *watch = (Watch){0};
}
