#ifndef CROSSPLAY_PROCESS_H
#define CROSSPLAY_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#include <windows.h>
typedef struct {
    HANDLE child;
    HANDLE job;
    HANDLE output[2];
} Process;
#else
#include <sys/types.h>
typedef struct {
    pid_t child;
    int output[2];
} Process;
#endif

enum {
    PROCESS_READ_EOF = 0,
    PROCESS_READ_ERROR = -1,
    PROCESS_READ_IDLE = -2
};

/* Runs a program without a shell and sends it the input as stdin.
   On success the caller owns the process and must close it. */
bool process_start(Process *process, const char *folder, char *const args[],
                   const char *input, size_t size);
/* Stream 0 is stdout and 1 is stderr. Never waits. Returns the byte count or a value above. */
int process_read(Process *process, int stream, char *buffer, size_t capacity);
/* Returns 1 after it exited, 0 while it runs and -1 for an error. */
int process_status(Process *process, int *exit_code);
/* Stops the program together with everything it started. */
void process_cancel(Process *process);
void process_close(Process *process);

/* The full path of an installed program, or NULL. The caller frees it. */
char *process_find(const char *program);
/* Returns NULL when the variable is missing or empty. The caller frees it. */
char *process_getenv(const char *name);
/* Programs started later see the change. NULL removes the variable. */
void process_setenv(const char *name, const char *value);
/* The system account name, or NULL. The caller frees it. */
char *process_user(void);

uint64_t process_now_ms(void);
void process_sleep(unsigned milliseconds);

#endif
