#include "fake_path.h"
#include "files.h"
#include "process.h"

#include <stdlib.h>
#ifndef _WIN32
#include <unistd.h>
#endif

static char *path;

void fake_path(const char *folder)
{
    folder_create(folder);
    free(path);
    path = folder_resolve(folder);
    process_setenv("PATH", path);
}

bool fake_install(const char *name, const char *program)
{
    Buffer target = {0};
#ifdef _WIN32
    Buffer copy = {0};
    buffer_format(&target, "%s/%s.exe", path, name);
    bool ok = file_read(program, &copy) == FILE_OK
        && file_write(target.data, copy.data, copy.size);
    buffer_free(&copy);
#else
    buffer_format(&target, "%s/%s", path, name);
    bool ok = symlink(program, target.data) == 0;
#endif
    buffer_free(&target);
    return ok;
}
