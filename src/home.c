#include "home.h"
#include "files.h"
#include "json.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

char *home_folder(void)
{
#ifdef _WIN32
    return process_getenv("USERPROFILE");
#else
    return process_getenv("HOME");
#endif
}

static char *home_path(void)
{
    char *folder = home_folder();
    if (folder == NULL) {
        return NULL;
    }
    Buffer path = {0};
    buffer_format(&path, "%s/.crossplayrc", folder);
    free(folder);
    return path.data;
}

/* Lines are only added, so the last one about something counts. */
static void add_line(const char *key, const char *value, const char *rights)
{
    char *path = home_path();
    if (path == NULL) {
        return;
    }
    Buffer line = {0};
    buffer_format(&line, "{\"%s\":", key);
    json_add_string(&line, value);
    if (rights != NULL) {
        buffer_text(&line, ",\"rights\":");
        json_add_string(&line, rights);
    }
    buffer_text(&line, "}\n");
    file_append(path, line.data, line.size);
    buffer_free(&line);
    free(path);
}

static bool same_folder(const char *a, const char *b)
{
#ifdef _WIN32
    return text_same(a, b, strlen(a) + 1);
#else
    return strcmp(a, b) == 0;
#endif
}

/* Returns the last name, or the last rights of the folder when one is given. */
static char *find_last(const char *folder)
{
    char *found = NULL;
    Buffer text = {0};
    char *path = home_path();
    if (path != NULL) {
        file_read(path, &text);
    }
    for (char *line = text.data; line != NULL && *line != '\0';) {
        char *end = line + strcspn(line, "\n");
        char *next = end + (*end == '\n');
        *end = '\0';
        Json json = json_parse(line);
        char *project = folder == NULL ? NULL : json_string(json_member(json, "folder"));
        if (folder == NULL || (project != NULL && same_folder(project, folder))) {
            char *value = json_string(json_member(json, folder == NULL ? "me" : "rights"));
            if (value != NULL) {
                free(found);
                found = value;
            }
        }
        free(project);
        line = next;
    }
    buffer_free(&text);
    free(path);
    return found;
}

char *home_name(void)
{
    return find_last(NULL);
}

void home_save_name(const char *name)
{
    add_line("me", name, NULL);
}

bool home_allows(const char *folder, const char *rights)
{
    char *allowed = find_last(folder);
    bool same = allowed != NULL && strcmp(allowed, rights) == 0;
    free(allowed);
    return same;
}

void home_allow(const char *folder, const char *rights)
{
    add_line("folder", folder, rights);
}
