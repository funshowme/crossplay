#include "room.h"
#include "home.h"
#include "prompt.h"
#include "setup.h"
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

/* A program that speaks ACP may stay in its mode for reading. So a conversation with it only
   goes on with the same rights, and they are saved in front of its id, as in "read:id". */
static void add_mark(Buffer *out, const Ai *ai, Can can)
{
    if (ai->acp != NULL) {
        buffer_format(out, "%s:", team_can_word(can));
    }
}

static char *saved_session(const Ai *ai, Can can, const char *session)
{
    if (session == NULL) {
        return NULL;
    }
    Buffer saved = {0};
    add_mark(&saved, ai, can);
    buffer_text(&saved, session);
    return saved.data;
}

/* Returns NULL when that conversation cannot go on. */
static const char *known_session(const Memory *memory, const Ai *ai, Can can)
{
    Buffer mark = {0};
    add_mark(&mark, ai, can);
    bool fits = memory->session != NULL
        && strncmp(memory->session, buffer_string(&mark), mark.size) == 0;
    const char *session = fits ? memory->session + mark.size : NULL;
    buffer_free(&mark);
    return session == NULL || *session == '\0' ? NULL : session;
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
        /* Nobody knows whether a command was already the same one at that time. */
        if (ai == NULL || ai_own_command(ai)) {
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
    char *data = room_path(folder, "");
    char *lock = room_path(folder, "lock");
    FileResult result = file_is_link(data) ? FILE_ERROR : file_lock(lock, &room->lock);
    free(lock);
    if (result != FILE_OK) {
        free(data);
        buffer_text(problem, result == FILE_BUSY
                    ? T("這個資料夾的聊天室已經在另一個視窗開著了，請先關掉那一個。",
                        "The chat room of this folder is already open in another window. Please "
                        "close that one first.")
                    : T("無法使用 .crossplay 資料夾，請確認你可以在這裡建立檔案。",
                        "The .crossplay folder cannot be used. Please check that you can create "
                        "files here."));
        return false;
    }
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

static void forget_member(Room *room, size_t index)
{
    set_memory(&room->memory[index][0], NULL, 0);
    set_memory(&room->memory[index][1], NULL, 0);
    room->on_backup[index] = false;
    room->trouble[index] = (Trouble){0};
}

static void forget_all(Room *room)
{
    for (size_t i = 0; i < MAX_MEMBERS; i++) {
        forget_member(room, i);
    }
}

void room_close(Room *room)
{
    watch_free(&room->watch);
    turn_free(&room->turn);
    forget_all(room);
    member_free(&room->pending);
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

size_t room_mentions(const Room *room, const char *text, size_t found[MAX_MEMBERS])
{
    size_t all = team_mentions(&room->team, text, MENTION_NOBODY, found);
    size_t count = 0;
    for (size_t i = 0; i < all; i++) {
        if (room_member(room, found[i]) != NULL) {
            found[count++] = found[i];
        }
    }
    return count;
}

size_t room_listener(const Room *room)
{
    if (room->speaker >= 0 && !room->removing) {
        return (size_t)room->speaker;
    }
    bool newest = true;     /* the next one is the last member who spoke before the human */
    for (size_t i = room->chat.count; i-- > 0;) {
        const Message *message = &room->chat.messages[i];
        if (message->name != NULL && message->ai == NULL) {
            size_t found[MAX_MEMBERS];
            if (room_mentions(room, message->text, found) != 0) {
                return found[0];
            }
            newest = true;
        } else if (newest) {
            int index = room_find(room, message->ai != NULL ? message->name : message->about);
            /* This member asked something, was stopped or could not answer. */
            if (index >= 0 && room_member(room, (size_t)index) != NULL
                && (message->ai == NULL || ends_with_question(message->text))) {
                return (size_t)index;
            }
            newest = index < 0;
        }
    }
    return room_member(room, 0) != NULL ? 0 : 1;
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
    size_t count = room_mentions(room, body, found);
    if (count == 0) {
        found[count++] = room_listener(room);
    }
    if (room->speaker < 0 && room->waiting != 0 && room->queue[0] != found[0]) {
        watch_free(&room->watch);       /* a different member will answer first */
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
    const Memory *memory = &room->memory[index][by_backup];
    /* The human can allow more than what is possible on this computer. Everybody should know
       what really works, so that nobody tries it again and again. */
    Team team = room->team;
    for (size_t i = 0; i < team.count; i++) {
        Member *each = &team.members[i];
        const Ai *ai = (i == index ? by_backup : room->on_backup[i]) ? each->backup : each->ai;
        if (each->can == CAN_RUN && ai != NULL && room->no_commands[ai - ais]) {
            each->can = CAN_EDIT;
        }
    }
    const Member *member = &team.members[index];
    const Ai *ai = by_backup ? member->backup : member->ai;
    const char *session = known_session(memory, ai, member->can);
    Buffer prompt = {0};
    if (room->silent) {
        buffer_text(&prompt, prompt_silent());
    } else if (session == NULL) {
        prompt_first(&prompt, &team, index, &room->chat);
    } else {
        prompt_next(&prompt, &team, index, &room->chat, memory->seen, ai);
    }
    room->by_backup = by_backup;
    room->resumed = session != NULL;
    if (!room->silent) {
        room->read = room->chat.count;
    }
    Ask ask = {
        .prompt = prompt.data,
        .session = session,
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
    char *session = saved_session(room->turn.ai, member->can, reply->session);
    set_memory(&room->memory[index][room->by_backup], session, room->read);
    room->trouble[index] = (Trouble){0};
    chat_add(&room->chat, (Message){
        .name = copy_text(member->name),
        .text = text,
        .ai = copy_text(room->turn.ai->id),
        .session = session,
        .seen = room->read,
        .tokens = used_tokens(room),
        .changed = take_list(&reply->changed),
        .ran = take_list(&reply->ran)
    });
    if (room->skip_mentions) {
        return;
    }
    size_t found[MAX_MEMBERS];
    size_t count = team_mentions(&room->team, text, room->speaker, found);
    for (size_t i = 0; i < count; i++) {
        remove_waiting(room, found[i]);
        room->queue[room->waiting++] = found[i];
    }
}

/* The human has changed or removed the speaker. Nothing may start with the old rights then. */
static bool is_changing(const Room *room)
{
    return room->removing || room->pending.name != NULL;
}

/* Some AIs stop without a word, for example after a command was refused. Then nobody knows
   what happened, so ask for it once. */
static bool ask_for_words(Room *room)
{
    size_t index = (size_t)room->speaker;
    Reply *reply = &room->turn.reply;
    if (reply->text.size != 0 || reply->session == NULL || room->silent || is_changing(room)) {
        return false;
    }
    List changed = take_list(&reply->changed);
    List ran = take_list(&reply->ran);
    bool command_started = reply->command_started;
    char *session = saved_session(room->turn.ai, room->team.members[index].can, reply->session);
    set_memory(&room->memory[index][room->by_backup], session, room->read);
    free(session);
    room->silent = true;
    room->silent_tokens = reply->tokens;
    begin(room, room->by_backup);
    room->turn.reply.changed = changed;
    room->turn.reply.ran = ran;
    room->turn.reply.command_started = command_started;
    return true;
}

void room_explain(Buffer *out, const Ai *ai, const Member *member, Failure failure)
{
    const char *name = ai_name(ai);
    switch (failure) {
    case FAIL_MISSING:
        if (ai_own_command(ai)) {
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
        buffer_format(out, T("%s 不能用現在這個模型，請換一個：在聊天室裡打 /edit，"
                             "或改 .crossplay/team.ini 的 ai",
                             "%s cannot use this model. Please choose another one: type /edit in "
                             "the chat room, or change ai in .crossplay/team.ini"), name);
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

const Member *room_member(const Room *room, size_t index)
{
    if (index >= room->team.count) {
        return NULL;
    }
    if ((int)index == room->speaker) {
        if (room->removing) {
            return NULL;
        }
        if (room->pending.name != NULL) {
            return &room->pending;
        }
    }
    return &room->team.members[index];
}

static void take_out(Team *team, size_t index)
{
    team->count--;
    memmove(team->members + index, team->members + index + 1,
            (team->count - index) * sizeof(Member));
    team->members[team->count] = (Member){0};
}

/* A reply can take several calls to the AI. Only its speaker can differ from the last
   team the human saved. This copy borrows the strings for the duration of the save. */
static Team saved_team(const Room *room)
{
    Team team = room->team;
    if (room->removing) {
        take_out(&team, (size_t)room->speaker);
    } else if (room->pending.name != NULL) {
        team.members[room->speaker] = room->pending;
    }
    return team;
}

static size_t saved_index(const Room *room, size_t index)
{
    return room->removing && index > (size_t)room->speaker ? index - 1 : index;
}

static bool different(const char *a, const char *b)
{
    return a == NULL || b == NULL ? a != b : strcmp(a, b) != 0;
}

static void clause(Buffer *text, const char *name)
{
    if (text->size == 0) {
        buffer_format(text, T("%s", "%s "), name);
    } else {
        buffer_text(text, T("，", ", "));
    }
}

static void announce_change(Room *room, const Member *old, const Member *next)
{
    Buffer text = {0};
    if (different(old->name, next->name)) {
        clause(&text, old->name);
        buffer_format(&text, T("改名叫%s", "is now called %s"), next->name);
    }
    if (different(old->role, next->role)) {
        clause(&text, old->name);
        buffer_format(&text, T("現在是%s", "now works as %s"), next->role);
    }
    if (old->ai != next->ai) {
        clause(&text, old->name);
        buffer_format(&text, T("改由%s扮演", "is now played by %s"), ai_name(next->ai));
    } else if (different(old->command, next->command)) {
        clause(&text, old->name);
        buffer_text(&text, T("改用另一個自訂指令", "now uses a different command"));
    }
    if (old->backup != next->backup) {
        clause(&text, old->name);
        if (next->backup == NULL) {
            buffer_text(&text, T("不再請其他 AI 代打", "no longer has a backup"));
        } else {
            buffer_format(&text, T("改由%s代打", "now has %s as a backup"), ai_name(next->backup));
        }
    }
    if (old->can != next->can) {
        clause(&text, old->name);
        buffer_format(&text, T("現在%s", "now %s"), team_can(next));
    }
    if (text.size != 0) {
        buffer_text(&text, T("。", "."));
        add_notice(room, &text, -1, false);
    }
}

/* Takes over the new strings. Every call tells the AI what it may do now, also when it goes on
   with a conversation. */
static void apply_edit(Room *room, size_t index, Member next)
{
    Member *old = &room->team.members[index];
    if (different(old->name, next.name) || old->ai != next.ai || different(old->model, next.model)
        || different(old->command, next.command)) {
        forget_member(room, index);
    } else if (old->backup != next.backup || different(old->backup_model, next.backup_model)) {
        /* The main conversation stays. Never pass a backup's session to a different AI. */
        set_memory(&room->memory[index][1], NULL, 0);
        if (next.backup == NULL) {
            room->on_backup[index] = false;
        }
        if (old->backup != NULL && room->trouble[index].ai == old->backup) {
            room->trouble[index] = (Trouble){0};
        }
    }
    announce_change(room, old, &next);
    member_free(old);
    *old = next;
}

static void apply_removal(Room *room, size_t index)
{
    Buffer text = {0};
    Member *member = &room->team.members[index];
    buffer_format(&text, T("%s離開了聊天室。", "%s left the chat room."), member->name);
    add_notice(room, &text, -1, false);
    member_free(member);
    take_out(&room->team, index);
    if (room->speaker < 0 && room->waiting != 0 && room->queue[0] == index) {
        watch_free(&room->watch);
    }
    remove_waiting(room, index);
    for (size_t i = 0; i < room->waiting; i++) {
        if (room->queue[i] > index) {
            room->queue[i]--;
        }
    }
    if (room->speaker > (int)index) {
        room->speaker--;
    }
    forget_member(room, index);
    size_t last = room->team.count;
    for (size_t i = index; i < last; i++) {
        room->memory[i][0] = room->memory[i + 1][0];
        room->memory[i][1] = room->memory[i + 1][1];
        room->on_backup[i] = room->on_backup[i + 1];
        room->trouble[i] = room->trouble[i + 1];
    }
    room->memory[last][0] = room->memory[last][1] = (Memory){0};
    room->on_backup[last] = false;
    room->trouble[last] = (Trouble){0};
}

static Change missing_member(Buffer *problem)
{
    buffer_text(problem, T("這個角色已經移除了。", "This character has already been removed."));
    return CHANGE_FAILED;
}

enum { NOBODY = -1, THE_HUMAN = -2 };

/* A name must be free both now and after the reply. "except" is the member who gets this name,
   or one of the two words above. */
static bool free_name(const Room *room, const char *name, int except, Buffer *problem)
{
    const char *wrong = team_name_problem(name == NULL ? "" : name);
    if (wrong != NULL) {
        buffer_text(problem, wrong);
        return false;
    }
    Team others = room->team;
    if (except == THE_HUMAN) {
        others.me = NULL;
    } else if (except != NOBODY) {
        take_out(&others, (size_t)except);
    }
    Team changing = {.count = 1, .members = {room->pending}};
    bool taken = except != room->speaker && room->pending.name != NULL && team_has(&changing, name);
    if (taken || team_has(&others, name)) {
        buffer_text(problem, T("這個名字已經有人用了。", "Somebody already has this name."));
        return false;
    }
    return true;
}

bool room_add(Room *room, const Member *member, Buffer *problem)
{
    Team before = saved_team(room);
    Team after = before;
    if (room->team.count == MAX_MEMBERS) {
        buffer_format(problem, T("已經有 %d 個角色了，不能再加。",
                                 "There are %d characters already, which is the most."),
                      MAX_MEMBERS);
        return false;
    }
    after.members[after.count++] = *member;
    if (!free_name(room, member->name, NOBODY, problem)
        || !setup_save(room->folder, &before, &after, problem)) {
        return false;
    }
    Buffer text = {0};
    room->team.members[room->team.count++] = member_copy(member);
    buffer_format(&text, T("%s（%s，%s）加入了聊天室。", "%s (%s, %s) joined the chat room."),
                  member->name, member->role, ai_name(member->ai));
    add_notice(room, &text, -1, false);
    return true;
}

Change room_edit(Room *room, size_t index, const Member *next, Buffer *problem)
{
    if (room_member(room, index) == NULL || next == NULL) {
        return missing_member(problem);
    }
    if (!free_name(room, next->name, (int)index, problem)) {
        return CHANGE_FAILED;
    }
    Team before = saved_team(room);
    Team after = before;
    after.members[saved_index(room, index)] = *next;
    if (!setup_save(room->folder, &before, &after, problem)) {
        return CHANGE_FAILED;
    }
    /* The caller may have borrowed some of the old strings from room_member. */
    Member copy = member_copy(next);
    if ((int)index == room->speaker) {
        member_free(&room->pending);
        room->pending = copy;
        return CHANGE_AFTER_REPLY;
    }
    apply_edit(room, index, copy);
    return CHANGE_NOW;
}

Change room_allow(Room *room, const Can can[MAX_MEMBERS], Buffer *problem)
{
    Team before = saved_team(room);
    Team after = before;
    for (size_t i = 0; i < room->team.count; i++) {
        const Member *member = room_member(room, i);
        if (member != NULL && ai_can_work(member->ai)) {
            after.members[saved_index(room, i)].can = can[i];
        }
    }
    if (!setup_save(room->folder, &before, &after, problem)) {
        return CHANGE_FAILED;
    }
    Change result = CHANGE_NOW;
    for (size_t i = 0; i < room->team.count; i++) {
        const Member *member = room_member(room, i);
        if (member == NULL || !ai_can_work(member->ai) || member->can == can[i]) {
            continue;
        }
        if ((int)i == room->speaker) {
            if (room->pending.name == NULL) {
                room->pending = member_copy(member);
            }
            room->pending.can = can[i];
            result = CHANGE_AFTER_REPLY;
        } else {
            Member old = *member;
            room->team.members[i].can = can[i];
            announce_change(room, &old, member);
        }
    }
    return result;
}

Change room_remove(Room *room, size_t index, Buffer *problem)
{
    if (room_member(room, index) == NULL) {
        return missing_member(problem);
    }
    Team before = saved_team(room);
    if (before.count <= 1) {
        buffer_text(problem, T("不能移除最後一個角色，請先新增別的角色。",
                               "Add another character before removing the last one."));
        return CHANGE_FAILED;
    }
    Team after = before;
    take_out(&after, saved_index(room, index));
    if (!setup_save(room->folder, &before, &after, problem)) {
        return CHANGE_FAILED;
    }
    if ((int)index == room->speaker) {
        member_free(&room->pending);
        room->removing = true;
        return CHANGE_AFTER_REPLY;
    }
    apply_removal(room, index);
    return CHANGE_NOW;
}

bool room_rename_me(Room *room, const char *name, Buffer *problem)
{
    if (!free_name(room, name, THE_HUMAN, problem)) {
        return false;
    }
    Team before = saved_team(room);
    Team after = before;
    after.me = copy_text(name);
    if (!setup_save(room->folder, &before, &after, problem)) {
        free(after.me);
        return false;
    }
    if (different(before.me, after.me)) {
        Buffer text = {0};
        buffer_format(&text, T("%s改名叫%s。", "%s is now called %s."), before.me, after.me);
        add_notice(room, &text, -1, false);
        home_save_name(after.me);
    }
    free(room->team.me);
    room->team.me = after.me;
    return true;
}

/* The AI probably does not have the old conversation any more, so a new one may work. */
static bool can_start_over(const Room *room)
{
    return room->turn.reply.failure == FAIL_OTHER && room->resumed;
}

static bool has_backup(const Room *room)
{
    return !room->by_backup && room->team.members[room->speaker].backup != NULL;
}

/* Nobody does the same work twice. Codex also reads with commands, but when it may only read,
   its sandbox lets them change nothing. With ACP nobody can be sure of that. */
static bool has_begun(const Room *room)
{
    return room->turn.reply.acted && (room->team.members[room->speaker].can != CAN_READ
                                      || room->turn.ai->acp != NULL);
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
        if (has_begun(room) && !room->silent && (can_start_over(room) || has_backup(room))) {
            buffer_text(&text, T("它已經開始改檔案或執行指令，所以沒有自動重做。請先看看做到哪裡。",
                                 " It had already started to change files or run commands, so "
                                 "nobody did it again. Please look first how far it got."));
        }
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
    Failure failure = room->turn.reply.failure;
    /* Without words, somebody has answered already. */
    if (failure == FAIL_STOPPED || failure == FAIL_TIMEOUT || room->turn.input_failed
        || has_begun(room) || room->silent || is_changing(room)) {
        return false;
    }
    if (can_start_over(room)) {
        set_memory(&room->memory[index][room->by_backup], NULL, 0);
        begin(room, room->by_backup);
        return true;
    }
    if (!has_backup(room)) {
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

/* Says once why this AI runs no commands although the human allowed them. */
static void note_commands(Room *room)
{
    const Ai *ai = room->turn.ai;
    const Member *member = &room->team.members[room->speaker];
    if (!room->turn.reply.no_commands || member->can != CAN_RUN || room->no_commands[ai - ais]) {
        return;
    }
    room->no_commands[ai - ais] = true;
    Buffer text = {0};
    buffer_format(&text, T("這台電腦不讓 %s 建立沙箱，所以它不執行指令，%s現在只能看檔案和改檔案。"
                           "處理方法寫在 README 的「角色能做什麼」。",
                           "This computer does not let %s make a sandbox, so it runs no commands. "
                           "For now %s can only read and change files. The README explains what to "
                           "do, under \"What a character may do\"."),
                  ai_name(ai), member->name);
    add_notice(room, &text, room->speaker, false);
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

static bool may_run(const Room *room, const Ai *ai, Can can)
{
    return ai != NULL && ai_can_work(ai) && (ai->acp != NULL || can != CAN_READ)
        && !room->no_commands[ai - ais];
}

enum { WALK_MS = 20 };

/* Leave the speaker unset until the walk ends. The human can still change the queue,
   the members or their permissions between steps. */
static bool ready_to_begin(Room *room)
{
    const Member *next = &room->team.members[room->queue[0]];
    if (!may_run(room, next->ai, next->can) && !may_run(room, next->backup, next->can)) {
        watch_free(&room->watch);
        return true;
    }
    if (!watch_busy(&room->watch)) {
        watch_start(&room->watch, room->folder);
    }
    return watch_step(&room->watch, WALK_MS);
}

bool room_step(Room *room)
{
    if (room->speaker < 0) {
        if (!room_active(room)) {
            watch_free(&room->watch);
            return false;
        }
        if (!ready_to_begin(room)) {
            return false;
        }
        room->speaker = (int)room->queue[0];
        remove_waiting(room, room->queue[0]);
        room->replies++;
        room->silent = false;
        room->skip_mentions = false;
        begin(room, room->on_backup[room->speaker]);
        return true;
    }
    Reply *reply = &room->turn.reply;
    /* Once the second walk starts, all calls for this answer are over. Do not ask
       for words or try a backup again between steps of that walk. */
    if (!watch_busy(&room->watch)) {
        bool changed = turn_poll(&room->turn);
        if (room->turn.working) {
            return changed;
        }
        note_commands(room);
        if (reply->failure == FAIL_NONE ? ask_for_words(room) : try_again(room)) {
            return true;
        }
        if (reply->command_started && !reply->no_commands
            && may_run(room, room->turn.ai, room->team.members[room->speaker].can)) {
            watch_compare(&room->watch, &reply->changed);
            if (watch_busy(&room->watch)) {
                return true;
            }
        }
    } else if (!watch_step(&room->watch, WALK_MS)) {
        return false;
    }
    watch_free(&room->watch);
    if (reply->failure == FAIL_NONE) {
        add_reply(room);
    } else {
        add_failure(room);
    }
    turn_free(&room->turn);
    if (room->removing) {
        apply_removal(room, (size_t)room->speaker);
        room->removing = false;
    } else if (is_changing(room)) {
        apply_edit(room, (size_t)room->speaker, room->pending);
        room->pending = (Member){0};
    }
    room->speaker = -1;
    if (room_paused(room)) {
        add_pause_notice(room);
    }
    return true;
}

const char *room_doing(const Room *room)
{
    const Turn *turn = &room->turn;
    return turn->stopped != FAIL_NONE ? T("正在停下來…", "stopping…")
        : turn->reply.status.size == 0 ? T("正在想…", "thinking…") : turn->reply.status.data;
}

void room_stop(Room *room)
{
    room->waiting = 0;
    if (room->speaker < 0) {
        watch_free(&room->watch);
    } else if (watch_busy(&room->watch)) {
        room->skip_mentions = true;
    } else {
        turn_stop(&room->turn);
    }
}

bool room_restart(Room *room)
{
    if (room->speaker >= 0 || !chat_restart(&room->chat)) {
        return false;
    }
    watch_free(&room->watch);
    forget_all(room);
    room->waiting = 0;
    room->replies = 0;
    return true;
}

bool room_change_team(Room *room, Team *team, Buffer *problem)
{
    if (room->speaker >= 0) {
        buffer_text(problem, T("還有人在回答，請先按 Esc 停止。",
                               "Somebody is still answering. Press Esc first."));
        return false;
    }
    if (team == NULL || team->count == 0 || team->count > MAX_MEMBERS) {
        buffer_text(problem, T("請先填好你的名字和角色。", "Please enter your name and team first."));
        return false;
    }
    Team next = room->team;
    next.count = team->count;
    for (size_t i = 0; i < MAX_MEMBERS; i++) {
        next.members[i] = i < team->count ? team->members[i] : (Member){0};
    }
    if (!setup_change(room->folder, &room->team, &next, problem)) {
        return false;
    }
    if (!room_restart(room)) {
        Buffer ignored = {0};
        setup_change(room->folder, &next, &room->team, &ignored);
        buffer_free(&ignored);
        buffer_text(problem, T("沒辦法把舊的對話移到 .crossplay/old。",
                               "The old conversation could not be moved to .crossplay/old."));
        return false;
    }
    for (size_t i = 0; i < room->team.count; i++) {
        member_free(&room->team.members[i]);
    }
    for (size_t i = 0; i < MAX_MEMBERS; i++) {
        room->team.members[i] = i < team->count ? team->members[i] : (Member){0};
        team->members[i] = (Member){0};
    }
    room->team.count = team->count;
    team->count = 0;
    return true;
}
