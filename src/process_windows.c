#include "process.h"
#include "files.h"
#include "win_utf.h"

#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static void close_handle(HANDLE handle)
{
    if (handle != NULL && handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
    }
}

wchar_t *win_to_wide(const char *text)
{
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (length == 0) {
        return NULL;
    }
    wchar_t *value = must_realloc(NULL, (size_t)length * sizeof(*value));
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, value, length);
    return value;
}

char *win_to_utf8(const wchar_t *text)
{
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1,
                                     NULL, 0, NULL, NULL);
    if (length == 0) {
        return NULL;
    }
    char *value = must_realloc(NULL, (size_t)length);
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, -1, value, length, NULL, NULL);
    return value;
}

char **win_arguments(int count, wchar_t **wide)
{
    char **arguments = must_realloc(NULL, ((size_t)count + 1) * sizeof(*arguments));
    for (int i = 0; i < count; i++) {
        arguments[i] = win_to_utf8(wide[i]);
        if (arguments[i] == NULL) {
            return NULL;    /* The program ends then, so there is no need to free the others. */
        }
    }
    arguments[count] = NULL;
    return arguments;
}

static wchar_t *get_variable(const wchar_t *name)
{
    DWORD capacity = GetEnvironmentVariableW(name, NULL, 0);
    if (capacity <= 1) {
        return NULL;
    }
    wchar_t *value = must_realloc(NULL, capacity * sizeof(*value));
    DWORD length = GetEnvironmentVariableW(name, value, capacity);
    if (length == 0 || length >= capacity) {
        free(value);
        return NULL;
    }
    return value;
}

char *process_getenv(const char *name)
{
    wchar_t *wide_name = win_to_wide(name);
    wchar_t *wide_value = wide_name == NULL ? NULL : get_variable(wide_name);
    char *value = wide_value == NULL ? NULL : win_to_utf8(wide_value);
    free(wide_name);
    free(wide_value);
    return value;
}

void process_setenv(const char *name, const char *value)
{
    wchar_t *wide_name = win_to_wide(name);
    wchar_t *wide_value = value == NULL ? NULL : win_to_wide(value);
    if (wide_name != NULL) {
        SetEnvironmentVariableW(wide_name, wide_value);
    }
    free(wide_name);
    free(wide_value);
}

char *process_user(void)
{
    char *name = process_getenv("USERNAME");
    if (name != NULL) {
        return name;
    }
    wchar_t wide[257];
    DWORD size = (DWORD)(sizeof(wide) / sizeof(*wide));
    if (!GetUserNameW(wide, &size) || *wide == L'\0') {
        return NULL;
    }
    return win_to_utf8(wide);
}

static bool ends_with(const wchar_t *text, const wchar_t *ending)
{
    size_t length = wcslen(text);
    size_t size = wcslen(ending);
    return length > size && _wcsicmp(text + length - size, ending) == 0;
}

static bool is_file(const wchar_t *path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static wchar_t *shim_application(const wchar_t *path, char **script);

/* Tries name.exe and name.cmd. The folder may be empty when name already is a path. */
static wchar_t *find_in(const wchar_t *folder, size_t length, const wchar_t *name, char **script)
{
    static const wchar_t *const endings[] = {L".exe", L".cmd"};
    bool exact = ends_with(name, L".exe") || ends_with(name, L".cmd");
    size_t size = length + wcslen(name) + 6;
    wchar_t *path = must_realloc(NULL, size * sizeof(*path));
    for (size_t i = 0; i < (exact ? 1 : 2); i++) {
        swprintf(path, size, L"%.*ls%ls%ls%ls", (int)length, folder,
                 length == 0 ? L"" : L"\\", name, exact ? L"" : endings[i]);
        if (!is_file(path)) {
            continue;
        }
        if (ends_with(path, L".exe")) {
            return path;
        }
        wchar_t *application = shim_application(path, script);
        if (application == NULL) {
            continue;
        }
        /* Show the .cmd on the consent screen, but start its target directly. */
        if (script == NULL) {
            free(application);
            return path;
        }
        free(path);
        return application;
    }
    free(path);
    return NULL;
}

/* Windows would also look in the current folder, where a downloaded project could
   hide a fake program. Only full paths listed in PATH are searched here. */
static wchar_t *find_program(const wchar_t *name, char **script)
{
    if (wcspbrk(name, L"\\/:") != NULL) {
        return find_in(L"", 0, name, script);
    }
    wchar_t *list = get_variable(L"PATH");
    wchar_t *found = NULL;
    for (wchar_t *folder = list; folder != NULL && *folder != L'\0' && found == NULL;) {
        size_t length = wcscspn(folder, L";");
        wchar_t *next = folder + length + (folder[length] == L';');
        /* Some installers put quotes around a folder with spaces. */
        if (length >= 2 && *folder == L'"' && folder[length - 1] == L'"') {
            folder++;
            length -= 2;
        }
        while (length != 0 && (folder[length - 1] == L'\\' || folder[length - 1] == L'/')) {
            length--;
        }
        if (length >= 2 && (folder[1] == L':' || (folder[0] == L'\\' && folder[1] == L'\\'))) {
            found = find_in(folder, length, name, script);
        }
        folder = next;
    }
    free(list);
    return found;
}

static wchar_t *find_application(const char *program, char **script)
{
    wchar_t *name = win_to_wide(program);
    wchar_t *path = name == NULL ? NULL : find_program(name, script);
    free(name);
    return path;
}

char *process_find(const char *program)
{
    wchar_t *path = find_application(program, NULL);
    char *result = path == NULL ? NULL : win_to_utf8(path);
    free(path);
    return result;
}

/* npm puts %* after the target. A path in an IF EXIST check is not a command. */
static size_t target_length(const char *target)
{
    size_t length = strcspn(target, "\"\r\n");
    if (target[length] != '"') {
        return 0;
    }
    const char *args = target + length + 1;
    return strncmp(args + strspn(args, " \t"), "%*", 2) == 0 ? length : 0;
}

/* Read npm's .cmd file instead of letting cmd.exe interpret our arguments again. */
static char *read_shim(const char *shim)
{
    static const char *const markers[] = {"\"%dp0%\\", "\"%~dp0\\"};
    Buffer text = {0};
    const char *target = NULL;
    if (file_read(shim, &text) == FILE_OK) {
        for (size_t i = 0; i < 2; i++) {
            const char *p = buffer_string(&text);
            while ((p = strstr(p, markers[i])) != NULL) {
                p += strlen(markers[i]);
                target = target == NULL || p > target ? p : target;
            }
        }
    }
    char *path = NULL;
    size_t length = target == NULL ? 0 : target_length(target);
    if (length != 0) {
        const char *slash = strrchr(shim, '\\');
        const char *other = strrchr(shim, '/');
        slash = slash == NULL || (other != NULL && other > slash) ? other : slash;
        Buffer full = {0};
        buffer_add(&full, shim, slash == NULL ? 0 : (size_t)(slash - shim) + 1);
        buffer_add(&full, target, length);
        path = full.data;
    }
    buffer_free(&text);
    return path;
}

/* A broken npm installation must not hide a working one later in PATH. */
static wchar_t *shim_application(const wchar_t *path, char **script)
{
    char *shim = win_to_utf8(path);
    char *target = shim == NULL ? NULL : read_shim(shim);
    free(shim);
    wchar_t *application = target == NULL ? NULL : win_to_wide(target);
    if (application == NULL || !is_file(application) || ends_with(application, L".cmd")
        || ends_with(application, L".bat") || ends_with(application, L".ps1")) {
        free(application);
        free(target);
        return NULL;
    }
    if (!ends_with(application, L".exe")) {
        free(application);
        application = find_program(L"node.exe", NULL);
        if (application != NULL && script != NULL) {
            *script = target;
            return application;
        }
    }
    free(target);
    return application;
}

/* Match Windows C runtime argument parsing, including trailing backslashes. */
static wchar_t *quote_argument(wchar_t *out, const wchar_t *arg)
{
    *out++ = L'"';
    for (;;) {
        size_t slashes = 0;
        while (*arg == L'\\') {
            slashes++;
            arg++;
        }
        if (*arg == L'"' || *arg == L'\0') {
            slashes *= 2;
        }
        if (*arg == L'"') {
            slashes++;
        }
        while (slashes > 0) {
            *out++ = L'\\';
            slashes--;
        }
        if (*arg == L'\0') {
            break;
        }
        *out++ = *arg++;
    }
    *out++ = L'"';
    return out;
}

static bool add_argument(wchar_t *command, size_t *length, const char *text)
{
    enum { MAX_COMMAND = 32767 };
    wchar_t *arg = win_to_wide(text);
    /* In the worst case every character needs a backslash. */
    if (arg == NULL || *length + wcslen(arg) * 2 + 4 > MAX_COMMAND) {
        free(arg);
        return false;
    }
    wchar_t *out = command + *length;
    if (*length != 0) {
        *out++ = L' ';
    }
    out = quote_argument(out, arg);
    *out = L'\0';
    *length = (size_t)(out - command);
    free(arg);
    return true;
}

static wchar_t *make_command_line(char *const args[], const char *script)
{
    wchar_t *command = must_realloc(NULL, 32768 * sizeof(*command));
    size_t length = 0;
    bool ok = add_argument(command, &length, args[0])
        && (script == NULL || add_argument(command, &length, script));
    for (size_t i = 1; ok && args[i] != NULL; i++) {
        ok = add_argument(command, &length, args[i]);
    }
    if (!ok) {
        free(command);
        return NULL;
    }
    return command;
}

/* A file never blocks us when the program does not read all of its input. */
static HANDLE open_input(SECURITY_ATTRIBUTES *inherit, const char *input, size_t size)
{
    wchar_t folder[MAX_PATH + 1];
    wchar_t path[MAX_PATH];
    if (GetTempPathW(MAX_PATH + 1, folder) == 0
        || GetTempFileNameW(folder, L"tea", 0, path) == 0) {
        return INVALID_HANDLE_VALUE;
    }
    HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DeleteFileW(path);
        return file;
    }
    DWORD written;
    HANDLE result = INVALID_HANDLE_VALUE;
    if (size > MAXDWORD || !WriteFile(file, input, (DWORD)size, &written, NULL)
        || written != size || SetFilePointer(file, 0, NULL, FILE_BEGIN) != 0
        || !DuplicateHandle(GetCurrentProcess(), file, GetCurrentProcess(), &result,
                            GENERIC_READ, inherit->bInheritHandle, 0)) {
        result = INVALID_HANDLE_VALUE;
    }
    CloseHandle(file);
    return result;
}

static bool start(Process *process, const char *folder, char *const args[],
                  const char *input, size_t size, bool talk)
{
    *process = (Process){0};
    char *script = NULL;
    wchar_t *application = find_application(args[0], &script);
    wchar_t *command = make_command_line(args, script);
    wchar_t *directory = win_to_wide(folder);
    SECURITY_ATTRIBUTES inherit = {sizeof(inherit), NULL, TRUE};
    HANDLE handles[3] = {NULL, NULL, NULL};
    PROCESS_INFORMATION child = {0};
    STARTUPINFOEXW startup = {0};
    startup.StartupInfo.cb = sizeof(startup);
    LPPROC_THREAD_ATTRIBUTE_LIST attributes = NULL;
    bool ok = false;

    if (application == NULL || command == NULL || directory == NULL) {
        goto done;
    }
    for (int stream = 0; stream < 2; stream++) {
        if (!CreatePipe(&process->output[stream], &handles[stream], &inherit, 0)
            || !SetHandleInformation(process->output[stream], HANDLE_FLAG_INHERIT, 0)) {
            goto done;
        }
    }
    if (talk) {
        DWORD mode = PIPE_NOWAIT;
        if (!CreatePipe(&handles[2], &process->input, &inherit, 0)
            || !SetHandleInformation(process->input, HANDLE_FLAG_INHERIT, 0)
            || !SetNamedPipeHandleState(process->input, &mode, NULL, NULL)) {
            goto done;
        }
    } else {
        handles[2] = open_input(&inherit, input, size);
        if (handles[2] == INVALID_HANDLE_VALUE) {
            goto done;
        }
    }
    /* The child may inherit these three handles and nothing else. */
    SIZE_T attribute_size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &attribute_size);
    attributes = must_realloc(NULL, attribute_size);
    if (!InitializeProcThreadAttributeList(attributes, 1, 0, &attribute_size)) {
        goto done;
    }
    startup.lpAttributeList = attributes;
    if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  handles, sizeof(handles), NULL, NULL)) {
        goto done;
    }
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdOutput = handles[0];
    startup.StartupInfo.hStdError = handles[1];
    startup.StartupInfo.hStdInput = handles[2];

    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {0};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    process->job = CreateJobObjectW(NULL, NULL);
    /* CREATE_NO_WINDOW keeps the child away from the console that shows the chat. */
    if (process->job == NULL
        || !SetInformationJobObject(process->job, JobObjectExtendedLimitInformation,
                                    &limits, sizeof(limits))
        || !CreateProcessW(application, command, NULL, NULL, TRUE,
                           EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW,
                           NULL, directory, &startup.StartupInfo, &child)) {
        goto done;
    }
    /* Attach before resume so no descendant can start outside the job. */
    if (!AssignProcessToJobObject(process->job, child.hProcess)
        || ResumeThread(child.hThread) == (DWORD)-1) {
        TerminateProcess(child.hProcess, 125);
        goto done;
    }
    process->child = child.hProcess;
    child.hProcess = NULL;
    ok = true;

done:
    close_handle(child.hThread);
    close_handle(child.hProcess);
    for (int i = 0; i < 3; i++) {
        close_handle(handles[i]);
    }
    if (startup.lpAttributeList != NULL) {
        DeleteProcThreadAttributeList(attributes);
    }
    free(attributes);
    free(directory);
    free(command);
    free(application);
    free(script);
    if (!ok) {
        process_end_input(process);
        close_handle(process->job);
        close_handle(process->output[0]);
        close_handle(process->output[1]);
    }
    return ok;
}

bool process_start(Process *process, const char *folder, char *const args[],
                   const char *input, size_t size)
{
    return start(process, folder, args, input, size, false);
}

bool process_talk(Process *process, const char *folder, char *const args[])
{
    return start(process, folder, args, NULL, 0, true);
}

int process_write(Process *process, const char *bytes, size_t length)
{
    DWORD written;
    DWORD amount = length > 65536 ? 65536 : (DWORD)length;
    if (process->input == NULL || !WriteFile(process->input, bytes, amount, &written, NULL)) {
        return PROCESS_READ_ERROR;
    }
    return (int)written;
}

void process_end_input(Process *process)
{
    close_handle(process->input);
    process->input = NULL;
}

int process_read(Process *process, int stream, char *buffer, size_t capacity)
{
    HANDLE pipe = process->output[stream];
    DWORD available;
    if (!PeekNamedPipe(pipe, NULL, 0, NULL, &available, NULL)) {
        return GetLastError() == ERROR_BROKEN_PIPE ? PROCESS_READ_EOF : PROCESS_READ_ERROR;
    }
    if (available == 0) {
        return PROCESS_READ_IDLE;
    }
    DWORD count;
    DWORD length = available > capacity ? (DWORD)capacity : available;
    if (!ReadFile(pipe, buffer, length, &count, NULL)) {
        return GetLastError() == ERROR_BROKEN_PIPE ? PROCESS_READ_EOF : PROCESS_READ_ERROR;
    }
    return (int)count;
}

int process_status(Process *process, int *exit_code)
{
    DWORD wait = WaitForSingleObject(process->child, 0);
    if (wait == WAIT_TIMEOUT) {
        return 0;
    }
    DWORD code;
    if (wait != WAIT_OBJECT_0 || !GetExitCodeProcess(process->child, &code)) {
        return -1;
    }
    *exit_code = (int)code;
    return 1;
}

void process_cancel(Process *process)
{
    TerminateJobObject(process->job, 130);
}

void process_close(Process *process)
{
    process_end_input(process);
    /* Closing the job ends whatever is still running in it. */
    close_handle(process->job);
    WaitForSingleObject(process->child, INFINITE);
    close_handle(process->child);
    close_handle(process->output[0]);
    close_handle(process->output[1]);
}

uint64_t process_now_ms(void)
{
    /* One tick of GetTickCount64 can take most of a 20 ms walk through the project. */
    LARGE_INTEGER ticks, frequency;
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&ticks)) {
        return GetTickCount64();
    }
    uint64_t value = (uint64_t)ticks.QuadPart;
    uint64_t rate = (uint64_t)frequency.QuadPart;
    return value / rate * 1000 + value % rate * 1000 / rate;
}

void process_sleep(unsigned milliseconds)
{
    Sleep(milliseconds);
}
