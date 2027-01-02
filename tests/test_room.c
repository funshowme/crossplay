/* Conversations between pretend AIs: who speaks, what they get to read, and what happens
   when an AI fails. See mock_ai.c for the "!" lines in the answers. */

#include "check.h"
#include "fake_path.h"
#include "home.h"
#include "prompt.h"
#include "room.h"
#include "setup.h"
#include "text.h"
#include "view.h"

#include <stdlib.h>
#include <time.h>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

static char *work;          /* a folder that is empty when the tests start */
static char *folder;        /* the project of the current test */
static Room room;

static const char team_of_three[] =
    "me = Sam\nmax_turns = 6\n"
    "[小克]\nai = claude\nrole = 隊長\npersona = 沉穩\nbackup = agy\n"
    "[阿德]\nai = codex\nrole = 工程師\ncan = edit\n"
    "[小吉]\nai = agy\nrole = 測試員\ncan = run\n";

static char *path_of(const char *name)
{
    /* Keep the mock's scripts and its record of each call beside the project. */
    bool mock = strcmp(name, "mock") == 0 || strncmp(name, "mock/", 5) == 0;
    Buffer path = {0};
    buffer_format(&path, "%s%c%s", folder, mock ? '-' : '/', name);
    return path.data;
}

static bool exists(const char *name)
{
    Buffer text = {0};
    char *path = path_of(name);
    bool found = file_read(path, &text) != FILE_MISSING;
    buffer_free(&text);
    free(path);
    return found;
}

static void write_text(const char *name, const char *text)
{
    char *path = path_of(name);
    CHECK(file_write(path, text, strlen(text)));
    free(path);
}

/* What the mock received or said. An empty text means that the file does not exist. */
static Buffer read_text(const char *name)
{
    Buffer text = {0};
    char *path = path_of(name);
    file_read(path, &text);
    buffer_text(&text, "");
    free(path);
    return text;
}

static bool contains(const char *name, const char *text)
{
    Buffer all = read_text(name);
    bool found = strstr(all.data, text) != NULL;
    buffer_free(&all);
    return found;
}

static void read_team(Team *team)
{
    Buffer text = read_text(".crossplay/team.ini");
    Buffer problem = {0};
    CHECK(team_parse(team, text.data, &problem));
    buffer_free(&problem);
    buffer_free(&text);
}

static void open_room(void)
{
    Team team;
    read_team(&team);
    Buffer problem = {0};
    CHECK(room_open(&room, folder, &team, &problem));
    CHECK(team.count == 0 && team.me == NULL);
    CHECK_TEXT(buffer_string(&problem), "");
    buffer_free(&problem);
}

static void new_project(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", work, name);
    folder_create(path.data);
    free(folder);
    folder = folder_resolve(path.data);
    buffer_free(&path);
    char *mock = path_of("mock");
    folder_create(mock);
    process_setenv("MOCK_FOLDER", mock);
    free(mock);
}

static void begin(const char *name, const char *roster)
{
    new_project(name);
    char *data = path_of(".crossplay");
    folder_create(data);
    free(data);
    write_text(".crossplay/team.ini", roster);
    open_room();
}

static void end(void)
{
    room_close(&room);
}

/* Goes on until somebody begins to answer. Looking through the project comes first and can
   take more than one step on a slow computer. */
static bool start_turn(void)
{
    uint64_t start = process_now_ms();
    while (!room_step(&room)) {
        if (!watch_busy(&room.watch) || process_now_ms() - start > 10000) {
            return false;
        }
    }
    return true;
}

static void run(void)
{
    uint64_t start = process_now_ms();
    while (room_active(&room) && process_now_ms() - start < 20000) {
        if (!room_step(&room)) {
            process_sleep(5);
        }
    }
    CHECK(!room_active(&room));
}

static void say(const char *text)
{
    room_say(&room, text);
    run();
}

/* The whole conversation, one message after the other. */
static void check_chat(const char *expected)
{
    Buffer text = {0};
    for (size_t i = 0; i < room.chat.count; i++) {
        const Message *message = &room.chat.messages[i];
        buffer_format(&text, "%s: %s\n", message->name == NULL ? "*" : message->name,
                      message->text);
    }
    CHECK_TEXT(buffer_string(&text), expected);
    buffer_free(&text);
}

static void check_file(const char *path, const char *expected)
{
    Buffer text = read_text(path);
    CHECK_TEXT(text.data, expected);
    CHECK(text.size == strlen(expected));
    buffer_free(&text);
}

static void check_name(const char *expected)
{
    char *name = home_name();
    CHECK_TEXT(name, expected);
    free(name);
}

static void test_begin(void)
{
    Team team;
    Buffer problem = {0};
    CHECK(team_parse(&team, "me=Me\nmax_turns=7\ntimeout_minutes=42\n"
                     "[A]\nai=claude\ncan=run\n[B]\nai=codex\nbackup=agy\n", &problem));
    new_project("fresh");
    Team missing = team;
    missing.me = NULL;
    CHECK(!setup_begin(folder, &missing, &problem) && problem.size != 0);
    CHECK(!exists(".crossplay/team.ini"));
    buffer_clear(&problem);
    CHECK(setup_begin(folder, &team, &problem));
    CHECK_TEXT(buffer_string(&problem), "");
    CHECK(exists(".crossplay/team.ini"));
    check_file(".crossplay/.gitignore", "*\n");
    check_name("Me");
    CHECK(home_allows(folder, "A claude run\nB codex read agy\n"));
    Team loaded;
    CHECK(setup_project(folder, false, &loaded) == SETUP_READY);
    CHECK(loaded.count == 2 && loaded.max_turns == 7 && loaded.timeout_minutes == 42);
    CHECK(loaded.members[0].can == CAN_RUN && loaded.members[1].can == CAN_READ);
    team_free(&loaded);
    Buffer old = read_text(".crossplay/team.ini");
    team.members[0].can = CAN_EDIT;
    CHECK(!setup_begin(folder, &team, &problem));
    CHECK(strstr(buffer_string(&problem), "已經有角色") != NULL);
    check_file(".crossplay/team.ini", old.data);
    CHECK(home_allows(folder, "A claude run\nB codex read agy\n"));
    buffer_free(&old);
    buffer_clear(&problem);

    /* A file with no characters yet belongs to the human, down to the last comment. */
    const char *settings = "\xef\xbb\xbf# header\rme=Me\rmax_turns=7\rtimeout_minutes=42\r# end";
    begin("settings", settings);
    end();
    Team other = team;
    other.me = "New";
    CHECK(!setup_begin(folder, &other, &problem));
    CHECK(strstr(buffer_string(&problem), "剛剛被改過") != NULL);
    buffer_clear(&problem);
    other = team;
    other.max_turns++;
    CHECK(!setup_begin(folder, &other, &problem) && problem.size != 0);
    buffer_clear(&problem);
    other = team;
    other.timeout_minutes++;
    CHECK(!setup_begin(folder, &other, &problem) && problem.size != 0);
    check_file(".crossplay/team.ini", settings);
    check_name("Me");
    buffer_clear(&problem);
    CHECK(setup_begin(folder, &team, &problem));
    check_file(".crossplay/team.ini",
        "\xef\xbb\xbf# header\rme=Me\rmax_turns=7\rtimeout_minutes=42\r# end\r"
        "\r[A]\rai = claude\rrole = 隊員\rcan = edit\r"
        "\r[B]\rai = codex\rrole = 隊員\rcan = read\rbackup = agy\r");
    CHECK(home_allows(folder, "A claude edit\nB codex read agy\n"));
    Buffer rc = read_text("../.crossplayrc");
    const char *first = strstr(rc.data, "{\"me\":");
    CHECK(first != NULL && strstr(first + 1, "{\"me\":") == NULL);
    buffer_free(&rc);
    team_free(&team);
    buffer_free(&problem);
}

/* A changed program, permission or model on disk can never slip into the approval. */
static void test_conflict(void)
{
    const char *original = "me=Me\n[A]\nai=claude\n[B]\nai=codex\n";
    begin("conflict", original);
    Buffer problem = {0};
    Can can[MAX_MEMBERS] = {CAN_EDIT, CAN_RUN};
    CHECK(room_allow(&room, can, &problem) == CHANGE_NOW);
    CHECK(home_allows(folder, "A claude edit\nB codex run\n"));
    const char *changed = "me=Me\n[A]\rai=claude\rcan=run\r[B]\rai=custom\rcommand=other\r";
    write_text(".crossplay/team.ini", changed);
    Member next = *room_member(&room, 1);
    next.role = "Writer";
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_FAILED);
    CHECK_TEXT(problem.data, ".crossplay/team.ini 剛剛被改過，請重新打開 crossplay。");
    buffer_clear(&problem);
    can[0] = CAN_RUN;
    CHECK(room_allow(&room, can, &problem) == CHANGE_FAILED);
    buffer_clear(&problem);
    CHECK(room_remove(&room, 0, &problem) == CHANGE_FAILED);
    buffer_clear(&problem);
    CHECK(!room_rename_me(&room, "New", &problem));
    check_file(".crossplay/team.ini", changed);
    CHECK(room.team.count == 2 && room.team.members[0].can == CAN_EDIT);
    CHECK_TEXT(room.team.me, "Me");
    CHECK_TEXT(room.team.members[1].role, USUAL_ROLE);
    CHECK(room.chat.count == 2);
    CHECK(home_allows(folder, "A claude edit\nB codex run\n"));
    CHECK(!home_allows(folder, "A claude run\nB custom read command=other\n"));
    check_name("Me");
    buffer_clear(&problem);
    const char *other = "me=Me\n[A]\nai=claude\ncan=edit\n[B]\nai=codex other\ncan=run\n";
    write_text(".crossplay/team.ini", other);
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_FAILED);
    check_file(".crossplay/team.ini", other);
    const char *comments = "me=Me\n# comment\n[A]\nai=claude\ncan=edit\n"
        "[B]\nai=codex\n# keep\ncan=run\n";
    write_text(".crossplay/team.ini", comments);
    buffer_clear(&problem);
    next.role = "Editor\ncan = run";
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_FAILED);
    check_file(".crossplay/team.ini", comments);
    buffer_clear(&problem);
    next.role = "Editor";
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_NOW);
    CHECK(contains(".crossplay/team.ini", "# comment\n[A]"));
    CHECK(contains(".crossplay/team.ini", "# keep\ncan=run\nrole = Editor\n"));
    CHECK_TEXT(room.chat.messages[2].text, "B 現在是 Editor。");
    buffer_free(&problem);
    end();
}

/* Let the current speaker finish without starting the next one. */
static void finish_reply(void)
{
    uint64_t start = process_now_ms();
    while (room.speaker >= 0 && process_now_ms() - start < 15000) {
        if (!room_step(&room)) {
            process_sleep(5);
        }
    }
    CHECK(room.speaker == -1);
}

static void test_pending(void)
{
    begin("pending", team_of_three);
    Buffer problem = {0};
    write_text("mock/codex-1.txt", "這是原本的我");
    room_say(&room, "@阿德 @小克 @小吉 輪流說");
    CHECK(start_turn() && room.speaker == 1);
    Member next = *room_member(&room, 1);
    next.name = "阿明";
    next.role = "畫家";
    next.model = "new-model";
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_AFTER_REPLY);
    CHECK_TEXT(room.team.members[1].name, "阿德");
    CHECK_TEXT(room_member(&room, 1)->name, "阿明");
    CHECK(contains(".crossplay/team.ini", "[阿明]\nai = codex new-model\nrole = 畫家\n"));
    CHECK(home_allows(folder, "小克 claude read agy\n阿明 codex edit\n小吉 agy run\n"));
    CHECK(room.chat.count == 1);

    /* Editing the same form again borrows the pending strings. A failed save must not
       disturb them, and the names must be unique in both versions of the team. */
    next = *room_member(&room, 1);
    next.name = "小吉";
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_FAILED);
    buffer_clear(&problem);
    CHECK(!room_rename_me(&room, "阿明", &problem));
    CHECK_TEXT(problem.data, "這個名字已經有人用了。");
    buffer_clear(&problem);
    Member third = *room_member(&room, 0);
    third.name = "阿明";
    CHECK(!room_add(&room, &third, &problem) && room.team.count == 3);
    CHECK_TEXT(problem.data, "這個名字已經有人用了。");
    buffer_clear(&problem);
    CHECK(!room_rename_me(&room, "阿德", &problem));
    buffer_clear(&problem);
    CHECK_TEXT(room_member(&room, 1)->role, "畫家");
    next.name = "小德";
    next.role = "設計師";
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_AFTER_REPLY);
    Can can[MAX_MEMBERS] = {CAN_RUN, CAN_READ, CAN_EDIT};
    CHECK(room_allow(&room, can, &problem) == CHANGE_AFTER_REPLY);
    CHECK(room.team.members[1].can == CAN_EDIT && room_member(&room, 1)->can == CAN_READ);
    CHECK(room.team.members[0].can == CAN_RUN && room.team.members[2].can == CAN_EDIT);
    CHECK(room.chat.count == 3);
    CHECK_TEXT(room.chat.messages[1].text, "小克現在可以改檔案，也能執行指令。");
    CHECK_TEXT(room.chat.messages[2].text, "小吉現在可以改檔案。");
    CHECK(room_rename_me(&room, "小林", &problem));
    CHECK_TEXT(room.team.me, "小林");
    check_name("小林");
    CHECK_TEXT(room.chat.messages[3].text, "Sam 改名叫小林。");
    CHECK(room_remove(&room, 0, &problem) == CHANGE_NOW);
    CHECK(room.speaker == 0 && room.waiting == 1 && room.queue[0] == 1);
    CHECK_TEXT(room_member(&room, 0)->name, "小德");
    next = *room_member(&room, 1);
    next.role = "審查員";
    CHECK(room_edit(&room, 1, &next, &problem) == CHANGE_NOW);
    CHECK_TEXT(room.team.members[1].role, "審查員");
    CHECK_TEXT(room.team.members[0].name, "阿德");
    CHECK(home_allows(folder, "小德 codex read\n小吉 agy edit\n"));
    Team saved;
    read_team(&saved);
    CHECK(saved.count == 2 && saved.members[0].can == CAN_READ);
    CHECK_TEXT(saved.members[0].name, "小德");
    CHECK_TEXT(saved.members[0].model, "new-model");
    CHECK_TEXT(saved.me, "小林");
    team_free(&saved);
    size_t count = room.chat.count;
    finish_reply();
    CHECK(room.chat.count == count + 2);
    CHECK_TEXT(room.chat.messages[count].name, "阿德");
    CHECK_TEXT(room.chat.messages[count].text, "這是原本的我");
    CHECK_TEXT(room.chat.messages[count + 1].text, "阿德改名叫小德，現在是設計師，現在只能看檔案。");
    CHECK(room.chat.messages[count + 1].name == NULL && room.chat.messages[count + 1].ai == NULL);
    CHECK_TEXT(room.team.members[0].name, "小德");
    CHECK(room.memory[0][0].session == NULL && room.team.members[0].can == CAN_READ);
    CHECK(contains("mock/codex-1.args", "workspace-write"));
    CHECK(!contains("mock/codex-1.args", "new-model"));
    run();
    CHECK(contains("mock/agy-1.input", "聊天室通知：阿德改名叫小德"));
    say("@小德 再說一次");
    CHECK(!contains("mock/codex-2.args", "resume"));
    CHECK(contains("mock/codex-2.args", "new-model") && contains("mock/codex-2.args", "read-only"));
    CHECK_TEXT(buffer_string(&problem), "");
    buffer_free(&problem);
    end();
}

static void test_removal(void)
{
    begin("remove", "[甲]\nai=claude\n[乙]\nai=agy\n[丙]\nai=codex\n[丁]\nai=claude\nbackup=agy\n");
    Buffer problem = {0};
    room.memory[0][0] = (Memory){copy_text("one"), 1};
    room.memory[1][0] = (Memory){copy_text("two"), 2};
    room.memory[2][0] = (Memory){copy_text("three"), 3};
    room.memory[3][0] = (Memory){copy_text("four"), 4};
    room.memory[3][1] = (Memory){copy_text("four-backup"), 5};
    room.on_backup[3] = true;
    room.trouble[3] = (Trouble){FAIL_LOGIN, ai_find("agy")};
    room_say(&room, "@丙 @乙 @甲 @丁");
    CHECK(start_turn() && room.speaker == 2 && room.waiting == 3);
    room_say(&room, "@丙 再來");
    CHECK(room.waiting == 4 && room.queue[0] == 2);
    Member next = *room_member(&room, 2);
    next.name = "新丙";
    CHECK(room_edit(&room, 2, &next, &problem) == CHANGE_AFTER_REPLY);
    CHECK(room_remove(&room, 2, &problem) == CHANGE_AFTER_REPLY);
    CHECK(room_member(&room, 2) == NULL && room.team.count == 4 && room.speaker == 2);
    CHECK(!contains(".crossplay/team.ini", "丙"));
    CHECK(room_remove(&room, 2, &problem) == CHANGE_FAILED);
    buffer_clear(&problem);
    CHECK(room_remove(&room, 1, &problem) == CHANGE_NOW);
    CHECK(room.speaker == 1 && room.waiting == 3);
    CHECK(room.queue[0] == 1 && room.queue[1] == 0 && room.queue[2] == 2);
    CHECK_TEXT(room.memory[1][0].session, "three");
    CHECK_TEXT(room.memory[2][0].session, "four");
    CHECK_TEXT(room.memory[2][1].session, "four-backup");
    CHECK(room.memory[2][1].seen == 5 && room.on_backup[2] && room.trouble[2].failure == FAIL_LOGIN);
    CHECK(!room.on_backup[3] && room.memory[3][0].session == NULL && room.trouble[3].ai == NULL);

    next = *room_member(&room, 2);
    next.role = "隊長";
    CHECK(room_edit(&room, 2, &next, &problem) == CHANGE_NOW);
    Can can[MAX_MEMBERS] = {CAN_EDIT, CAN_RUN, CAN_EDIT};
    CHECK(room_allow(&room, can, &problem) == CHANGE_NOW);
    CHECK(home_allows(folder, "甲 claude edit\n丁 claude edit agy\n"));
    CHECK(room_remove(&room, 0, &problem) == CHANGE_NOW);
    CHECK(room.speaker == 0 && room.waiting == 2 && room.queue[0] == 0 && room.queue[1] == 1);
    CHECK(room_remove(&room, 1, &problem) == CHANGE_FAILED);
    CHECK(strstr(buffer_string(&problem), "先新增") != NULL);
    CHECK(home_allows(folder, "丁 claude edit agy\n"));
    finish_reply();
    CHECK(room.team.count == 1 && room.waiting == 1 && room.queue[0] == 0);
    CHECK_TEXT(room.team.members[0].name, "丁");
    CHECK_TEXT(room.team.members[0].role, "隊長");
    CHECK(room.team.members[0].can == CAN_EDIT && room.on_backup[0]);
    CHECK(room.trouble[0].failure == FAIL_LOGIN && room.trouble[0].ai == ai_find("agy"));
    CHECK_TEXT(room.memory[0][0].session, "four");
    CHECK_TEXT(room.memory[0][1].session, "four-backup");
    CHECK_TEXT(room.chat.messages[room.chat.count - 2].name, "丙");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text, "丙離開了聊天室。");
    CHECK(!contains(".crossplay/chat.jsonl", "新丙"));
    CHECK(room_remove(&room, 0, &problem) == CHANGE_FAILED);
    CHECK(room_remove(&room, MAX_MEMBERS, &problem) == CHANGE_FAILED);
    CHECK(room_member(&room, 1) == NULL);
    run();
    CHECK(contains("mock/agy-1.args", "four-backup"));
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].name, "丁");
    buffer_free(&problem);
    end();
}

/* A retry, a backup and a silent follow-up can all be parts of a single reply. */
static void test_entire_reply(void)
{
    begin("entire", team_of_three);
    say("你好");
    write_text("mock/claude-2.txt", "!fail thread not found");
    write_text("mock/claude-3.txt", "!fail You've hit your limit");
    write_text("mock/agy-1.txt", "!write task.txt");
    write_text("mock/agy-2.txt", "做完了");
    room_say(&room, "再來");
    CHECK(start_turn() && room.resumed);
    run();
    CHECK(contains("mock/claude-2.args", "claude-session-1"));
    CHECK(!contains("mock/claude-3.args", "--resume"));
    CHECK(contains("mock/claude-3.args", "Read,Glob,Grep\n"));
    CHECK(contains("mock/agy-1.args", "write_file(*)"));
    CHECK(contains("mock/agy-2.args", "write_file(*)"));
    CHECK(contains("mock/agy-2.args", "--conversation\nagy-session-1\n"));
    CHECK(contains("mock/agy-2.input", "沒有留下任何文字"));
    CHECK(room.chat.count == 5 && room.chat.messages[4].changed.count == 1);
    CHECK_TEXT(room.chat.messages[4].name, "小克");
    CHECK_TEXT(room.chat.messages[4].ai, "agy");
    CHECK_TEXT(room.chat.messages[4].text, "做完了");
    CHECK(room.on_backup[0]);
    end();
}

/* What the human has changed or removed meanwhile does not start again the old way. */
static void test_no_retry(void)
{
    begin("no-retry", team_of_three);
    say("你好");
    Buffer problem = {0};
    write_text("mock/claude-2.txt", "!fail thread not found");
    room_say(&room, "再來");
    CHECK(start_turn() && room.resumed);
    Member next = *room_member(&room, 0);
    next.ai = ai_find("codex");
    next.backup = NULL;
    next.can = CAN_RUN;
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_AFTER_REPLY);
    CHECK(home_allows(folder, "小克 codex run\n阿德 codex edit\n小吉 agy run\n"));
    run();
    CHECK(!exists("mock/claude-3.args") && !exists("mock/agy-1.args"));
    check_chat("Sam: 你好\n小克: 收到。\nSam: 再來\n"
               "*: 小克沒辦法回答：Claude 發生問題。\n原始訊息：thread not found\n"
               "*: 小克改由 Codex 扮演，不再請其他 AI 代打，現在可以改檔案，也能在沙箱裡執行指令。\n");
    CHECK(room.team.members[0].ai == ai_find("codex") && !room.on_backup[0]);
    CHECK(room.memory[0][0].session == NULL && room.memory[0][1].session == NULL);
    CHECK(room.trouble[0].failure == FAIL_NONE);
    say("還有一件事");
    CHECK(contains("mock/codex-1.args", "workspace-write") && !contains("mock/codex-1.args", "resume"));
    end();

    /* No backup for somebody who leaves. */
    begin("no-backup", team_of_three);
    write_text("mock/claude-1.txt", "!fail You've hit your limit");
    room_say(&room, "嗨");
    CHECK(start_turn());
    CHECK(room_remove(&room, 0, &problem) == CHANGE_AFTER_REPLY);
    run();
    CHECK(!exists("mock/agy-1.args") && room.team.count == 2);
    end();

    /* Gigi has lost the right to run commands, and nobody asks for more words then. */
    begin("no-words", team_of_three);
    write_text("mock/agy-1.txt", "!write task.txt");
    room_say(&room, "@小吉 嗨");
    CHECK(start_turn());
    next = *room_member(&room, 2);
    next.can = CAN_READ;
    CHECK(room_edit(&room, 2, &next, &problem) == CHANGE_AFTER_REPLY);
    run();
    CHECK(exists("mock/agy-1.args") && !exists("mock/agy-2.args"));
    CHECK_TEXT(room.chat.messages[1].text, "（沒有留下文字）");
    CHECK(room.chat.messages[1].changed.count == 1);
    CHECK(room.team.members[2].can == CAN_READ);
    end();

    begin("stopped", team_of_three);
    write_text("mock/claude.txt", "!sleep 5000");
    room_say(&room, "@大家 聊聊");
    CHECK(start_turn());
    next = *room_member(&room, 0);
    next.name = "新名字";
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_AFTER_REPLY);
    CHECK_TEXT(room_doing(&room), "正在想…");
    room_stop(&room);
    CHECK_TEXT(room_doing(&room), "正在停下來…");
    run();
    check_chat("Sam: @大家 聊聊\n*: 已經請小克停下來。\n*: 小克改名叫新名字。\n");
    CHECK(room.waiting == 0 && room.speaker == -1);
    room_say(&room, "再試一次");
    CHECK(start_turn());
    CHECK(room_remove(&room, 0, &problem) == CHANGE_AFTER_REPLY);
    room_stop(&room);
    run();
    CHECK(room.team.count == 2);
    CHECK_TEXT(room.team.members[0].name, "阿德");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text, "新名字離開了聊天室。");
    end();

    /* Saving has already succeeded even if the window closes before the answer comes. */
    begin("close-pending", team_of_three);
    room_say(&room, "@小吉 嗨");
    CHECK(start_turn());
    next = *room_member(&room, 2);
    next.role = "新職務";
    CHECK(room_edit(&room, 2, &next, &problem) == CHANGE_AFTER_REPLY);
    end();
    open_room();
    CHECK_TEXT(room.team.members[2].role, "新職務");
    end();
    buffer_free(&problem);
}

static void test_edit_memory(void)
{
    begin("memory", team_of_three);
    Buffer problem = {0};
    say("嗨");
    Member next = *room_member(&room, 0);
    next.persona = "說簡單一點";
    next.effort = "low";
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_NOW);
    CHECK(room.chat.count == 2);
    next = *room_member(&room, 0);
    next.role = "產品經理";
    next.can = CAN_EDIT;
    next.backup = ai_find("codex");
    room.memory[0][1] = (Memory){copy_text("old-backup"), 1};
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_NOW);
    CHECK_TEXT(room.memory[0][0].session, "claude-session-1");
    CHECK(room.memory[0][1].session == NULL);
    CHECK(room.chat.count == 3);
    say("再來一次");
    CHECK(contains("mock/claude-2.args", "--resume\nclaude-session-1\n"));
    CHECK(contains("mock/claude-2.args", "Read,Glob,Grep,Edit,Write\n"));
    CHECK(contains("mock/claude-2.args", "--effort\nlow\n"));
    CHECK(contains("mock/claude-2.input", "職務：產品經理\n個性：說簡單一點"));
    next = *room_member(&room, 0);
    next.model = "model";
    room.on_backup[0] = true;
    room.trouble[0] = (Trouble){FAIL_MODEL, next.ai};
    room.memory[0][1] = (Memory){copy_text("backup"), 2};
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_NOW);
    CHECK(room.chat.count == 5);
    CHECK(!room.on_backup[0] && room.trouble[0].failure == FAIL_NONE && room.trouble[0].ai == NULL);
    CHECK(room.memory[0][0].session == NULL && room.memory[0][1].session == NULL);
    say("換了模型");
    CHECK(contains("mock/claude-3.args", "--model\nmodel\n"));
    CHECK(!contains("mock/claude-3.args", "--resume"));
    next = *room_member(&room, 0);
    next.ai = ai_find("custom");
    next.command = "program";
    next.can = CAN_READ;
    next.model = NULL;
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_NOW);
    CHECK(room.memory[0][0].session == NULL);
    room.memory[0][0] = (Memory){copy_text("old"), 1};
    room.on_backup[0] = true;
    room.trouble[0] = (Trouble){FAIL_MISSING, next.ai};
    next = *room_member(&room, 0);
    next.command = "new-program arg";
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_NOW);
    CHECK(!room.on_backup[0] && room.trouble[0].failure == FAIL_NONE);
    CHECK(room.memory[0][0].session == NULL);
    CHECK(home_allows(folder, "小克 custom read codex command=new-program arg\n"
                      "阿德 codex edit\n小吉 agy run\n"));
    CHECK_TEXT(buffer_string(&problem), "");
    buffer_free(&problem);
    end();
}

static void test_permissions(const char *mock)
{
    process_setenv("CROSSPLAY_GROK", mock);
    begin("allow", "[甲]\nai=claude\ncan=run\n[乙]\nai=codex\ncan=run\n[丙]\nai=agy\ncan=run\n"
          "[丁]\nai=opencode\ncan=run\n[戊]\nai=grok\ncan=run\n[己]\nai=custom\ncommand=unused\n");
    const char *ask = "@甲 @乙 @丙 @丁 @戊";
    say(ask);
    room_say(&room, "@甲 還有一件事");
    CHECK(start_turn() && room.speaker == 0);
    Buffer problem = {0};
    Can can[MAX_MEMBERS] = {CAN_READ, CAN_READ, CAN_READ, CAN_READ, CAN_READ, CAN_RUN};
    CHECK(room_allow(&room, can, &problem) == CHANGE_AFTER_REPLY);
    CHECK(room.team.members[0].can == CAN_RUN && room_member(&room, 0)->can == CAN_READ);
    CHECK(room.team.members[5].can == CAN_READ);
    CHECK(home_allows(folder, "甲 claude read\n乙 codex read\n丙 agy read\n丁 opencode read\n"
                      "戊 grok read\n己 custom read command=unused\n"));
    can[1] = CAN_EDIT;
    CHECK(room_allow(&room, can, &problem) == CHANGE_NOW);
    CHECK(room.team.members[1].can == CAN_EDIT && room_member(&room, 0)->can == CAN_READ);
    can[1] = CAN_READ;
    CHECK(room_allow(&room, can, &problem) == CHANGE_NOW);
    run();
    CHECK(contains("mock/claude-2.args", "Bash"));
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text, "甲現在只能看檔案。");
    say(ask);
    CHECK(contains("mock/claude-3.args", "--resume\nclaude-session-1\n"));
    CHECK(contains("mock/claude-3.args", "Read,Glob,Grep\n"));
    CHECK(!contains("mock/claude-3.args", "Bash"));
    CHECK(contains("mock/codex-2.args", "codex-session-1"));
    CHECK(contains("mock/codex-2.args", "sandbox_mode=\"read-only\""));
    CHECK(contains("mock/agy-2.args", "--conversation\nagy-session-1\n"));
    CHECK(contains("mock/agy-2.args", "write_file(*)"));
    CHECK(contains("mock/grok-2.args", "--resume\ngrok-session-1\n"));
    CHECK(contains("mock/grok-2.args", "read_file,grep,list_dir\n"));
    CHECK(contains("mock/opencode-2.args", "--session\nopencode-session-1\n"));
    /* OpenCode receives its rules in the environment, not among the arguments. */
    Launch launch;
    Ask again = {.prompt = "go", .can = room.team.members[3].can, .session = room.memory[3][0].session};
    launch_ask(&launch, room.team.members[3].ai, &again);
    CHECK_TEXT(launch.variable, "OPENCODE_CONFIG_CONTENT");
    CHECK(strstr(launch.value, "\"action\":\"edit\"") != NULL);
    CHECK(strstr(launch.value, "\"action\":\"shell\"") != NULL);
    launch_free(&launch);
    CHECK(room.failures == 0);
    size_t count = room.chat.count;
    can[0] = CAN_RUN;
    can[3] = (Can)99;
    CHECK(room_allow(&room, can, &problem) == CHANGE_FAILED);
    CHECK(room.chat.count == count && room.team.members[0].can == CAN_READ);
    buffer_free(&problem);
    end();
    process_setenv("CROSSPLAY_GROK", "crossplay-no-such-program");
}

static void test_rename(void)
{
    lang_english = true;
    begin("rename", "# team\r\nmax_turns = 4\r\n\r\n[First]\r\nai=claude\r\n[Second]\r\nai=agy");
    Buffer problem = {0};
    CHECK(!room_rename_me(&room, "fiRST", &problem));
    CHECK(strstr(buffer_string(&problem), "already") != NULL);
    buffer_clear(&problem);
    CHECK(!room_rename_me(&room, "Bad name", &problem));
    buffer_clear(&problem);
    CHECK(!room_rename_me(&room, "everyone", &problem));
    buffer_clear(&problem);
    CHECK(room_rename_me(&room, "Guest", &problem));
    check_file(".crossplay/team.ini", "# team\r\nmax_turns = 4\r\nme = Guest\r\n\r\n"
               "[First]\r\nai=claude\r\n[Second]\r\nai=agy");
    check_name("Guest");
    Member next = *room_member(&room, 0);
    next.name = "guest";
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_FAILED);
    buffer_clear(&problem);
    next.name = "Leader";
    next.ai = ai_find("codex");
    next.role = "Designer";
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_NOW);
    CHECK(room_remove(&room, 1, &problem) == CHANGE_NOW);
    CHECK(room_remove(&room, 0, &problem) == CHANGE_FAILED);
    CHECK(strstr(buffer_string(&problem), "Add another") != NULL);
    end();
    open_room();
    check_chat("*: User is now called Guest.\n"
               "*: First is now called Leader, now works as Designer, is now played by Codex.\n"
               "*: Second left the chat room.\n");
    CHECK(room.chat.messages[1].about == NULL);
    end();
    buffer_free(&problem);
    lang_english = false;
}

static void test_chain(void)
{
    begin("chain", team_of_three);
    write_text("mock/claude-1.txt", "請 @阿德 寫 a.c");
    write_text("mock/codex-1.txt", "!write a.c\n!run gcc a.c\n寫好了，@小吉 請檢查");
    write_text("mock/agy-1.txt", "沒問題，謝謝阿德");
    say("做一個程式");
    check_chat("Sam: 做一個程式\n小克: 請 @阿德 寫 a.c\n阿德: 寫好了，@小吉 請檢查\n"
               "小吉: 沒問題，謝謝阿德\n");
    CHECK(room.failures == 0 && !room_paused(&room));
    CHECK_TEXT(room.chat.messages[2].changed.items[0], "a.c");
    CHECK_TEXT(room.chat.messages[2].ran.items[0], "gcc a.c");
    CHECK(room_listener(&room) == 0);

    /* Everybody learns who they are, who else is there and what was said and done. */
    CHECK(contains("mock/claude-1.input", "名字：小克\n職務：隊長\n個性：沉穩\n權限：你只能看檔案。"));
    CHECK(contains("mock/claude-1.input", "@阿德（工程師，"));
    CHECK(!contains("mock/claude-1.input", "@小克（"));
    CHECK(contains("mock/agy-1.input", "[阿德] 寫好了，@小吉 請檢查\\n（改了檔案：a.c）\\n"
                   "（執行了 1 個指令：gcc a.c）"));

    /* The second time only the news are sent, and everybody continues their conversation. */
    write_text("mock/claude-2.txt", "好的，Sam");
    say("@小克 辛苦了");
    CHECK(contains("mock/claude-2.args", "--resume\nclaude-session-1\n"));
    CHECK(contains("mock/claude-2.input", "[小吉] 沒問題"));
    CHECK(contains("mock/claude-2.input", "[Sam] @小克 辛苦了"));
    CHECK(!contains("mock/claude-2.input", "做一個程式"));
    CHECK(!contains("mock/claude-2.input", "請 @阿德 寫 a.c"));

    /* This also works after the room was closed and opened again. */
    end();
    open_room();
    CHECK(room.chat.count == 6);
    CHECK(room_listener(&room) == 0);
    say("@阿德 再改一下");
    CHECK(contains("mock/codex-2.args", "resume\n"));
    CHECK(contains("mock/codex-2.args", "\ncodex-session-1\n"));
    CHECK(contains("mock/codex-2.input", "[小克] 好的，Sam"));

    /* A new conversation starts without any memory. The old one is kept. */
    CHECK(room_restart(&room));
    CHECK(room.chat.count == 0);
    say("新的開始");
    CHECK(!contains("mock/claude-3.args", "--resume"));
    CHECK(!contains("mock/claude-3.input", "辛苦了"));
    CHECK(contains(".crossplay/chat.jsonl", "新的開始"));
    end();
}

static void check_who(const char *expected)
{
    Buffer out = {0};
    view_who(&out, &room.team, &room.chat, (View){0});
    CHECK_TEXT(buffer_string(&out), expected);
    buffer_free(&out);
}

static void test_tokens(void)
{
    begin("tokens", team_of_three);
    write_text("mock/claude-1.txt", "!usage {\"input_tokens\":12000,\"output_tokens\":600}\n好");
    write_text("mock/claude-2.txt", "!fail You've hit your limit");
    write_text("mock/agy-1.txt", "!usage {\"total_tokens\":423,\"output_tokens\":78}\n我來");
    write_text("mock/codex-1.txt", "!usage {\"input_tokens\":0,\"output_tokens\":0}\n收到");
    say("@小克 @阿德 嗨");
    say("@小克 再一次");
    say("@小克 還有嗎");
    CHECK(contains(".crossplay/chat.jsonl", "\"tokens_in\":12000,\"tokens_out\":600"));
    CHECK(contains(".crossplay/chat.jsonl", "\"tokens_in\":345,\"tokens_out\":78"));
    CHECK(contains(".crossplay/chat.jsonl", "\"tokens_in\":0,\"tokens_out\":0"));
    static const char expected[] =
        "  小克  隊長    Claude，只能看檔案（Antigravity 代打）\n"
        "    回答了 3 次 · 輸入 12,345、輸出 678 token（只計其中 2 次）\n"
        "  阿德  工程師  Codex，可以改檔案，也能在沙箱裡執行指令\n"
        "    回答了 1 次 · 輸入 0、輸出 0 token\n"
        "  小吉  測試員  Antigravity，可以改檔案，也能執行指令\n"
        "    還沒回答\n";
    check_who(expected);
    end();
    open_room();
    check_who(expected);

    /* Long names and counts still have to fit in a narrow window. */
    Buffer out = {0};
    View narrow = {.width = 24};
    text_wide_symbols(true);
    view_who(&out, &room.team, &room.chat, narrow);
    for (const char *p = out.data; *p != '\0';) {
        size_t length = strcspn(p, "\n");
        CHECK(text_width(p, length) <= narrow.width);
        p += length + (p[length] == '\n');
    }
    text_wide_symbols(false);
    buffer_free(&out);

    CHECK(room_restart(&room));
    check_who("  小克  隊長    Claude，只能看檔案（Antigravity 代打）\n"
              "    還沒回答\n"
              "  阿德  工程師  Codex，可以改檔案，也能在沙箱裡執行指令\n"
              "    還沒回答\n"
              "  小吉  測試員  Antigravity，可以改檔案，也能執行指令\n"
              "    還沒回答\n");
    end();
}

static void test_large_tokens(void)
{
    begin("large-tokens", "[甲]\nai = opencode\n");
    write_text("mock/opencode-1.txt", "!usage {\"input\":1,\"output\":1}\n!run ls\n"
               "!usage {\"input\":4294967295,\"output\":18446744073709551614}\n好了");
    say("嗨");
    CHECK(contains(".crossplay/chat.jsonl",
                   "\"tokens_in\":4294967296,\"tokens_out\":18446744073709551615"));
    end();
    open_room();
    check_who("  甲  隊員  OpenCode，只能看檔案\n"
              "    回答了 1 次 · 輸入 4,294,967,296、"
              "輸出 18,446,744,073,709,551,615 token\n");
    write_text("mock/opencode-2.txt", "!usage {\"input\":2,\"output\":1}\n好");
    say("再來");
    check_who("  甲  隊員  OpenCode，只能看檔案\n"
              "    回答了 2 次 · 用量總和過大，無法顯示\n");
    end();
}

static void test_missing_tokens(void)
{
    /* The text survived, but only the earlier tool step reported its counts. */
    begin("unfinished-step", "[甲]\nai = opencode\n");
    write_text("mock/opencode-1.txt", "!usage {\"input\":8,\"output\":1}\n!run ls\n"
               "!event {\"type\":\"text\",\"part\":{\"text\":\"好了\"}}\n!exit 0");
    say("嗨");
    check_chat("使用者: 嗨\n甲: 好了\n");
    CHECK(!contains(".crossplay/chat.jsonl", "\"tokens_"));
    end();

    begin("missing-tokens", "[甲]\nai = opencode\n");
    write_text("mock/opencode-1.txt", "!usage {\"input\":1,\"output\":2}");
    write_text("mock/opencode-2.txt", "第二次沒用量");
    write_text("mock/opencode-3.txt", "");
    write_text("mock/opencode-4.txt", "!usage {\"input\":2,\"output\":1}\n"
               "第一次沒用量");
    write_text("mock/opencode-5.txt", "!usage {\"input\":18446744073709551615,"
               "\"output\":0}");
    write_text("mock/opencode-6.txt", "!usage {\"input\":1,\"output\":0}\n超過上限");
    say("一");
    say("二");
    say("三");
    CHECK(!contains(".crossplay/chat.jsonl", "\"tokens_"));
    check_who("  甲  隊員  OpenCode，只能看檔案\n    回答了 3 次\n");
    end();

    /* Codex counts the whole conversation again every time. Only the difference is new. */
    begin("totals", "[甲]\nai = codex\n");
    write_text("mock/codex-1.txt", "!usage {\"input_tokens\":100,\"output_tokens\":5}\n一");
    write_text("mock/codex-2.txt", "!usage {\"input_tokens\":220,\"output_tokens\":15}\n二");
    write_text("mock/codex-3.txt", "!usage {\"input_tokens\":30,\"output_tokens\":1}\n三");
    write_text("mock/codex-4.txt", "!usage {\"input_tokens\":40,\"output_tokens\":2}\n四");
    say("一");
    end();
    open_room();
    say("二");
    check_who("  甲  隊員  Codex，只能看檔案\n    回答了 2 次 · 輸入 220、輸出 15 token\n");
    CHECK(room.chat.messages[3].tokens.input == 120 && room.chat.messages[3].tokens.output == 10);
    /* A smaller total means that Codex started to count again, so nobody knows the difference. */
    say("三");
    CHECK(!room.chat.messages[5].tokens.known);
    CHECK(room_restart(&room));
    say("四");
    CHECK(room.chat.messages[1].tokens.input == 40);
    end();

    /* Keep old and damaged replies, but ignore their counts and those on non-AI messages. */
    write_text(".crossplay/chat.jsonl",
               "{\"from\":\"甲\",\"ai\":\"codex\",\"text\":\"a\"}\n"
               "{\"from\":\"甲\",\"ai\":\"codex\",\"text\":\"b\",\"tokens_in\":1}\n"
               "{\"from\":\"甲\",\"ai\":\"codex\",\"text\":\"c\",\"tokens_out\":2}\n"
               "{\"from\":\"甲\",\"ai\":\"codex\",\"text\":\"d\",\"tokens_in\":-1,"
               "\"tokens_out\":0}\n"
               "{\"from\":\"甲\",\"ai\":\"codex\",\"text\":\"e\",\"tokens_in\":0,"
               "\"tokens_out\":18446744073709551616}\n"
               "{\"from\":\"甲\",\"text\":\"f\",\"tokens_in\":1,\"tokens_out\":1}\n"
               "{\"ai\":\"codex\",\"text\":\"g\",\"tokens_in\":1,\"tokens_out\":1}\n");
    open_room();
    CHECK(room.chat.count == 7);
    for (size_t i = 0; i < room.chat.count; i++) {
        CHECK(!room.chat.messages[i].tokens.known);
    }
    check_who("  甲  隊員  Codex，只能看檔案\n    回答了 5 次\n");
    end();
}

static void test_saved_sessions(void)
{
    begin("sessions", "me = Sam\n[Ann]\nai = claude\nbackup = agy\n"
          "[Bob]\nai = codex\n[Cat]\nai = opencode\n[Dan]\nai = grok\n");
    end();
    write_text(".crossplay/chat.jsonl",
               "{\"from\":\"Ann\",\"ai\":\"claude\",\"session\":\"old\",\"text\":\"a\"}\n"
               "{\"from\":\"Ann\",\"ai\":\"agy\",\"session\":\"backup_1-x\",\"text\":\"b\"}\n"
               "{\"from\":\"Ann\",\"ai\":\"claude\",\"session\":\"--bad\",\"text\":\"c\"}\n"
               "{\"from\":\"Bob\",\"ai\":\"codex\",\"session\":\"old\",\"text\":\"d\"}\n"
               "{\"from\":\"Bob\",\"ai\":\"codex\",\"text\":\"e\"}\n"
               "{\"from\":\"Cat\",\"ai\":\"opencode\",\"session\":\"a b\",\"text\":\"f\"}\n"
               "{\"from\":\"Dan\",\"ai\":\"grok\",\"session\":\"\",\"text\":\"g\"}\n");
    open_room();
    CHECK(room.chat.messages[2].session == NULL);
    CHECK_TEXT(room.memory[0][1].session, "backup_1-x");
    for (size_t i = 0; i < room.team.count; i++) {
        CHECK(room.memory[i][0].session == NULL);
    }
    say("@Ann 嗨");
    CHECK(!contains("mock/claude-1.args", "--resume"));
    CHECK(contains("mock/claude-1.input", "[Ann] c"));
    end();
}

static void test_notices(void)
{
    begin("notices", "me = Sam\n[Ann]\nai = claude\n");
    end();
    write_text(".crossplay/chat.jsonl",
               "{\"from\":\"Ann\",\"ai\":\"claude\",\"session\":\"s1\",\"text\":\"hi\"}\n"
               "{\"ai\":\"claude\",\"session\":\"s2\",\"text\":\"no name\"}\n"
               "{\"from\":\"\",\"ai\":\"claude\",\"text\":\"empty\"}\n"
               "{\"from\":null,\"text\":\"notice\",\"about\":\"Ann\"}\n");
    open_room();
    check_chat("Ann: hi\n*: no name\n*: empty\n*: notice\n");
    for (size_t i = 1; i < room.chat.count; i++) {
        const Message *message = &room.chat.messages[i];
        CHECK(message->name == NULL && message->ai == NULL && message->session == NULL);
    }
    CHECK_TEXT(room.chat.messages[3].about, "Ann");
    say("嗨");
    CHECK(contains("mock/claude-1.args", "--resume\ns1\n"));
    CHECK(contains("mock/claude-1.input", "（聊天室通知：no name）"));
    end();
}

static void test_code_blocks(void)
{
    begin("code", team_of_three);
    write_text("mock/claude-1.txt", "[小克] 範例\n```ini\n[小克]\nai = claude\n[Sam]\n```\n"
               "說完了\n[阿德] 多說的話");
    write_text("mock/claude-2.txt", "~~~~\n[阿德]\n~~~\n[Sam]\n@阿德");
    write_text("mock/claude-3.txt", "```code```\n[Sam] 多說的話");
    write_text("mock/claude-4.txt", "[小克](https://a.b)\n[阿德](https://c.d) 說明\n[Sam][ref]\n"
               "[阿德] 替別人說");
    say("一");
    say("二");
    say("三");
    say("四");
    end();
    open_room();
    check_chat("Sam: 一\n小克: 範例\n```ini\n[小克]\nai = claude\n[Sam]\n```\n說完了\n"
               "Sam: 二\n小克: ~~~~\n[阿德]\n~~~\n[Sam]\n@阿德\n"
               "Sam: 三\n小克: ```code```\n"
               "Sam: 四\n小克: [小克](https://a.b)\n[阿德](https://c.d) 說明\n[Sam][ref]\n");
    end();
}

static void test_order(void)
{
    begin("order", team_of_three);
    write_text("mock/codex-1.txt", "@小克 換你");
    room_say(&room, "@阿德 @小吉 各說一句");
    CHECK(start_turn());
    CHECK(room.speaker == 1);
    /* The human interrupts. That goes to the one who is speaking, before the others. */
    room_say(&room, "等一下");
    CHECK(room.waiting == 2 && room.queue[0] == 1 && room.queue[1] == 2);
    run();
    check_chat("Sam: @阿德 @小吉 各說一句\nSam: 等一下\n阿德: @小克 換你\n阿德: 收到。\n"
               "小吉: 收到。\n小克: 收到。\n");
    /* Codex had not read the interruption in its first turn. */
    CHECK(contains("mock/codex-2.input", "[Sam] 等一下"));

    write_text("mock/claude-2.txt", "[小克] 我是小克\n[阿德] 我假裝是阿德");
    say("@小克 你是誰");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text, "我是小克");
    end();
}

/* Who gets a message without a mention. */
static void test_listener(void)
{
    begin("listener", team_of_three);
    CHECK(room_listener(&room) == 0);
    write_text("mock/codex-1.txt", "為什麼？因為比較快。\n改好了");
    say("@阿德 改一下");
    CHECK(room_listener(&room) == 1);
    /* The human goes on talking to the same member. */
    write_text("mock/codex-2.txt", "@小吉 請看一下");
    write_text("mock/agy-1.txt", "有兩種做法。\n要用哪一種？");
    say("再改一下");
    CHECK_TEXT(room.chat.messages[room.chat.count - 2].name, "阿德");
    /* A question has to be answered to the one who asked. */
    CHECK(room_listener(&room) == 2);
    write_text("mock/agy-2.txt", "了解，@小克 決定了");
    say("第一種");
    CHECK_TEXT(room.chat.messages[room.chat.count - 2].name, "小吉");
    CHECK(room_listener(&room) == 2);
    /* After everybody spoke it is the turn of the first member. */
    say("@大家 有意見嗎");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].name, "小吉");
    CHECK(room_listener(&room) == 0);
    end();
}

/* Who leaves after the answer gets no new messages. */
static void test_leaving(void)
{
    begin("leaving", team_of_three);
    Buffer problem = {0};
    size_t found[MAX_MEMBERS];
    room_say(&room, "@小克 嗨");
    CHECK(start_turn() && room.speaker == 0);
    CHECK(room_listener(&room) == 0);
    CHECK(room_mentions(&room, "@阿德 @小克", found) == 2 && found[0] == 1 && found[1] == 0);
    CHECK(room_remove(&room, 0, &problem) == CHANGE_AFTER_REPLY);
    CHECK(room_mentions(&room, "@阿德 @小克", found) == 1 && found[0] == 1);
    CHECK(room_mentions(&room, "@小克", found) == 0);
    CHECK(room_mentions(&room, "@大家", found) == 2 && found[0] == 1 && found[1] == 2);
    CHECK(room_listener(&room) == 1);
    room_say(&room, "@小克 還在嗎");
    CHECK(room.waiting == 1 && room.queue[0] == 1);
    room_say(&room, "@小克 @小吉 還在嗎");
    CHECK(room.waiting == 2 && room.queue[0] == 2 && room.queue[1] == 1);
    run();
    CHECK(room.team.count == 2 && !exists("mock/claude-2.args"));
    CHECK(exists("mock/codex-1.args") && exists("mock/agy-1.args"));
    end();
    buffer_free(&problem);
}

static void test_limit(void)
{
    begin("limit", "me = Sam\nmax_turns = 3\n[甲]\nai = claude\n[乙]\nai = codex\n");
    write_text("mock/claude.txt", "@乙 你說");
    write_text("mock/codex.txt", "@甲 你說");
    say("聊天吧");
    CHECK(room_paused(&room));
    check_chat("Sam: 聊天吧\n甲: @乙 你說\n乙: @甲 你說\n甲: @乙 你說\n"
               "*: 大家已經連續說了 3 次，先停下來等 Sam。還在等著說話的是乙。\n");
    room_continue(&room);
    run();
    CHECK(room.chat.count == 9 && room_paused(&room));
    /* A new message takes over from those who were waiting. */
    write_text("mock/codex.txt", "好");
    say("@乙 停");
    CHECK(room.chat.count == 11 && !room_paused(&room));
    end();
}

static void test_backup(void)
{
    begin("backup", team_of_three);
    write_text("mock/claude-1.txt", "!fail You've hit your limit");
    write_text("mock/agy-1.txt", "我來代替");
    write_text("mock/agy-2.txt", "還是我");
    say("嗨");
    check_chat("Sam: 嗨\n*: 小克先由 Antigravity 代打：Claude 的用量到上限了，要等額度恢復。\n"
               "小克: 我來代替\n");
    CHECK_TEXT(room.chat.messages[2].ai, "agy");
    CHECK(room.failures == 0);
    CHECK(contains("mock/agy-1.input", "名字：小克"));
    CHECK(contains("mock/agy-1.args", "write_file(*)"));

    /* The limit is still reached, so Claude is not asked again for now. */
    say("再來");
    CHECK(contains("mock/agy-2.args", "--conversation\nagy-session-1\n"));
    Buffer second = read_text("mock/claude-2.args");
    CHECK(second.size == 0);
    buffer_free(&second);

    /* The other character of the same AI has its own conversation. */
    say("@小吉 嗨");
    CHECK(!contains("mock/agy-3.args", "--conversation"));
    CHECK(contains("mock/agy-3.input", "名字：小吉"));

    /* Nobody can replace Codex here. */
    write_text("mock/codex-1.txt", "!fail not logged in");
    say("@阿德 嗨");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text,
               "阿德沒辦法回答：Codex 還沒有登入，請先執行 codex login。\n原始訊息：not logged in");
    CHECK(room.failures == 1);
    CHECK(room_listener(&room) == 1);
    end();
}

static void test_problems(void)
{
    begin("problems", team_of_three);
    say("@阿德 嗨");
    /* The old conversation is gone, so it starts a new one with the whole chat. */
    write_text("mock/codex-2.txt", "!fail thread not found");
    write_text("mock/codex-3.txt", "我回來了");
    say("還在嗎");
    CHECK(contains("mock/codex-2.args", "codex-session-1"));
    CHECK(!contains("mock/codex-3.args", "codex-session-1"));
    CHECK(contains("mock/codex-3.input", "[Sam] @阿德 嗨"));
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text, "我回來了");

    /* After real work nothing is tried a second time. */
    write_text("mock/codex-4.txt", "!write b.c\n!fail something broke");
    say("改 b.c");
    const Message *last = &room.chat.messages[room.chat.count - 1];
    CHECK_TEXT(last->text, "阿德沒辦法回答：Codex 發生問題。它已經開始改檔案或執行指令，"
               "所以沒有自動重做。請先看看做到哪裡。\n原始訊息：something broke");
    CHECK(last->changed.count == 1 && last->name == NULL);

    /* A crash, where the program only complains on stderr. */
    write_text("mock/codex-5.txt", "!stderr starting\n!stderr Error: disk is full\n!exit 3");
    write_text("mock/codex-6.txt", "!stderr starting\n!stderr Error: disk is full\n!exit 3");
    say("嗯");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text,
               "阿德沒辦法回答：Codex 發生問題。\n原始訊息：Error: disk is full");

    /* The human stops it. */
    write_text("mock/claude-1.txt", "!sleep 9000\n太晚了");
    room_say(&room, "@小克 @小吉 慢慢來");
    CHECK(start_turn());
    process_sleep(200);
    uint64_t start = process_now_ms();
    room_stop(&room);
    run();
    CHECK(process_now_ms() - start < 4000);
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text, "已經請小克停下來。");
    CHECK(room.waiting == 0);

    /* Only one window may use a room. */
    Room other;
    Buffer problem = {0};
    Team team;
    read_team(&team);
    CHECK(!room_open(&other, folder, &team, &problem));
    CHECK(team.count != 0 && team.me != NULL);
    team_free(&team);
    CHECK_TEXT(buffer_string(&problem),
               "這個資料夾的聊天室已經在另一個視窗開著了，請先關掉那一個。");
    buffer_free(&problem);
    end();
}

#ifndef _WIN32
static void test_roster_links(void)
{
    const char *ini = "me=Me\n[A]\nai=claude\n";
    begin("linked-team", ini);
    Buffer problem = {0};
    char *path = path_of(".crossplay/team.ini");
    char *mine = path_of("mine.txt");
    CHECK(rename(path, mine) == 0 && symlink("../mine.txt", path) == 0);
    Member next = *room_member(&room, 0);
    next.can = CAN_RUN;
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_FAILED);
    CHECK(room.team.members[0].can == CAN_READ && room.chat.count == 0);
    buffer_clear(&problem);
    CHECK(!room_rename_me(&room, "Different", &problem));
    buffer_clear(&problem);
    next.name = "B";
    CHECK(!room_add(&room, &next, &problem) && room.team.count == 1);
    check_file("mine.txt", ini);
    CHECK(!home_allows(folder, "A claude run\n"));
    free(path);
    free(mine);
    end();

    begin("linked-folder", ini);
    char *data = path_of(".crossplay");
    char *real = path_of("real");
    CHECK(rename(data, real) == 0 && symlink("real", data) == 0);
    Can can[MAX_MEMBERS] = {CAN_RUN};
    buffer_clear(&problem);
    CHECK(room_allow(&room, can, &problem) == CHANGE_FAILED);
    check_file("real/team.ini", ini);
    CHECK(room.team.members[0].can == CAN_READ && room.chat.count == 0);
    end();
    Team team;
    read_team(&team);
    path = path_of("real/team.ini");
    file_remove(path);
    buffer_clear(&problem);
    CHECK(!setup_begin(folder, &team, &problem));
    CHECK(!exists("real/team.ini") && !contains("real/.gitignore", "*"));
    buffer_clear(&problem);
    Room other;
    CHECK(!room_open(&other, folder, &team, &problem));
    team_free(&team);
    buffer_free(&problem);
    free(path);
    free(real);
    free(data);
}

/* Something the AI started may outlive it and never be quiet. */
static void test_noise(void)
{
    begin("noise", "me = Sam\n[甲]\nai = claude\n");
    write_text("mock/claude.txt", "!noise\n!sleep 60000");
    room_say(&room, "啟動伺服器");
    uint64_t start = process_now_ms();
    while (process_now_ms() - start < 300) {
        room_step(&room);
        process_sleep(5);
    }
    room_stop(&room);
    run();
    CHECK(process_now_ms() - start < 3000);
    CHECK_TEXT(room.chat.messages[1].text, "已經請甲停下來。");
    end();
}

/* The chat of a downloaded project could be a link to a file of the human. */
static void test_linked_chat(void)
{
    begin("linked", "me = Sam\n[甲]\nai = claude\n");
    end();
    write_text("mine.txt", "no line break");
    char *path = path_of(".crossplay/chat.jsonl");
    CHECK(symlink("../mine.txt", path) == 0);
    Room other;
    Team team;
    Buffer problem = {0};
    read_team(&team);
    CHECK(!room_open(&other, folder, &team, &problem));
    CHECK_TEXT(buffer_string(&problem), "讀不到 .crossplay/chat.jsonl。");
    Buffer text = read_text("mine.txt");
    CHECK_TEXT(text.data, "no line break");
    buffer_free(&text);
    buffer_free(&problem);
    team_free(&team);

    /* The link can also appear while the room is open. */
    file_remove(path);
    open_room();
    CHECK(symlink("../mine.txt", path) == 0);
    say("嗨");
    CHECK(!room.chat.saved && !contains("mine.txt", "嗨"));
    end();
    free(path);
}
#endif

/* Who only works and says nothing is asked once what came out of it. */
static void test_silent(void)
{
    begin("silent", team_of_three);
    write_text("mock/codex-1.txt", "!write c.c\n!run gcc c.c\n"
               "!usage {\"input_tokens\":70,\"output_tokens\":3}");
    write_text("mock/codex-2.txt", "!run make\n!usage {\"input_tokens\":150,\"output_tokens\":20}\n"
               "寫好了，@小吉 請檢查");
    write_text("mock/agy-1.txt", "!usage {\"total_tokens\":73,\"output_tokens\":3}");
    write_text("mock/agy-2.txt", "!usage {\"total_tokens\":165,\"output_tokens\":15}");
    say("@阿德 寫 c.c");
    check_chat("Sam: @阿德 寫 c.c\n阿德: 寫好了，@小吉 請檢查\n小吉: （沒有留下文字）\n");
    CHECK(contains("mock/codex-2.args", "\ncodex-session-1\n"));
    CHECK(contains("mock/codex-2.input", "沒有留下任何文字"));
    CHECK(room.chat.messages[1].changed.count == 1 && room.chat.messages[1].ran.count == 2);
    CHECK(contains(".crossplay/chat.jsonl", "\"tokens_in\":150,\"tokens_out\":20"));
    CHECK(contains(".crossplay/chat.jsonl", "\"tokens_in\":220,\"tokens_out\":18"));

    /* What the human says meanwhile is still news for the next turn. */
    write_text("mock/codex-3.txt", "");
    write_text("mock/codex-4.txt", "!sleep 300\n好了");
    room_say(&room, "@阿德 再一次");
    CHECK(start_turn());
    room_say(&room, "還有這個");
    run();
    CHECK(!contains("mock/codex-4.input", "還有這個"));
    CHECK(contains("mock/codex-5.input", "[Sam] 還有這個"));

    /* When that does not work either, the work is still shown. */
    write_text("mock/codex-6.txt", "!write d.c");
    write_text("mock/codex-7.txt", "!fail usage limit reached");
    say("@阿德 寫 d.c");
    const Message *last = &room.chat.messages[room.chat.count - 1];
    CHECK_TEXT(last->text, "阿德沒辦法回答：Codex 的用量到上限了，要等額度恢復。\n"
               "原始訊息：usage limit reached");
    CHECK(last->changed.count == 1);
    end();
}

/* Who does not even find the words when asked is not asked everything again and again. */
static void test_silent_end(void)
{
    begin("silent-end", team_of_three);
    say("你好");
    write_text("mock/claude.txt", "");
    for (int i = 3; i < 12; i += 2) {
        Buffer name = {0};
        buffer_format(&name, "mock/claude-%d.txt", i);
        write_text(name.data, "!fail thread not found");
        buffer_free(&name);
    }
    say("再來");
    CHECK(exists("mock/claude-3.args") && !exists("mock/claude-4.args"));
    CHECK(!exists("mock/agy-1.args"));
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text,
               "小克沒辦法回答：Claude 發生問題。\n原始訊息：thread not found");
    end();
}

#define ACP_RUNS(status) "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{" \
    "\"sessionId\":\"acp-session-1\",\"update\":{\"sessionUpdate\":\"tool_call\"," \
    "\"toolCallId\":\"1\",\"kind\":\"execute\",\"status\":\"" status "\"," \
    "\"rawInput\":{\"command\":\"make\"}}}}"

/* A backup must not do the same work again, also when nobody heard the end of it. */
static void test_begun(const char *mock)
{
    begin("begun", "me = Sam\n[小克]\nai = claude\nbackup = agy\ncan = run\n");
    write_text("mock/claude-1.txt", "!event {\"type\":\"assistant\",\"message\":{\"content\":["
               "{\"type\":\"tool_use\",\"id\":\"1\",\"name\":\"Bash\","
               "\"input\":{\"command\":\"make install\"}}]}}\n!stderr out of memory\n!exit 3");
    say("裝起來");
    CHECK(!exists("mock/claude-2.args") && !exists("mock/agy-1.args"));
    CHECK_TEXT(room.chat.messages[1].text, "小克沒辦法回答：Claude 發生問題。它已經開始改檔案或執行指令，"
               "所以沒有自動重做。請先看看做到哪裡。\n原始訊息：out of memory");
    end();

    /* Codex also reads with commands. When it may only read, they cannot change anything. */
    for (int can = CAN_READ; can <= CAN_EDIT; can++) {
        Buffer roster = {0};
        buffer_format(&roster, "me = Sam\n[阿德]\nai = codex\nbackup = claude\ncan = %s\n",
                      team_can_word((Can)can));
        begin(can == CAN_READ ? "codex-reads" : "codex-works", roster.data);
        write_text("mock/codex-1.txt", "!event {\"type\":\"item.completed\",\"item\":{\"type\":"
                   "\"command_execution\",\"command\":\"cat a.c\",\"exit_code\":0}}\n"
                   "!fail You've hit your usage limit");
        write_text("mock/codex-2.txt", "!fail You've hit your usage limit");
        say("嗨");
        CHECK(exists("mock/claude-1.args") == (can == CAN_READ));
        if (can == CAN_EDIT) {
            /* One more word from the human is enough, and the backup knows what was done. */
            say("繼續");
            CHECK(contains("mock/claude-1.input", "cat a.c"));
            CHECK_TEXT(room.chat.messages[room.chat.count - 1].ai, "claude");
        }
        end();
        buffer_free(&roster);
    }

    /* What an ACP program only wants to do has not begun, until Crossplay allows it. */
    static const char *const scripts[] = {
        "!event " ACP_RUNS("pending") "\n!exit 3",
        "!ask execute make\n!exit 3",
        "!event " ACP_RUNS("in_progress") "\n!exit 3",
        "!ask execute make\n!exit 3"
    };
    static const char *const names[] = {"only-wants", "was-refused", "has-begun", "was-allowed"};
    for (int i = 0; i < 4; i++) {
        Buffer roster = {0};
        buffer_format(&roster, "me = Sam\n[小波]\nai = acp\ncommand = \"%s\" --acp\nbackup = claude\n"
                      "can = %s\n", mock, i == 3 ? "run" : "read");
        begin(names[i], roster.data);
        write_text("mock/acp-1.txt", scripts[i]);
        say("嗨");
        CHECK(exists("mock/claude-1.args") == (i < 2));
        end();
        buffer_free(&roster);
    }
}

static void test_missing(void)
{
    begin("missing", "me = Sam\n[甲]\nai = grok\n[乙]\nai = grok\nbackup = opencode\n");
    say("@甲 嗨");
    CHECK_TEXT(room.chat.messages[1].text,
               "甲沒辦法回答：這台電腦找不到 Grok，要先安裝它的命令列工具（grok）。");
    say("@乙 嗨");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text, "收到。");
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].ai, "opencode");
    end();
}

/* Grok reads its prompt from a file, which must not stay behind. */
static void test_grok(const char *mock)
{
    process_setenv("CROSSPLAY_GROK", mock);
    begin("grok", "me = Sam\n[甲]\nai = grok\n");
    write_text("mock/grok-1.txt", "嗨 Sam");
    say("嗨");
    CHECK_TEXT(room.chat.messages[1].text, "嗨 Sam");
    CHECK(contains("mock/grok-1.input", "[Sam] 嗨"));
    CHECK(contains("mock/grok-1.args", "/.crossplay/prompt-"));
    Buffer arguments = read_text("mock/grok-1.args");
    char *path = strstr(arguments.data, "--prompt-file\n") + strlen("--prompt-file\n");
    path[strcspn(path, "\n")] = '\0';
    Buffer text = {0};
    CHECK(file_read(path, &text) == FILE_MISSING);
    buffer_free(&text);
    buffer_free(&arguments);
    end();
}

/* When the prompt cannot be saved, nobody may be asked to read it. */
static void test_unsaved_prompt(const char *mock)
{
    process_setenv("CROSSPLAY_GROK", mock);
    begin("unsaved", "me = Sam\n[甲]\nai = grok\nbackup = claude\n");
    /* A program that crashed left this behind. It must stay as it is. */
    char name[64];
    for (int i = 1; i <= 20; i++) {
        snprintf(name, sizeof(name), ".crossplay/prompt-%d.txt", i);
        write_text(name, "old");
    }
    say("嗨");
    for (int i = 1; i <= 20; i++) {
        snprintf(name, sizeof(name), ".crossplay/prompt-%d.txt", i);
        CHECK(contains(name, "old"));
    }
    CHECK_TEXT(room.chat.messages[1].text, "收到。");
    CHECK(contains("mock/grok-1.input", "[Sam] 嗨"));

    /* There is no .crossplay in this folder, so the file cannot be written. */
    char *other = path_of("mock");
    Turn turn;
    Ask ask = {.prompt = "嗨"};
    turn_start(&turn, ai_find("grok"), &ask, other, 5000);
    CHECK(!turn.working && turn.input_failed);
    CHECK(turn.reply.failure == FAIL_OTHER);
    CHECK(strstr(buffer_string(&turn.reply.error), "沒辦法把訊息寫進 .crossplay") != NULL);
    while (turn.working) {
        turn_poll(&turn);
    }
    CHECK(!contains("mock/grok-2.args", "--prompt-file"));
    turn_free(&turn);

    /* The reason is shown. Another try or the backup would only hide it, and Grok still
       remembers the conversation. */
    free(room.folder);
    room.folder = other;
    say("還在嗎");
    CHECK(room.chat.count == 4 && room.failures == 1);
    CHECK_TEXT(room.chat.messages[room.chat.count - 1].text,
               "甲沒辦法回答：Grok 發生問題。\n原始訊息：沒辦法把訊息寫進 .crossplay 資料夾，"
               "請確認磁碟還有空間，而且你可以在那裡建立檔案");
    CHECK_TEXT(room.memory[0][0].session, "grok-session-1");
    end();
}

/* How many archives of the last few seconds have this text. Their names have the time in them. */
static int count_archives(time_t from, const char *text)
{
    int count = 0;
    for (time_t now = from; now <= time(NULL); now++) {
        char start[64];
        strftime(start, sizeof(start), "chat-%Y%m%d-%H%M%S", localtime(&now));
        for (int i = 1; i <= 9; i++) {
            char name[128];
            char number[16] = "";
            if (i > 1) {
                snprintf(number, sizeof(number), "-%d", i);
            }
            snprintf(name, sizeof(name), ".crossplay/old/%s%s.jsonl", start, number);
            count += contains(name, text);
        }
    }
    return count;
}

/* Several new conversations in the same second must not replace each other. */
static void test_archive(void)
{
    begin("archive", "me = Sam\n[甲]\nai = claude\n");
    time_t start = time(NULL);
    static const char *const words[] = {"第一次", "第二次", "第三次", "第四次"};
    for (size_t i = 0; i < 4; i++) {
        chat_add(&room.chat, (Message){.name = copy_text("Sam"), .text = copy_text(words[i])});
        CHECK(room_restart(&room));
        CHECK(room.chat.count == 0);
    }
    for (size_t i = 0; i < 4; i++) {
        CHECK(count_archives(start, words[i]) == 1);
    }
    /* Without the file there is nothing to put away, and the chat stays. */
    say("嗨");
    char *path = path_of(".crossplay/chat.jsonl");
    file_remove(path);
    free(path);
    CHECK(!room_restart(&room));
    CHECK(room.chat.count == 2);
    end();
}

/* A character that the human makes while the others are already talking. */
static void test_join(void)
{
    begin("join", "me = Sam\n[小艾]\nai = claude\nrole = 企劃\n");
    write_text("mock/claude-1.txt", "!sleep 300\n你好");
    room_say(&room, "嗨");
    CHECK(start_turn());
    Member member = {.name = "小艾", .role = "測試員", .ai = ai_find("claude"), .can = CAN_EDIT};
    Buffer problem = {0};
    CHECK(!room_add(&room, &member, &problem));
    CHECK_TEXT(buffer_string(&problem), "這個名字已經有人用了。");
    buffer_clear(&problem);
    member.name = "小吉";
    CHECK(room_add(&room, &member, &problem) && problem.size == 0);
    check_file(".crossplay/team.ini", "me = Sam\n[小艾]\nai = claude\nrole = 企劃\n"
               "\n[小吉]\nai = claude\nrole = 測試員\ncan = edit\n");
    CHECK(home_allows(folder, "小艾 claude read\n小吉 claude edit\n"));
    CHECK(room.team.count == 2 && room.speaker == 0);
    run();
    check_chat("Sam: 嗨\n*: 小吉（測試員，Claude）加入了聊天室。\n小艾: 你好\n");
    /* The message without a name still goes to the first member. */
    CHECK(room_listener(&room) == 0);
    CHECK(contains("mock/claude-1.input", "權限：你只能看檔案。現在沒有人可以動手改檔案，"
                   "需要時請告訴Sam。"));

    /* The same AI plays both, but each of them has a conversation of its own. */
    write_text("mock/claude-2.txt", "@小吉 換你");
    write_text("mock/claude-3.txt", "我來了");
    say("介紹一下新人");
    CHECK(contains("mock/claude-2.args", "claude-session-1"));
    CHECK(contains("mock/claude-2.input", "聊天室通知：小吉（測試員，Claude）加入了聊天室。"));
    CHECK(contains("mock/claude-2.input", "可以找的隊友：@小吉（測試員，可以改檔案）"));
    CHECK(contains("mock/claude-2.input", "需要動手做時，請有權限的隊友幫忙。"));
    CHECK(!contains("mock/claude-3.args", "--resume"));
    CHECK(contains("mock/claude-3.input", "名字：小吉\n職務：測試員"));
    CHECK(contains("mock/claude-3.input", "[Sam] 嗨"));
    say("@小吉 @小艾 再說一次");
    CHECK(contains("mock/claude-4.args", "claude-session-3"));
    CHECK(contains("mock/claude-5.args", "claude-session-1"));
    buffer_free(&problem);
    end();
}

static void reopen(void)
{
    end();
    open_room();
}

/* All the readers feed the same list. The editor also names one of the files the
   second walk will find, with a different spelling. */
static void test_command_files(const char *mock)
{
    static const char *const ids[] = {"claude", "codex", "agy", "opencode", "grok", "acp"};
    process_setenv("CROSSPLAY_GROK", mock);
    for (size_t i = 0; i < sizeof(ids) / sizeof(*ids); i++) {
        Buffer roster = {0};
        Buffer name = {0};
        buffer_format(&roster, "[甲]\nai = %s\ncan = run\n", ids[i]);
        if (strcmp(ids[i], "acp") == 0) {
            buffer_format(&roster, "command = \"%s\" --acp\n", mock);
        }
        buffer_format(&roster, "[乙]\nai = %s\n", i == 0 ? "codex" : "claude");
        buffer_format(&name, "command-%s", ids[i]);
        begin(name.data, roster.data);
        buffer_clear(&name);
        buffer_format(&name, "mock/%s-1.txt", ids[i]);
        write_text("old.txt", "previous contents");
        write_text(name.data, "!write ./edit.txt\n!run echo mock > old.txt\n"
                   "!run echo mock > cmd.txt\n@乙 請看");
        say("@甲 開始");
        CHECK(room.chat.count == 3 && room.failures == 0);
        check_file("cmd.txt", "mock\n");
        check_file("old.txt", "mock\n");
        CHECK(contains(i == 0 ? "mock/codex-1.input" : "mock/claude-1.input",
                       "（改了檔案：cmd.txt、edit.txt、old.txt）"));
        CHECK(contains(".crossplay/chat.jsonl",
                       "\"changed\":[\"cmd.txt\",\"edit.txt\",\"old.txt\"]"));
        reopen();
        const Message *reply = &room.chat.messages[1];
        CHECK(reply->changed.count == 3 && reply->ran.count == 2);
        CHECK(list_has(&reply->changed, "cmd.txt") && list_has(&reply->changed, "edit.txt")
              && list_has(&reply->changed, "old.txt"));
        end();
        buffer_free(&roster);
        buffer_free(&name);
    }
    process_setenv("CROSSPLAY_GROK", "crossplay-no-such-program");
}

static void test_command_calls(void)
{
    begin("command-silent", "[甲]\nai = codex\ncan = edit\n");
    write_text("mock/codex-1.txt", "!run echo mock > first.txt");
    write_text("mock/codex-2.txt", "!write second.txt\n好了");
    say("開始");
    CHECK(contains("mock/codex-2.input", "沒有留下任何文字"));
    CHECK(room.chat.messages[1].changed.count == 2
          && list_has(&room.chat.messages[1].changed, "first.txt"));
    end();

    /* Only the backup can run a command on this computer. */
    begin("command-backup", "[甲]\nai = agy\ncan = run\nbackup = codex\n");
    room.no_commands[ai_find("agy") - ais] = true;
    write_text("mock/agy.txt", "!fail You've hit your limit");
    write_text("mock/codex.txt", "!run echo mock > backup.txt\n完成了");
    say("開始");
    CHECK(room.chat.count == 3 && list_has(&room.chat.messages[2].changed, "backup.txt"));
    end();

    begin("command-failed", "[甲]\nai = claude\ncan = run\nbackup = agy\n");
    write_text("mock/claude.txt", "!run echo mock > partial.txt\n!fail disk full");
    say("開始");
    CHECK(room.failures == 1 && !exists("mock/agy-1.args"));
    CHECK(room.chat.messages[1].name == NULL
          && list_has(&room.chat.messages[1].changed, "partial.txt"));
    end();
}

static void test_command_stopped(void)
{
    for (int timeout = 0; timeout <= 1; timeout++) {
        begin(timeout ? "command-late" : "command-stop", "[甲]\nai = claude\ncan = run\n");
        write_text("mock/claude.txt", "!run echo mock > made.txt\n!wait never");
        room_say(&room, "開始");
        uint64_t start = process_now_ms();
        while (room_active(&room) && !room.turn.reply.command_started
               && process_now_ms() - start < 10000) {
            if (!room_step(&room)) {
                process_sleep(5);
            }
        }
        CHECK(room.turn.working && room.turn.reply.command_started);
        if (timeout) {
            room.turn.limit = 0;
        } else {
            room_stop(&room);
        }
        run();
        CHECK(room.chat.count == 2 && room.chat.messages[1].name == NULL);
        CHECK(list_has(&room.chat.messages[1].changed, "made.txt"));
        CHECK(room.failures == (unsigned)timeout);
        end();
    }

    begin("stop-walking", "[甲]\nai = codex\ncan = edit\n[乙]\nai = claude\n");
    write_text("mock/codex.txt", "!run echo mock > done.txt\n@乙 換你");
    room_say(&room, "@甲 請開始");
    watch_start(&room.watch, folder);
    CHECK(!watch_step(&room.watch, 0));
    room_stop(&room);
    CHECK(!room_active(&room) && room.watch.walk == NULL && !exists("mock/codex-1.args"));
    write_text("mine.txt", "between replies");
    room_say(&room, "@甲 @乙 請開始");
    uint64_t start = process_now_ms();
    while (room_active(&room) && process_now_ms() - start < 10000
           && !(room.speaker >= 0 && watch_busy(&room.watch))) {
        if (!room_step(&room)) {
            process_sleep(5);
        }
    }
    CHECK(room.speaker == 0 && !room.turn.working && watch_busy(&room.watch));
    CHECK(room.chat.count == 2 && room.waiting == 1);
    room_stop(&room);
    run();
    CHECK(room.chat.count == 3 && !exists("mock/claude-1.args"));
    CHECK_TEXT(room.chat.messages[2].text, "@乙 換你");
    CHECK(room.chat.messages[2].changed.count == 1
          && list_has(&room.chat.messages[2].changed, "done.txt"));
    end();
}

/* Change a file between the start and the end of the program. Only a command could
   account for it. An edit, or a command that was never allowed, cannot. */
static void during_reply(const char *name)
{
    room_say(&room, "開始");
    CHECK(start_turn() && room.speaker == 0);
    write_text(name, "someone else");
    run();
}

static void test_other_files(const char *mock)
{
    begin("someone-else", "[甲]\nai = claude\ncan = run\n");
    write_text("mock/claude.txt", "!write edit.txt\n好了");
    during_reply("mine.txt");
    CHECK(room.chat.messages[1].changed.count == 1
          && list_has(&room.chat.messages[1].changed, "edit.txt"));
    end();

    begin("read-only", "[甲]\nai = codex\ncan = read\nbackup = gemini\n");
    write_text("mock/codex.txt", "!run ls\n看完了");
    during_reply("mine.txt");
    CHECK(room.chat.messages[1].ran.count == 1 && room.chat.messages[1].changed.count == 0);
    end();

    begin("no-sandbox", "[甲]\nai = agy\ncan = run\n");
    write_text("mock/agy.txt", "!run ls\n!stderr --mode auto is not available\n無法執行");
    during_reply("mine.txt");
    CHECK(room.chat.count == 3 && room.chat.messages[2].changed.count == 0);

    /* The next reply reports a command without repeating the sandbox warning. */
    CHECK(room.no_commands[ai_find("agy") - ais]);
    write_text("mock/agy-2.txt", "!run ls\n看完了");
    during_reply("also-mine.txt");
    CHECK(room.chat.count == 5 && room.chat.messages[4].ran.count == 1
          && room.chat.messages[4].changed.count == 0);
    end();

    Buffer roster = {0};
    buffer_format(&roster, "[甲]\nai = acp\ncommand = \"%s\" --acp\ncan = read\n", mock);
    begin("acp-pending", roster.data);
    write_text("mock/acp.txt", "!event " ACP_RUNS("pending") "\n!ask execute make\n結束");
    during_reply("mine.txt");
    CHECK(room.chat.messages[1].changed.count == 0 && contains("mock/acp-1.input", "reject_once"));
    end();

    /* If the AI reports completion despite the refusal, show what changed too. */
    begin("acp-completed", roster.data);
    write_text("mock/acp.txt", "!ask execute make\n!event {\"jsonrpc\":\"2.0\","
               "\"method\":\"session/update\",\"params\":{\"sessionId\":\"acp-session-1\","
               "\"update\":{\"sessionUpdate\":\"tool_call_update\",\"toolCallId\":\"perm_1\","
               "\"status\":\"completed\"}}}\n結束");
    during_reply("output.txt");
    CHECK(contains("mock/acp-1.input", "reject_once"));
    CHECK(list_has(&room.chat.messages[1].ran, "make"));
    CHECK(list_has(&room.chat.messages[1].changed, "output.txt"));
    end();

    begin("acp-script", roster.data);
    write_text("mock/acp.txt", "!event {\"jsonrpc\":\"2.0\",\"method\":\"session/update\","
               "\"params\":{\"sessionId\":\"acp-session-1\",\"update\":{\"sessionUpdate\":"
               "\"tool_call\",\"toolCallId\":\"1\",\"kind\":\"read\",\"status\":\"in_progress\","
               "\"rawInput\":{\"path\":\"file.txt\",\"script\":\"make\"}}}}\n結束");
    during_reply("from-script.txt");
    CHECK(list_has(&room.chat.messages[1].changed, "from-script.txt"));
    end();
    buffer_free(&roster);

    static const char *const tools[] = {"execute", "subagent", "task"};
    for (size_t i = 0; i < 3; i++) {
        begin(tools[i], "[甲]\nai = opencode\ncan = run\n");
        Buffer script = {0};
        buffer_format(&script, "!event {\"type\":\"tool_use\",\"part\":{\"tool\":\"%s\","
                      "\"state\":{\"status\":\"completed\"}}}\n好了", tools[i]);
        write_text("mock/opencode.txt", script.data);
        during_reply("result.txt");
        CHECK(room.chat.messages[1].ran.count == 0
              && list_has(&room.chat.messages[1].changed, "result.txt"));
        buffer_free(&script);
        end();
    }
}

/* A program that speaks ACP may stay in its mode for reading, so after other rights it starts a
   new conversation, and hears about the old one. The others just go on. */
static void test_new_rights(const char *mock)
{
    begin("new-rights", "me = Sam\n[小波]\nai = gemini\n[小克]\nai = claude\nbackup = gemini\n");
    Buffer bin = {0};
    buffer_format(&bin, "%s/bin", folder);
    fake_path(bin.data);
    CHECK(fake_install("gemini", mock));
    write_text("mock/acp.txt", "!resume\n收到。");
    say("@大家 嗨");
    Buffer problem = {0};
    Member next = *room_member(&room, 0);
    next.role = "測試員";
    CHECK(room_edit(&room, 0, &next, &problem) == CHANGE_NOW);
    reopen();
    say("@大家 在嗎");
    CHECK(contains("mock/acp-2.input", "\"session/resume\"")
          && contains("mock/acp-2.input", "acp-session-1"));
    CHECK(contains("mock/claude-2.args", "claude-session-1"));

    /* Nobody says anything between the change and the end. */
    for (size_t i = 0; i < 2; i++) {
        next = *room_member(&room, i);
        next.can = CAN_RUN;
        CHECK(room_edit(&room, i, &next, &problem) == CHANGE_NOW);
    }
    reopen();
    say("@大家 還在嗎");
    CHECK(contains("mock/acp-3.input", "\"session/new\"")
          && contains("mock/acp-3.input", "@大家 在嗎"));
    CHECK(contains("mock/claude-3.args", "claude-session-1"));
    say("@小波 好");
    CHECK(contains("mock/acp-4.input", "\"session/resume\"")
          && contains("mock/acp-4.input", "acp-session-3"));

    /* The same is true for a backup, and when somebody changes the file. */
    write_text("mock/claude.txt", "!fail You've hit your limit");
    say("@小克 嗨");
    say("@小克 在嗎");
    CHECK(contains("mock/acp-5.input", "\"session/new\"")
          && contains("mock/acp-6.input", "acp-session-5"));
    write_text(".crossplay/team.ini", "me = Sam\n[小克]\nai = claude\nbackup = gemini\ncan = edit\n");
    reopen();
    say("@小克 還在嗎");
    CHECK(contains("mock/acp-7.input", "\"session/new\""));
    end();
    buffer_free(&bin);
    buffer_free(&problem);
}

/* In ACP this can be any text. The other programs get it as an argument. */
static void test_acp_sessions(const char *mock)
{
    begin("acp-sessions", "me = Sam\n[小波]\nai = gemini\n");
    end();
    write_text(".crossplay/chat.jsonl", "{\"from\":\"小波\",\"ai\":\"gemini\","
               "\"session\":\"read:a1.7:\\\"b\\\"\",\"seen\":0,\"text\":\"早\"}\n");
    open_room();
    Buffer bin = {0};
    buffer_format(&bin, "%s/bin", folder);
    fake_path(bin.data);
    CHECK(fake_install("gemini", mock));
    write_text("mock/acp.txt", "!resume\n收到。");
    say("嗨");
    CHECK(contains("mock/acp-1.input", "\"session/resume\"")
          && contains("mock/acp-1.input", "\"a1.7:\\\"b\\\"\""));
    reopen();
    say("再一次");
    CHECK(contains("mock/acp-2.input", "\"session/resume\"")
          && contains("mock/acp-2.input", "\"a1.7:\\\"b\\\"\""));
    end();
    buffer_free(&bin);
}

/* Any program that reads text and prints an answer can join, for example a local model. */
static void test_custom(const char *mock)
{
    Buffer roster = {0};
    buffer_format(&roster, "me = Sam\n[小歐]\nai = custom\ncommand = \"%s\" chat\n", mock);
    begin("custom", roster.data);
    write_text("mock/custom-1.txt", "\n  第一句\x1b[31m\n\n");
    write_text("mock/custom-2.txt", "!stderr loading\n!exit 1");
    say("嗨");
    CHECK_TEXT(room.chat.messages[1].text, "第一句");
    CHECK(contains("mock/custom-1.args", "chat\n"));
    say("還記得嗎");
    CHECK(contains("mock/custom-2.input", "[小歐] 第一句"));
    CHECK_TEXT(room.chat.messages[3].text, "小歐沒辦法回答：自訂程式 發生問題。\n原始訊息：loading");
    end();

    /* Custom programs have no session, so a saved id in chat.jsonl must be ignored. */
    write_text(".crossplay/chat.jsonl",
               "{\"from\":\"小歐\",\"ai\":\"custom\",\"session\":\"s1\",\"seen\":0,\"text\":\"舊話\"}\n");
    open_room();
    CHECK(room.memory[0][0].session == NULL);
    write_text("mock/custom-3.txt", "收到");
    say("再來");
    CHECK(contains("mock/custom-3.input", "名字：小歐"));
    end();
    buffer_free(&roster);
}

/* A path in team.ini starts at the project, no matter where crossplay was started. */
static void test_own_program(const char *mock)
{
    begin("own", "me = Sam\n[小歐]\nai = custom\ncommand = tools/bot.exe chat\n");
    char *tools = path_of("tools");
    char *program = path_of("tools/bot.exe");
    Buffer bytes = {0};
    CHECK(folder_create(tools));
    CHECK(file_read(mock, &bytes) == FILE_OK && file_write(program, bytes.data, bytes.size));
#ifndef _WIN32
    CHECK(chmod(program, 0700) == 0);
#endif
    say("嗨");
    CHECK_TEXT(room.chat.messages[1].text, "收到。");
    CHECK(contains("mock/custom-1.args", "chat\n"));
    buffer_free(&bytes);
    free(program);
    free(tools);
    end();
}

static void test_prompt_history(void)
{
    Team team;
    Buffer problem = {0};
    CHECK(team_parse(&team, "me = Sam\n[小克]\nai = claude\n", &problem));
    char *big = must_realloc(NULL, 26000);
    memset(big, 'x', 25999);
    big[25999] = '\0';

    /* A huge self-reply is skipped by said_by and must not crowd out an earlier interruption. */
    Message messages[4] = {
        {.name = "Sam", .text = "問題"},
        {.name = "Sam", .text = "重要補充"},
        {.name = "小克", .ai = "claude", .session = "s1", .seen = 1, .text = big},
        {.name = "Sam", .text = "繼續"}
    };
    Chat chat = {.messages = messages, .count = 4};
    Buffer out = {0};
    prompt_next(&out, &team, 0, &chat, 1, ai_find("claude"));
    CHECK(strstr(buffer_string(&out), "[Sam] 重要補充") != NULL);
    CHECK(strstr(buffer_string(&out), "更早的對話省略了") == NULL);

    /* Always keep the newest message that is not skipped, even when it is larger than the limit. */
    Message trailing[2] = {
        {.name = "Sam", .text = big},
        {.name = "小克", .ai = "claude", .session = "s1", .seen = 0, .text = "收到"}
    };
    Chat chat2 = {.messages = trailing, .count = 2};
    buffer_clear(&out);
    prompt_next(&out, &team, 0, &chat2, 0, ai_find("claude"));
    CHECK(strstr(buffer_string(&out), "[Sam] xxxx") != NULL);

    buffer_free(&out);
    free(big);
    team_free(&team);
    buffer_free(&problem);
}

/* Everybody hears once that this computer does not let an AI run commands. After that, nobody
   expects it from that AI, but the setting of the human stays as it is. */
static void test_no_commands(void)
{
    const char *roster = "me = Sam\n[小吉]\nai = agy\nrole = 測試員\ncan = run\n"
        "[阿德]\nai = claude\nrole = 工程師\ncan = run\n";
    begin("commands", roster);
    write_text("mock/agy-1.txt", "!stderr warning: --mode auto is not available: no sandbox\n"
               "!write a.txt\n寫好了，可是沒有測試");
    say("@小吉 寫完測一下");
    CHECK(contains("mock/agy-1.args", "--mode\nauto\n"));
    CHECK(contains("mock/agy-1.input", "權限：你可以改檔案，也能執行指令。有指令被你的工具擋下時，"));
    CHECK(room.chat.count == 3 && room.chat.messages[1].name == NULL);
    CHECK_TEXT(room.chat.messages[1].text, "這台電腦不讓 Antigravity 建立沙箱，所以它不執行指令，"
               "小吉現在只能看檔案和改檔案。處理方法寫在 README 的「角色能做什麼」。");

    write_text("mock/agy-2.txt", "!stderr warning: --mode auto is not available: no sandbox\n好");
    write_text("mock/claude-1.txt", "我來測");
    say("@小吉 @阿德 那誰來測？");
    CHECK(contains("mock/agy-2.args", "--mode\naccept-edits\n"));
    CHECK(contains("mock/agy-2.input", "聊天室通知：這台電腦不讓 Antigravity 建立沙箱"));
    CHECK(contains("mock/agy-2.input", "權限：你可以改檔案。\\n"));     /* inside of JSON */
    CHECK(contains("mock/claude-1.input", "@小吉（測試員，可以改檔案）"));
    CHECK(contains("mock/claude-1.input", "權限：你可以改檔案，也能執行指令。"));
    CHECK(room.chat.count == 6);
    check_file(".crossplay/team.ini", roster);
    CHECK(room.team.members[0].can == CAN_RUN);
    end();

    /* Without the right to run commands there is nothing to explain. */
    begin("commands2", "[小吉]\nai = agy\ncan = edit\n");
    write_text("mock/agy-1.txt", "!stderr warning: --mode auto is not available\n好");
    say("嗨");
    CHECK(room.chat.count == 2);
    end();
}

static size_t count_old(const char *prefix, Buffer *sample)
{
    FolderReader *reader = folder_open(folder, ".crossplay/old");
    if (reader == NULL) {
        return 0;
    }
    size_t count = 0;
    FolderEntry entry;
    while (folder_next(reader, &entry) == FILE_OK) {
        if (entry.name != NULL && !entry.folder
            && strncmp(entry.name, prefix, strlen(prefix)) == 0) {
            if (sample != NULL && sample->size == 0) {
                Buffer rel = {0};
                buffer_format(&rel, ".crossplay/old/%s", entry.name);
                Buffer text = read_text(rel.data);
                buffer_add(sample, text.data, text.size);
                buffer_free(&text);
                buffer_free(&rel);
            }
            count++;
        }
    }
    folder_close(reader);
    return count;
}

static void test_change_team(void)
{
    const char *initial =
        "# my notes\n"
        "me = Alex\n"
        "max_turns = 5\n"
        "timeout_minutes = 30\n"
        "; keep this line\n\n"
        "[小艾]\n# member comment\nai = claude\nrole = 產品經理\ncan = run\n\n"
        "[阿德]\nai = codex\nrole = 工程師\ncan = edit\n; end comment\n";
    begin("setup-change", initial);
    end();
    Team before = {0};
    Team story = {0};
    Team report = {0};
    Buffer problem = {0};
    Buffer copy = {0};
    read_team(&before);
    CHECK(team_parse(&story,
                     "me = Alex\nmax_turns = 5\ntimeout_minutes = 30\n"
                     "[小艾]\nai = claude\nrole = 說書人\npersona = 推進劇情\ncan = read\n"
                     "[阿德]\nai = codex\nrole = 主角\npersona = 說話行動\ncan = read\n"
                     "[小吉]\nai = agy\nrole = 搗蛋鬼\npersona = 製造意外\ncan = read\n",
                     &problem));
    CHECK(team_parse(&report,
                     "me = Alex\nmax_turns = 5\ntimeout_minutes = 30\n"
                     "[小艾]\nai = claude\nrole = 企劃\ncan = edit\n",
                     &problem));
    CHECK(setup_change(folder, &before, &story, &copy, &problem));
    CHECK_TEXT(buffer_string(&problem), "");
    CHECK(copy.size != 0);
    Buffer saved_old = {0};
    CHECK(count_old("team-", &saved_old) == 1);
    CHECK(saved_old.size == strlen(initial)
          && memcmp(saved_old.data, initial, saved_old.size) == 0);
    buffer_free(&saved_old);

    Buffer first_story = read_text(".crossplay/team.ini");
    CHECK(strstr(first_story.data, "# my notes\n") != NULL);
    CHECK(strstr(first_story.data, "; keep this line\n") != NULL);
    CHECK(strstr(first_story.data, "me = Alex\n") != NULL
          && strstr(first_story.data, "max_turns = 5\n") != NULL
          && strstr(first_story.data, "timeout_minutes = 30\n") != NULL);
    CHECK(strstr(first_story.data, "產品經理") == NULL && strstr(first_story.data, "說書人") != NULL);
    Team loaded = {0};
    CHECK(setup_project(folder, false, &loaded) == SETUP_READY && loaded.count == 3);
    for (size_t i = 0; i < loaded.count; i++) {
        CHECK(loaded.members[i].can == CAN_READ);
    }
    team_free(&loaded);

    /* Switching back and forth in the same second keeps copies and adds no extra blank lines. */
    CHECK(setup_change(folder, &story, &report, NULL, &problem));
    CHECK(count_old("team-", NULL) == 2);
    CHECK(setup_change(folder, &report, &story, NULL, &problem));
    check_file(".crossplay/team.ini", first_story.data);
    buffer_free(&first_story);

    /* The same with the other kinds of line ends. */
    static const char usual[] =
        "\xef\xbb\xbf# notes\nme = Alex\nmax_turns = 5\ntimeout_minutes = 30\n\n"
        "[小艾]\nai = claude\nrole = 產品經理\ncan = run\n"
        "[阿德]\nai = codex\nrole = 工程師\ncan = edit\n";
    static const char *const ends[][2] = {{"change-crlf", "\r\n"}, {"change-cr", "\r"}};
    for (size_t i = 0; i < 2; i++) {
        Buffer text = {0};
        for (const char *p = usual; *p != '\0'; p++) {
            buffer_add(&text, *p == '\n' ? ends[i][1] : p, *p == '\n' ? strlen(ends[i][1]) : 1);
        }
        begin(ends[i][0], text.data);
        end();
        buffer_free(&text);
        CHECK(setup_change(folder, &before, &story, NULL, &problem));
        Buffer first = read_text(".crossplay/team.ini");
        CHECK(setup_change(folder, &story, &report, NULL, &problem));
        CHECK(setup_change(folder, &report, &story, NULL, &problem));
        check_file(".crossplay/team.ini", first.data);
        buffer_free(&first);
    }

    /* Failure cases must leave team.ini untouched. */
    Buffer keep = read_text(".crossplay/team.ini");
    Team wrong = before;
    CHECK(!setup_change(folder, &wrong, &story, NULL, &problem) && problem.size != 0);
    check_file(".crossplay/team.ini", keep.data);
    buffer_clear(&problem);
    buffer_free(&keep);

    begin("change-old-file", initial);
    end();
    write_text(".crossplay/old", "not a folder\n");
    CHECK(!setup_change(folder, &before, &story, NULL, &problem) && problem.size != 0);
    check_file(".crossplay/team.ini", initial);
    buffer_clear(&problem);

#ifndef _WIN32
    begin("change-link", initial);
    end();
    char *roster = path_of(".crossplay/team.ini");
    char *real = path_of("real.ini");
    CHECK(rename(roster, real) == 0 && symlink("../real.ini", roster) == 0);
    CHECK(!setup_change(folder, &before, &story, NULL, &problem) && problem.size != 0);
    check_file("real.ini", initial);
    free(roster);
    free(real);
    buffer_clear(&problem);
#endif

    /* room_change_team: blocks while speaking, rolls back on archive failure, clears memory. */
    begin("room-change", initial);
    write_text("mock/claude-1.txt", "舊記憶");
    say("@小艾 嗨");
    CHECK(room.chat.count == 2 && room.memory[0][0].session != NULL);
    size_t agy_index = (size_t)(ai_find("agy") - ais);
    room.no_commands[agy_index] = true;

    write_text("mock/claude-2.txt", "!sleep 9000\n慢");
    room_say(&room, "@小艾 等等");
    CHECK(start_turn() && room.speaker == 0);
    Team busy = {0};
    CHECK(team_parse(&busy, "me = Alex\n[小艾]\nai = claude\nrole = 說書人\ncan = read\n",
                     &problem));
    CHECK(!room_change_team(&room, &busy, &problem) && strstr(problem.data, "Esc") != NULL);
    CHECK(busy.count == 1 && room.team.count == 2);
    check_file(".crossplay/team.ini", initial);
    buffer_clear(&problem);
    uint64_t wait_start = process_now_ms();
    while (!exists("mock/claude-2.input") && process_now_ms() - wait_start < 5000) {
        process_sleep(10);
    }
    room_stop(&room);
    run();
    team_free(&busy);

    /* Removing chat.jsonl makes room_restart fail: team.ini is restored byte-for-byte with
       nothing left behind in .crossplay/old. */
    Buffer chat_copy = read_text(".crossplay/chat.jsonl");
    char *chat_path = path_of(".crossplay/chat.jsonl");
    file_remove(chat_path);
    Team rollback = {0};
    CHECK(team_parse(&rollback, "me = Alex\n[小艾]\nai = claude\nrole = 說書人\ncan = read\n",
                     &problem));
    CHECK(!room_change_team(&room, &rollback, &problem) && problem.size != 0);
    CHECK(rollback.count == 1 && room.team.count == 2);
    check_file(".crossplay/team.ini", initial);
    CHECK(count_old("team-", NULL) == 0);
    Team after_fail = {0};
    CHECK(setup_project(folder, false, &after_fail) == SETUP_READY && after_fail.count == 2
          && strcmp(after_fail.members[0].role, "產品經理") == 0);
    team_free(&after_fail);
    buffer_clear(&problem);

    /* Restore chat.jsonl and switch to Story team with a same-named character. */
    CHECK(file_write(chat_path, chat_copy.data, chat_copy.size));
    free(chat_path);
    buffer_free(&chat_copy);
    CHECK(room_change_team(&room, &rollback, &problem));
    CHECK(rollback.count == 0 && room.team.count == 1 && room.chat.count == 0
          && room.speaker == -1 && room.waiting == 0 && room.no_commands[agy_index]);
    CHECK_TEXT(room.team.me, "Alex");
    CHECK(room.team.max_turns == 5 && room.team.timeout_minutes == 30);
    CHECK(room.memory[0][0].session == NULL);
    CHECK(count_old("chat-", NULL) == 1 && count_old("team-", NULL) == 1);
    team_free(&rollback);

    write_text("mock/claude-3.txt", "新故事");
    say("開始吧");
    CHECK(!contains("mock/claude-3.args", "--resume"));
    CHECK(contains("mock/claude-3.input", "說書人"));
    end();
    team_free(&before);
    team_free(&story);
    team_free(&report);
    buffer_free(&copy);
    buffer_free(&problem);
}

static void test_timeout(void)
{
    begin("timeout", team_of_three);
    write_text("mock/claude-1.txt", "!sleep 9000\n太晚了");
    Turn turn;
    Ask ask = {.prompt = "嗨"};
    uint64_t start = process_now_ms();
    turn_start(&turn, ai_find("claude"), &ask, folder, 300);
    while (turn.working && process_now_ms() - start < 8000) {
        turn_poll(&turn);
        process_sleep(5);
    }
    CHECK(turn.reply.failure == FAIL_TIMEOUT);
    CHECK(process_now_ms() - start < 4000);
    turn_free(&turn);
    end();
}

/* test_room MOCK FOLDER */
int main(int argc, char **argv)
{
    if (argc != 3) {
        return 2;
    }
    static const char *const variables[] = {"CROSSPLAY_CLAUDE", "CROSSPLAY_CODEX",
                                            "CROSSPLAY_AGY", "CROSSPLAY_OPENCODE"};
    for (size_t i = 0; i < 4; i++) {
        process_setenv(variables[i], argv[1]);
    }
    process_setenv("CROSSPLAY_GROK", "crossplay-no-such-program");
    folder_create(argv[2]);
    /* A name with a space and Chinese characters, because real folders have them. */
    Buffer path = {0};
    buffer_format(&path, "%s/聊天 室", argv[2]);
    folder_create(path.data);
    work = path.data;
    process_setenv("HOME", work);
    process_setenv("USERPROFILE", work);
    test_begin();
    test_conflict();
    test_pending();
    test_removal();
    test_entire_reply();
    test_no_retry();
    test_edit_memory();
    test_rename();
    test_permissions(argv[1]);
    test_chain();
    test_tokens();
    test_large_tokens();
    test_missing_tokens();
    test_saved_sessions();
    test_notices();
    test_code_blocks();
    test_order();
    test_listener();
    test_leaving();
    test_limit();
    test_backup();
    test_problems();
#ifndef _WIN32
    test_roster_links();
    test_noise();
    test_linked_chat();
#endif
    test_silent();
    test_silent_end();
    test_begun(argv[1]);
    test_missing();
    test_grok(argv[1]);
    test_unsaved_prompt(argv[1]);
    test_archive();
    test_join();
    test_custom(argv[1]);
    test_own_program(argv[1]);
    test_prompt_history();
    test_no_commands();
    test_change_team();
    test_command_files(argv[1]);
    test_command_calls();
    test_command_stopped();
    test_other_files(argv[1]);
    test_timeout();
    test_new_rights(argv[1]);
    test_acp_sessions(argv[1]);
    free(folder);
    free(work);
    return check_failures != 0;
}
