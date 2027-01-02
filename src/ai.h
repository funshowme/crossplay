#ifndef CROSSPLAY_AI_H
#define CROSSPLAY_AI_H

#include "buffer.h"
#include "json.h"

/* What a member may do in the project folder. */
typedef enum { CAN_READ, CAN_EDIT, CAN_RUN } Can;

/* A request for one reply. NULL means "not set" and keeps the AI's own default. */
typedef struct {
    const char *prompt;
    const char *session;    /* continue this earlier conversation */
    const char *model;
    const char *effort;     /* low, medium or high */
    const char *command;    /* only for "custom": the program to run */
    Can can;
} Ask;

typedef enum {
    FAIL_NONE,
    FAIL_MISSING,       /* the program is not installed */
    FAIL_LOGIN,
    FAIL_QUOTA,
    FAIL_MODEL,         /* the account cannot use this model */
    FAIL_TIMEOUT,
    FAIL_STOPPED,       /* the human pressed stop */
    FAIL_OTHER
} Failure;

/* Token counts are only useful as a pair. Both may be zero. */
typedef struct {
    uint64_t input;
    uint64_t output;
    bool known;
} Tokens;

Tokens tokens_read(Json input, Json output);
/* Adds a cache or reasoning count if there is one, so not for null. Bad values and overflow return false. */
bool tokens_add_optional(uint64_t *total, Json value);
/* A missing part or an overflow makes the whole sum unknown. */
Tokens tokens_sum(Tokens first, Tokens second);
/* What is left of a total. Unknown when the earlier part is bigger. */
Tokens tokens_rest(Tokens total, Tokens earlier);

/* What came back so far. */
typedef struct {
    const char *folder;     /* the project; files in it are shown with short paths */
    char *session;
    Buffer text;            /* stays empty when the AI only worked and said nothing */
    Buffer status;          /* one line about what the AI is doing now */
    List doing;             /* what it has started and not ended, the newest one last */
    List read;              /* files it looked at while working (not saved) */
    List changed;           /* files it wrote */
    List ran;               /* commands it ran */
    bool acted;             /* it has at least begun to change a file or to run a command */
    bool command_started;   /* even if it failed before reporting a result */
    Buffer error;           /* the AI's own explanation of a problem */
    Failure failure;
    Tokens tokens;
    bool finished;          /* the AI said that its answer is complete */
    bool no_commands;       /* this computer does not let the AI run any */
    bool new_step;          /* used by the OpenCode reader */
    bool had_step;          /* OpenCode already sent a step_finish, with or without counts */
    List waiting;           /* used by the Claude reader: tools without a result yet */
} Reply;

/* The program, arguments and stdin that carry out an Ask. */
typedef struct {
    char *args[32];
    size_t count;
    Buffer input;
    bool input_file;        /* put the input into a file and add its path as the last argument */
    const char *variable;   /* one environment variable to set, or NULL */
    const char *value;
} Launch;

/* One kind of AI. Each ai_*.c file fills in how to talk to one command-line program. */
typedef struct {
    const char *id;         /* the word used in team.ini */
    const char *name;       /* for humans; see ai_name */
    const char *program;
    const char *variable;   /* environment variable with the path of another program */
    const char *login[2];   /* how the human signs in, in Chinese and in English */
    bool totals;            /* reports the tokens of the whole conversation, not of one answer */
    bool guarded;           /* checks commands itself, so "run" is a reasonable default */
    const char *no_commands;    /* printed to stderr when it cannot do that on this computer, and
                                   then it refuses all commands. Or NULL */
    const char *acp;        /* the options that make the program speak ACP, for example "acp".
                               NULL for an AI with functions of its own */
    bool common;            /* other programs have this name too, so only the human can choose it */
    void (*prepare)(Launch *launch, const Ask *ask);
    void (*event)(Reply *reply, Json event);    /* NULL when the output is plain text */
} Ai;

enum { AI_COUNT = 40 };
extern const Ai ais[AI_COUNT];

/* Returns NULL for an unknown word. */
const Ai *ai_find(const char *id);
/* The names are the same in every language, but not those of the human's own programs. */
const char *ai_name(const Ai *ai);
/* Whether this stands for any other program, and the human writes the command. */
bool ai_own_command(const Ai *ai);
/* Whether it can work with files and commands. Otherwise it only chats. */
bool ai_can_work(const Ai *ai);
const char *ai_login(const Ai *ai);
bool ai_installed(const Ai *ai);
/* Returns a session id safe to pass as an argument, or NULL. The caller frees it. */
char *ai_session(const Ai *ai, Json id);

void launch_ask(Launch *launch, const Ai *ai, const Ask *ask);
void launch_add(Launch *launch, const char *argument);
void launch_free(Launch *launch);

/* The AI's readers report what they see through these. */
typedef enum { TOOL_STARTED, TOOL_DONE, TOOL_FAILED } ToolState;

void reply_session(Reply *reply, Json id);
void reply_text(Reply *reply, Json text);
void reply_add_text(Reply *reply, Json text);
/* A remark before the real answer. It is only shown as the current status. */
void reply_remark(Reply *reply, Json text);
/* Shows what the AI is doing. When that has ended, something else may still go on. */
void reply_status(Reply *reply, const char *action, const char *target, ToolState state);
/* Shows the newest thing in "doing" as the status. */
void reply_doing(Reply *reply);
void reply_tool(Reply *reply, Json name, Json input, ToolState state);
/* The same spelling for paths from an AI and those found in the project. */
void add_short_path(Buffer *out, const char *folder, const char *path);
bool has_short_path(const List *paths, const char *name);
void reply_read(Reply *reply, const char *path, ToolState state);
void reply_changed(Reply *reply, const char *path, ToolState state);
void reply_ran(Reply *reply, const char *command, ToolState state);
/* A command in "ran" ends with a mark when it failed, in the language of that time. Returns
   the size of this mark, or 0. */
size_t ran_failed(const char *command);
void reply_error(Reply *reply, const char *message);
void reply_error_json(Reply *reply, Json message);
void reply_free(Reply *reply);

void claude_prepare(Launch *launch, const Ask *ask);
void claude_event(Reply *reply, Json event);
void codex_prepare(Launch *launch, const Ask *ask);
void codex_event(Reply *reply, Json event);
void agy_prepare(Launch *launch, const Ask *ask);
void agy_event(Reply *reply, Json event);
void opencode_prepare(Launch *launch, const Ask *ask);
void opencode_event(Reply *reply, Json event);
/* Grok prints the same events as Claude. */
void grok_prepare(Launch *launch, const Ask *ask);

#endif
