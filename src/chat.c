#include "chat.h"
#include "ai.h"
#include "files.h"
#include "json.h"
#include "text.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void message_free(Message *message)
{
    free(message->time);
    free(message->name);
    free(message->text);
    free(message->about);
    free(message->ai);
    free(message->session);
    list_free(&message->changed);
    list_free(&message->ran);
    *message = (Message){0};
}

static void keep(Chat *chat, Message message)
{
    chat->messages = must_realloc(chat->messages, (chat->count + 1) * sizeof(*chat->messages));
    chat->messages[chat->count++] = message;
}

/* The file may come from somebody else, so its text is cleaned like the text of an AI. */
static char *clean_string(Json value)
{
    char *text = json_string(value);
    if (text == NULL) {
        return NULL;
    }
    Buffer clean = {0};
    buffer_text(&clean, "");
    text_clean(&clean, text, strlen(text));
    free(text);
    return clean.data;
}

static void read_list(List *list, Json array)
{
    Json items = json_items(array);
    for (Json item; (item = json_next(&items)).begin != NULL;) {
        char *text = clean_string(item);
        if (text != NULL) {
            list_add(list, text);
        }
        free(text);
    }
}

static void read_line(Chat *chat, const char *line)
{
    Json json = json_parse(line);
    Message message = {
        .time = clean_string(json_member(json, "time")),
        .name = clean_string(json_member(json, "from")),
        .text = clean_string(json_member(json, "text")),
        .about = clean_string(json_member(json, "about")),
        .ai = json_string(json_member(json, "ai")),
        .seen = json_number(json_member(json, "seen"))
    };
    const Ai *ai = message.ai == NULL ? NULL : ai_find(message.ai);
    message.session = ai_session(ai, json_member(json, "session"));
    read_list(&message.changed, json_member(json, "changed"));
    read_list(&message.ran, json_member(json, "ran"));
    if (message.text == NULL) {
        /* Most likely a line that was cut off when the computer lost power. */
        message_free(&message);
        return;
    }
    if (message.name == NULL || *message.name == '\0') {
        /* Keep the words as a notice, without a speaker or a conversation. */
        free(message.name);
        free(message.ai);
        free(message.session);
        message.name = NULL;
        message.ai = NULL;
        message.session = NULL;
        message.seen = 0;
    } else if (message.ai != NULL) {
        message.tokens = tokens_read(json_member(json, "tokens_in"),
                                     json_member(json, "tokens_out"));
    }
    keep(chat, message);
}

static char *path_of(const Chat *chat, const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", chat->folder, name);
    return path.data;
}

bool chat_open(Chat *chat, const char *folder)
{
    *chat = (Chat){.folder = copy_text(folder), .saved = true};
    Buffer text = {0};
    char *path = path_of(chat, "chat.jsonl");
    FileResult result = file_is_link(path) ? FILE_ERROR : file_read(path, &text);
    for (char *line = text.data; line != NULL && *line != '\0';) {
        char *end = line + strcspn(line, "\n");
        bool whole = *end == '\n';
        *end = '\0';
        read_line(chat, line);
        if (!whole) {
            file_append(path, "\n", 1);
            break;
        }
        line = end + 1;
    }
    free(path);
    buffer_free(&text);
    return result == FILE_OK || result == FILE_MISSING;
}

static void add_field(Buffer *line, const char *name, const char *value)
{
    if (value != NULL) {
        buffer_format(line, "%s\"%s\":", line->size == 1 ? "" : ",", name);
        json_add_string(line, value);
    }
}

static void add_list(Buffer *line, const char *name, const List *list)
{
    if (list->count == 0) {
        return;
    }
    buffer_format(line, ",\"%s\":[", name);
    for (size_t i = 0; i < list->count; i++) {
        buffer_text(line, i == 0 ? "" : ",");
        json_add_string(line, list->items[i]);
    }
    buffer_text(line, "]");
}

static char *time_text(const char *format)
{
    time_t now = time(NULL);
    struct tm local;
#ifdef _WIN32
    bool ok = localtime_s(&local, &now) == 0;
#else
    bool ok = localtime_r(&now, &local) != NULL;
#endif
    char text[32];
    return copy_text(ok && strftime(text, sizeof(text), format, &local) != 0 ? text : "");
}

void chat_add(Chat *chat, Message message)
{
    message.time = time_text("%Y-%m-%d %H:%M:%S");
    Buffer line = {0};
    buffer_text(&line, "{");
    add_field(&line, "time", message.time);
    add_field(&line, "from", message.name);
    add_field(&line, "about", message.about);
    add_field(&line, "ai", message.ai);
    add_field(&line, "session", message.session);
    if (message.ai != NULL) {
        buffer_format(&line, ",\"seen\":%lu", (unsigned long)message.seen);
        if (message.tokens.known) {
            buffer_format(&line, ",\"tokens_in\":%" PRIu64 ",\"tokens_out\":%" PRIu64,
                          message.tokens.input, message.tokens.output);
        }
    }
    add_list(&line, "changed", &message.changed);
    add_list(&line, "ran", &message.ran);
    add_field(&line, "text", message.text);
    buffer_text(&line, "}\n");
    char *path = path_of(chat, "chat.jsonl");
    /* A link could lead to a file outside of the project. */
    chat->saved &= !file_is_link(path) && file_append(path, line.data, line.size);
    free(path);
    buffer_free(&line);
    keep(chat, message);
}

static void forget(Chat *chat)
{
    for (size_t i = 0; i < chat->count; i++) {
        message_free(&chat->messages[i]);
    }
    free(chat->messages);
    chat->messages = NULL;
    chat->count = 0;
}

bool chat_restart(Chat *chat)
{
    if (chat->count == 0) {
        return true;
    }
    char *now = time_text("%Y%m%d-%H%M%S");
    char *old = path_of(chat, "old");
    char *from = path_of(chat, "chat.jsonl");
    Buffer to = {0};
    buffer_format(&to, "%s/chat-%s.jsonl", old, now);
    FileResult result = folder_create(old) ? file_move(from, to.data) : FILE_ERROR;
    /* An older conversation from the same second keeps its name. */
    for (unsigned number = 2; result == FILE_EXISTS; number++) {
        buffer_clear(&to);
        buffer_format(&to, "%s/chat-%s-%u.jsonl", old, now, number);
        result = file_move(from, to.data);
    }
    bool ok = result == FILE_OK;
    if (ok) {
        forget(chat);
    }
    buffer_free(&to);
    free(from);
    free(old);
    free(now);
    return ok;
}

void chat_close(Chat *chat)
{
    forget(chat);
    free(chat->folder);
    *chat = (Chat){0};
}
