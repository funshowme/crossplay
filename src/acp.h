#ifndef CROSSPLAY_ACP_H
#define CROSSPLAY_ACP_H

#include "ai.h"

/* Translates between Crossplay and one AI speaking ACP (version 1) over JSON-RPC.
   This only parses incoming JSON lines and queues outgoing bytes without running a process. */

typedef enum {
    ACP_INIT,
    ACP_SESSION,
    ACP_CONFIG,
    ACP_PROMPT,
    ACP_DONE
} AcpPhase;

typedef struct {
    char *id;
    char *kind;
    char *target;
    List paths;             /* all file paths reported for this tool */
    List shown;             /* status lines this tool put into reply->doing */
    bool has_path;          /* any path field was seen on this tool */
    bool has_command;       /* any command field was seen in rawInput */
    bool started;           /* a command field may arrive after the tool started */
    bool outside;           /* any reported path was outside the project folder */
    bool reported;          /* already logged on completion or failure */
    bool refused;           /* Crossplay said no when the program asked */
} AcpTool;

typedef struct {
    char *method;           /* "session/set_mode" or "session/set_config_option" */
    char *key;              /* modeId or configId */
    char *value;            /* NULL for session/set_mode */
    bool required;          /* fail with FAIL_MODEL when rejected */
} AcpStep;

typedef struct {
    Buffer out;             /* bytes that still have to go to the program */
    AcpPhase phase;
    unsigned next_id;
    unsigned waiting_id;    /* id of the pending request, or 0 */
    bool can_resume;        /* agent supports session/resume */
    bool can_load;          /* agent supports session/load */
    bool reset_text;        /* clear earlier text when new non-empty text arrives */
    bool has_segment;       /* current text segment has visible text */
    bool cancelled;
    bool cancel_sent;
    bool failed;            /* protocol or setup error ended this turn */
    Can can;
    char *prompt;
    char *want_session;
    char *model;
    char *effort;
    char *folder;
    char *session;
    char *message_id;       /* messageId of the current reply->text, or NULL */
    Buffer pending_text;    /* leading whitespace before deciding to replace reply->text */
    AcpStep steps[4];
    size_t step_count;
    size_t step_index;
    bool effort_checked;
    AcpTool *tools;
    size_t tool_count;
} Acp;

/* Queues the initialize request. Copies everything it needs from ask and folder. */
void acp_start(Acp *acp, const Ask *ask, const char *folder);
/* Handles one parsed JSON line from the program. */
void acp_event(Acp *acp, Reply *reply, Json message);
/* Queues session/cancel once a session is active. */
void acp_cancel(Acp *acp);
void acp_free(Acp *acp);

#endif
