#include "room.h"
#include "prompt.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static char *room_path(const char *folder, const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/.crossplay%s%s", folder, *name == '\0' ? "" : "/", name);
    return path.data;
}

int room_find(const Room *room, const char *name)
{
    for (size_t i = 0; name != NULL && i < room->team.count; i++) {
        if (strcmp(room->team.members[i].name, name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void set_memory(Memory *memory, const char *session, size_t seen)
{
    char *copy = session == NULL ? NULL : copy_text(session);
    free(memory->session);
    *memory = (Memory){copy, seen};
}

/* The saved chat says which conversation every member had with its AI. */
static void restore_memory(Room *room)
{
    for (size_t i = 0; i < room->chat.count; i++) {
        const Message *message = &room->chat.messages[i];
        int index = message->ai == NULL ? -1 : room_find(room, message->name);
        if (index < 0) {
            continue;
        }
        const Member *member = &room->team.members[index];
        const Ai *ai = ai_find(message->ai);
        if (ai == NULL || ai->program == NULL) {
            continue;
        }
        size_t seen = message->seen < i ? message->seen : i;
        if (ai == member->ai) {
            set_memory(&room->memory[index][0], message->session, seen);
        } else if (ai == member->backup) {
            set_memory(&room->memory[index][1], message->session, seen);
        }
    }
}

bool room_open(Room *room, const char *folder, Team *team, Buffer *problem)
{
    *room = (Room){.speaker = -1};
    char *lock = room_path(folder, "lock");
    FileResult result = file_lock(lock, &room->lock);
    free(lock);
    if (result != FILE_OK) {
        buffer_text(problem, result == FILE_BUSY
                    ? T("這個資料夾的聊天室已經在另一個視窗開著了，請先關掉那一個。",
                        "The chat room of this folder is already open in another window. Please "
                        "close that one first.")
                    : T("無法使用 .crossplay 資料夾，請確認你可以在這裡建立檔案。",
                        "The .crossplay folder cannot be used. Please check that you can create "
                        "files here."));
        return false;
    }
    char *data = room_path(folder, "");
    bool ok = chat_open(&room->chat, data);
    free(data);
    if (!ok) {
        buffer_text(problem, T("讀不到 .crossplay/chat.jsonl。",
                               ".crossplay/chat.jsonl cannot be read."));
        chat_close(&room->chat);
        file_unlock(room->lock);
        return false;
    }
    room->folder = copy_text(folder);
    room->team = *team;
    *team = (Team){0};
    restore_memory(room);
    return true;
}

static void forget_all(Room *room)
{
    for (size_t i = 0; i < MAX_MEMBERS; i++) {
        set_memory(&room->memory[i][0], NULL, 0);
        set_memory(&room->memory[i][1], NULL, 0);
        room->on_backup[i] = false;
        room->trouble[i] = (Trouble){0};
    }
}

void room_close(Room *room)
{
    turn_free(&room->turn);
    forget_all(room);
    chat_close(&room->chat);
    team_free(&room->team);
    file_unlock(room->lock);
    free(room->folder);
    *room = (Room){.speaker = -1};
}

bool room_active(const Room *room)
{
    return room->speaker >= 0 || (room->waiting != 0 && !room_paused(room));
}

bool room_paused(const Room *room)
{
    return room->waiting != 0 && room->replies >= room->team.max_turns;
}

void room_continue(Room *room)
{
    room->replies = 0;
}

static bool ends_with_question(const char *text)
{
    const char *line = strrchr(text, '\n');
    line = line == NULL ? text : line;
    return strchr(line, '?') != NULL || strstr(line, "？") != NULL;
}

size_t room_listener(const Room *room)
{
    if (room->speaker >= 0) {
        return (size_t)room->speaker;
    }
    bool newest = true;     /* the next one is the last member who spoke before the human */
    for (size_t i = room->chat.count; i-- > 0;) {
        const Message *message = &room->chat.messages[i];
        if (message->name != NULL && message->ai == NULL) {
            size_t found[MAX_MEMBERS];
            if (team_mentions(&room->team, message->text, MENTION_NOBODY, found) != 0) {
                return found[0];
            }
            newest = true;
        } else if (newest) {
            int index = room_find(room, message->ai != NULL ? message->name : message->about);
            /* This member asked something, was stopped or could not answer. */
            if (index >= 0 && (message->ai == NULL || ends_with_question(message->text))) {
                return (size_t)index;
            }
            newest = index < 0;
        }
    }
    return 0;
}

static void remove_waiting(Room *room, size_t member)
{
    size_t kept = 0;
    for (size_t i = 0; i < room->waiting; i++) {
        if (room->queue[i] != member) {
            room->queue[kept++] = room->queue[i];
        }
    }
    room->waiting = kept;
}

void room_say(Room *room, const char *text)
{
    size_t length = strlen(text);
    text = text_trim(text, &length);
    if (length == 0) {
        return;
    }
    char *body = copy_bytes(text, length);
    size_t found[MAX_MEMBERS];
    size_t count = team_mentions(&room->team, body, MENTION_NOBODY, found);
    if (count == 0) {
        found[count++] = room_listener(room);
    }
    if (room_paused(room)) {
        room->waiting = 0;  /* The human takes over instead of letting them continue. */
    }
    /* These members answer before the ones who are already waiting. */
    for (size_t i = 0; i < count; i++) {
        remove_waiting(room, found[i]);
    }
    memmove(room->queue + count, room->queue, room->waiting * sizeof(*room->queue));
    memcpy(room->queue, found, count * sizeof(*found));
    room->waiting += count;
    room->replies = 0;
    chat_add(&room->chat, (Message){.name = copy_text(room->team.me), .text = body});
}

/* Asks the AI of the current speaker. */
static void begin(Room *room, bool by_backup)
{
    size_t index = (size_t)room->speaker;
    const Member *member = &room->team.members[index];
    const Memory *memory = &room->memory[index][by_backup];
    const Ai *ai = by_backup ? member->backup : member->ai;
    Buffer prompt = {0};
    if (room->silent) {
        buffer_text(&prompt, prompt_silent());
    } else if (memory->session == NULL) {
        prompt_first(&prompt, &room->team, index, &room->chat);
    } else {
        prompt_next(&prompt, &room->team, index, &room->chat, memory->seen, ai);
    }
    room->by_backup = by_backup;
    room->resumed = memory->session != NULL;
    if (!room->silent) {
        room->read = room->chat.count;
    }
    Ask ask = {
        .prompt = prompt.data,
        .session = memory->session,
        .model = by_backup ? member->backup_model : member->model,
        .effort = member->effort,
        .command = member->command,
        .can = member->can
    };
    turn_free(&room->turn);
    turn_start(&room->turn, ai, &ask, room->folder,
               (uint64_t)room->team.timeout_minutes * 60 * 1000);
    buffer_free(&prompt);
}

static bool speaker_label(const Team *team, const char *line)
{
    if (*line != '[') {
        return false;
    }
    for (size_t i = 0; i <= team->count; i++) {
        const char *name = i == team->count ? team->me : team->members[i].name;
        size_t size = strlen(name);
        if (strncmp(line + 1, name, size) == 0 && line[size + 1] == ']'
            && line[size + 2] != '(' && line[size + 2] != '[') {
            return true;
        }
    }
    return false;
}

/* Some models repeat their own name, or go on and play the others too. Keep only their own part. */
static char *own_words(const Room *room, const Member *member, const char *text)
{
    size_t size = strlen(member->name);
    size_t skip = 0;
    if (*text == '[' && strncmp(text + 1, member->name, size) == 0 && text[size + 1] == ']'
        && text[size + 2] != '(' && text[size + 2] != '[') {
        skip = size + 2;
    } else if (strncmp(text, member->name, size) == 0) {
        skip = text[size] == ':' ? size + 1 : strncmp(text + size, "：", 3) == 0 ? size + 3 : 0;
    }
    const char *start = text + skip + strspn(text + skip, " \n");
    Fence fence = {0};
    const char *line = start;
    while (*line != '\0') {
        const char *end = line + strcspn(line, "\n");
        if (!text_fence(&fence, line, end) && fence.mark == 0 && line != start
            && speaker_label(&room->team, line)) {
            break;
        }
        line = end + (*end == '\n');
    }
    size_t length = (size_t)(line - start);
    start = text_trim(start, &length);
    return length == 0 ? copy_text(text) : copy_bytes(start, length);
}

static List take_list(List *list)
{
    List taken = *list;
    *list = (List){0};
    return taken;
}

/* The tokens for this answer alone. */
static Tokens used_tokens(const Room *room)
{
    const Reply *reply = &room->turn.reply;
    if (!room->turn.ai->totals) {
        return room->silent ? tokens_sum(room->silent_tokens, reply->tokens) : reply->tokens;
    }
    Tokens earlier = {.known = true};
    for (size_t i = 0; i < room->chat.count; i++) {
        const Message *message = &room->chat.messages[i];
        if (message->session != NULL && reply->session != NULL
            && strcmp(message->session, reply->session) == 0) {
            earlier = tokens_sum(earlier, message->tokens);
        }
    }
    return tokens_rest(reply->tokens, earlier);
}

static void add_reply(Room *room)
{
    size_t index = (size_t)room->speaker;
    const Member *member = &room->team.members[index];
    Reply *reply = &room->turn.reply;
    char *text = own_words(room, member, reply->text.size != 0 ? reply->text.data
                           : T("（沒有留下文字）", "(no reply)"));
    set_memory(&room->memory[index][room->by_backup], reply->session, room->read);
    room->trouble[index] = (Trouble){0};
    chat_add(&room->chat, (Message){
        .name = copy_text(member->name),
        .text = text,
        .ai = copy_text(room->turn.ai->id),
        .session = reply->session == NULL ? NULL : copy_text(reply->session),
        .seen = room->read,
        .tokens = used_tokens(room),
        .changed = take_list(&reply->changed),
        .ran = take_list(&reply->ran)
    });
    size_t found[MAX_MEMBERS];
    size_t count = team_mentions(&room->team, text, room->speaker, found);
    for (size_t i = 0; i < count; i++) {
        remove_waiting(room, found[i]);
        room->queue[room->waiting++] = found[i];
    }
}

/* Some AIs stop without a word, for example after a command was refused. Then nobody knows
   what happened, so ask for it once. */
static bool ask_for_words(Room *room)
{
    Reply *reply = &room->turn.reply;
    if (reply->text.size != 0 || reply->session == NULL || room->silent) {
        return false;
    }
    List changed = take_list(&reply->changed);
    List ran = take_list(&reply->ran);
    set_memory(&room->memory[room->speaker][room->by_backup], reply->session, room->read);
    room->silent = true;
    room->silent_tokens = reply->tokens;
    begin(room, room->by_backup);
    room->turn.reply.changed = changed;
    room->turn.reply.ran = ran;
    return true;
}

void room_explain(Buffer *out, const Ai *ai, const Member *member, Failure failure)
{
    const char *name = ai_name(ai);
    switch (failure) {
    case FAIL_MISSING:
        if (ai->program == NULL) {
            buffer_format(out, T("找不到要執行的程式：%s", "there is no such program: %s"), member->command);
        } else {
            buffer_format(out, T("這台電腦找不到 %s，要先安裝它的命令列工具（%s）",
                                 "%s is not on this computer. Please install its command-line tool "
                                 "(%s) first"), name, ai->program);
        }
        break;
    case FAIL_LOGIN:
        buffer_format(out, T("%s 還沒有登入，請先%s", "%s is not signed in. Please %s"), name,
                      ai_login(ai));
        break;
    case FAIL_QUOTA:
        buffer_format(out, T("%s 的用量到上限了，要等額度恢復",
                             "%s has reached its usage limit. Wait until the quota resets"), name);
        break;
    case FAIL_MODEL:
        buffer_format(out, T("%s 不能用現在這個模型，請在 .crossplay/team.ini 換一個，"
                             "例如 ai = %s 模型名稱",
                             "%s cannot use this model. Please choose another one in "
                             ".crossplay/team.ini, for example ai = %s model-name"),
                      name, ai->id);
        break;
    case FAIL_TIMEOUT:
        buffer_format(out, T("%s 太久沒有回答", "%s took too long"), name);
        break;
    case FAIL_STOPPED:
        buffer_text(out, T("已經停止", "stopped"));
        break;
    default:
        buffer_format(out, T("%s 發生問題", "%s had a problem"), name);
        break;
    }
}

/* Tells everybody something about a member, or about nobody when the index is -1. */
static void add_notice(Room *room, Buffer *text, int about, bool with_work)
{
    Reply *reply = &room->turn.reply;
    Buffer spaced = {0};
    text_space(&spaced, buffer_string(text));
    chat_add(&room->chat, (Message){
        .text = spaced.data,
        .about = about < 0 ? NULL : copy_text(room->team.members[about].name),
        .changed = with_work ? take_list(&reply->changed) : (List){0},
        .ran = with_work ? take_list(&reply->ran) : (List){0}
    });
    buffer_free(text);
}

void room_join(Room *room, const Member *member)
{
    Buffer text = {0};
    room->team.members[room->team.count++] = *member;
    buffer_format(&text, T("%s（%s，%s）加入了聊天室。", "%s (%s, %s) joined the chat room."),
                  member->name, member->role, ai_name(member->ai));
    add_notice(room, &text, -1, false);
}

static void add_failure(Room *room)
{
    const Member *member = &room->team.members[room->speaker];
    const Reply *reply = &room->turn.reply;
    Buffer text = {0};
    if (reply->failure == FAIL_STOPPED) {
        buffer_format(&text, T("已經請%s停下來。", "%s was asked to stop."), member->name);
    } else if (reply->failure == FAIL_TIMEOUT) {
        buffer_format(&text, T("%s花了超過 %u 分鐘，已經停止。可以把工作拆小一點再試，"
                      "或調高 .crossplay/team.ini 的 timeout_minutes。",
                      "%s took more than %u min and was stopped. Try again with a smaller "
                      "task, or raise timeout_minutes in .crossplay/team.ini."),
                      member->name, room->team.timeout_minutes);
    } else {
        buffer_format(&text, T("%s沒辦法回答：", "%s cannot answer: "), member->name);
        room_explain(&text, room->turn.ai, member, reply->failure);
        buffer_text(&text, T("。", "."));
        if (reply->error.size != 0) {
            buffer_format(&text, T("\n原始訊息：%s", "\nIts own words: %s"), reply->error.data);
        }
    }
    if (reply->failure != FAIL_STOPPED) {
        room->failures++;
        room->trouble[room->speaker] = (Trouble){reply->failure, room->turn.ai};
    }
    add_notice(room, &text, room->speaker, true);
}

/* Tries once more in another way. Returns false when there is nothing left to try. */
static bool try_again(Room *room)
{
    size_t index = (size_t)room->speaker;
    const Member *member = &room->team.members[index];
    const Reply *reply = &room->turn.reply;
    Failure failure = reply->failure;
    if (failure == FAIL_STOPPED || failure == FAIL_TIMEOUT || room->turn.input_failed
        || reply->changed.count != 0 || reply->ran.count != 0) {
        return false;
    }
    room->silent = false;
    if (failure == FAIL_OTHER && room->resumed) {
        /* The AI probably does not have the old conversation any more. */
        set_memory(&room->memory[index][room->by_backup], NULL, 0);
        begin(room, room->by_backup);
        return true;
    }
    if (room->by_backup || member->backup == NULL) {
        room->on_backup[index] = false;
        return false;
    }
    Buffer text = {0};
    buffer_format(&text, T("%s先由 %s 代打：", "%s is now played by %s: "), member->name,
                  ai_name(member->backup));
    room_explain(&text, room->turn.ai, member, failure);
    buffer_text(&text, T("。", "."));
    add_notice(room, &text, room->speaker, false);
    /* An unknown problem may be gone next time. The others will not go away that fast. */
    room->on_backup[index] = failure != FAIL_OTHER;
    begin(room, true);
    return true;
}

static void add_pause_notice(Room *room)
{
    Buffer text = {0};
    buffer_format(&text, T("大家已經連續說了 %u 次，先停下來等%s。還在等著說話的是",
                  "Replies in a row: %u. Now everybody waits for %s. Next in line: "),
                  room->replies, room->team.me);
    for (size_t i = 0; i < room->waiting; i++) {
        buffer_format(&text, "%s%s", i == 0 ? "" : T("、", ", "),
                      room->team.members[room->queue[i]].name);
    }
    buffer_text(&text, T("。", "."));
    add_notice(room, &text, -1, false);
}

bool room_step(Room *room)
{
    if (room->speaker < 0) {
        if (!room_active(room)) {
            return false;
        }
        room->speaker = (int)room->queue[0];
        remove_waiting(room, room->queue[0]);
        room->replies++;
        room->silent = false;
        begin(room, room->on_backup[room->speaker]);
        return true;
    }
    bool changed = turn_poll(&room->turn);
    if (room->turn.working) {
        return changed;
    }
    bool answered = room->turn.reply.failure == FAIL_NONE;
    if (answered ? ask_for_words(room) : try_again(room)) {
        return true;
    }
    if (answered) {
        add_reply(room);
    } else {
        add_failure(room);
    }
    turn_free(&room->turn);
    room->speaker = -1;
    if (room_paused(room)) {
        add_pause_notice(room);
    }
    return true;
}

void room_stop(Room *room)
{
    room->waiting = 0;
    if (room->speaker >= 0) {
        turn_stop(&room->turn);
    }
}

bool room_restart(Room *room)
{
    if (room->speaker >= 0 || !chat_restart(&room->chat)) {
        return false;
    }
    forget_all(room);
    room->waiting = 0;
    room->replies = 0;
    return true;
}
