/* Covers common user-facing paths across the editor, views, screens, room, JSON, and ACP. */

#include "acp.h"
#include "allow.h"
#include "check.h"
#include "draw.h"
#include "editor.h"
#include "fake_path.h"
#include "fake_terminal.h"
#include "files.h"
#include "form.h"
#include "json.h"
#include "lang.h"
#include "process.h"
#include "room.h"
#include "screen.h"
#include "side.h"
#include "start.h"
#include "team.h"
#include "text.h"
#include "view.h"

#include <stdlib.h>
#include <string.h>

static char *render_screen(Screen *screen)
{
    Buffer out = {0};
    screen_send(screen, &out);
    FakeTerminal ft;
    fake_start(&ft, screen->width, screen->height);
    fake_write(&ft, buffer_string(&out), out.size);
    Buffer txt = {0};
    fake_text(&ft, &txt);
    fake_free(&ft);
    buffer_free(&out);
    return txt.data;
}

static void test_editor_gaps(void)
{
    Editor ed = {0};
    editor_set(&ed, "a中b\ncd");
    CHECK(editor_key(&ed, KEY_HOME, 20));
    CHECK(editor_key(&ed, KEY_UP, 20));
    CHECK(ed.caret == 0);
    /* KEY_RIGHT walks across ASCII, multi-byte UTF-8, and newline. */
    CHECK(editor_key(&ed, KEY_RIGHT, 20));
    CHECK(ed.caret == 1);
    CHECK(editor_key(&ed, KEY_RIGHT, 20));
    CHECK(ed.caret == 4);
    /* Ctrl+K deletes from caret to end of current line without removing '\n'. */
    CHECK(editor_key(&ed, KEY_DELETE_AFTER, 20));
    CHECK_TEXT(buffer_string(&ed.text), "a中\ncd");
    CHECK(!editor_key(&ed, KEY_DELETE_AFTER, 20));
    /* Step across '\n' to the second line and verify end-of-buffer stops KEY_RIGHT. */
    CHECK(editor_key(&ed, KEY_RIGHT, 20));
    CHECK(editor_key(&ed, KEY_END, 20));
    CHECK(!editor_key(&ed, KEY_DELETE_AFTER, 20));
    CHECK(!editor_key(&ed, KEY_RIGHT, 20));
    editor_free(&ed);
}

static void test_view_gaps(void)
{
    lang_english = false;
    Team team = {.me = "Sam", .count = 2};
    team.members[0] = (Member){
        .name = "小艾", .role = "工程師", .ai = ai_find("claude"), .model = "sonnet",
        .can = CAN_EDIT
    };
    team.members[1] = (Member){
        .name = "自訂", .role = "腳本", .ai = ai_find("custom"), .command = "./bot --fast",
        .can = CAN_READ
    };

    Message msg = {
        .time = "10:00",
        .name = "小艾",
        .ai = "claude",
        .text = "1. 第一項\n2) 第二項\n\t縮排與 \\*星號\\* 還有 ``未閉合"
    };
    list_add(&msg.changed, "src/a.c");
    list_add(&msg.ran, "make test");

    Buffer out = {0};
    View v = {.width = 60, .color = true, .time = true};
    view_message(&out, &team, &msg, v);
    CHECK(strstr(out.data, "10:00") != NULL);
    CHECK(strstr(out.data, "1. 第一項") != NULL);
    CHECK(strstr(out.data, "2) 第二項") != NULL);
    CHECK(strstr(out.data, "    縮排與 *星號* 還有 ``未閉合") != NULL);
    CHECK(strstr(out.data, "↳ ") != NULL);
    CHECK(strstr(out.data, "改了 src/a.c") != NULL);
    CHECK(strstr(out.data, "執行了 make test") != NULL);

    /* view_draw_work with multiple read files. */
    List looked = {0};
    list_add(&looked, "src/one.c");
    list_add(&looked, "src/two.c");
    Screen s = {0};
    screen_start(&s, COLORS_256);
    screen_clear(&s, 80, 10);
    int rows = view_draw_work(&s, 0, 0, 78, &looked, &msg);
    CHECK(rows >= 1);
    char *txt = render_screen(&s);
    CHECK(strstr(txt, "看了 2 個檔案，最後是 src/two.c") != NULL);
    free(txt);
    screen_free(&s);
    list_free(&looked);

    /* view_who lists model and custom command. */
    Chat chat = {0};
    buffer_clear(&out);
    view_who(&out, &team, &chat, v);
    CHECK(strstr(out.data, "sonnet") != NULL);
    CHECK(strstr(out.data, "./bot --fast") != NULL);
    buffer_free(&out);
    list_free(&msg.changed);
    list_free(&msg.ran);
}

static void test_side_gaps(void)
{
    lang_english = false;
    Room room = {.speaker = -1, .folder = "/project"};
    room.team.me = "Sam";
    room.team.count = 4;
    static char *const names[4] = {"甲", "乙", "丙", "丁"};
    static const Failure fails[4] = {FAIL_MISSING, FAIL_QUOTA, FAIL_MODEL, FAIL_OTHER};
    for (size_t i = 0; i < 4; i++) {
        room.team.members[i] = (Member){
            .name = names[i], .role = "隊員", .ai = ai_find("claude"), .can = CAN_EDIT
        };
        room.trouble[i] = (Trouble){fails[i], room.team.members[i].ai};
    }

    /* Many changed files so the sidebar shows "前面還有 N 個". */
    Message history[12];
    memset(history, 0, sizeof(history));
    for (size_t i = 0; i < 12; i++) {
        Buffer p = {0};
        buffer_format(&p, "src/file_%u.c", (unsigned)i);
        history[i].name = "甲";
        history[i].ai = "claude";
        history[i].text = "ok";
        list_add(&history[i].changed, p.data);
        buffer_free(&p);
    }
    room.chat.messages = history;
    room.chat.count = 12;

    Side side = {0};
    Screen s = {0};
    screen_start(&s, COLORS_256);
    screen_clear(&s, SIDE_WIDTH, 30);
    bool chosen[MAX_MEMBERS] = {true};
    side_draw(&side, &s, (Area){0, 0, SIDE_WIDTH, 30}, &room, chosen, 0, 0);
    char *txt = render_screen(&s);
    CHECK(strstr(txt, "還沒有安裝") != NULL);
    CHECK(strstr(txt, "用量到上限了") != NULL);
    CHECK(strstr(txt, "不能用這個模型") != NULL);
    CHECK(strstr(txt, "沒辦法回答") != NULL);
    /* Nothing is missing between the number and the first file below it. */
    const char *more = strstr(txt, "前面還有 ");
    CHECK(more != NULL);
    unsigned missing = more == NULL ? 0 : (unsigned)strtoul(more + strlen("前面還有 "), NULL, 10);
    CHECK(missing > 1 && missing < 12);
    for (unsigned i = 0; i < 12; i++) {
        Buffer p = {0};
        buffer_format(&p, "src/file_%u.c", i);
        CHECK((strstr(txt, p.data) != NULL) == (i >= missing));
        buffer_free(&p);
    }
    free(txt);

    /* Chat restart (count drops) clears cached files in side. */
    room.chat.count = 0;
    screen_clear(&s, SIDE_WIDTH, 30);
    side_draw(&side, &s, (Area){0, 0, SIDE_WIDTH, 30}, &room, chosen, 0, 0);
    CHECK(side.count == 0);

    for (size_t i = 0; i < 12; i++) {
        list_free(&history[i].changed);
    }
    side_free(&side);
    screen_free(&s);
}

static void test_allow_gaps(void)
{
    lang_english = false;
    Room room = {.speaker = 0, .removing = true};
    room.team.me = "Sam";
    room.team.count = 2;
    room.team.members[0] = (Member){
        .name = "離開中", .role = "隊員", .ai = ai_find("claude"), .can = CAN_RUN
    };
    room.team.members[1] = (Member){
        .name = "阿德", .role = "工程師", .ai = ai_find("codex"), .can = CAN_EDIT
    };
    Allow allow = {0};
    allow_open(&allow, &room);
    buffer_text(&allow.problem, "磁碟已滿，存檔失敗");

    /* Draw with error message and a member that is leaving. */
    Screen s = {0};
    screen_start(&s, COLORS_256);
    screen_clear(&s, 72, 20);
    allow_draw(&allow, &s, &room);
    char *txt = render_screen(&s);
    CHECK(strstr(txt, "正在離開") != NULL);
    CHECK(strstr(txt, "磁碟已滿，存檔失敗") != NULL);
    free(txt);

    /* KEY_UP / KEY_BACKTAB / KEY_WHEEL_UP wrap around and unknown keys are ignored. */
    CHECK(allow_key(&allow, &room, KEY_UP) == ALLOW_NOTHING);
    CHECK(allow.line == 3);
    CHECK(allow_key(&allow, &room, KEY_BACKTAB) == ALLOW_NOTHING);
    CHECK(allow.line == 2);
    CHECK(allow_key(&allow, &room, KEY_WHEEL_UP) == ALLOW_NOTHING);
    CHECK(allow.line == 1);
    CHECK(allow_key(&allow, &room, KEY_HELP) == ALLOW_NOTHING);
    allow_free(&allow);
    screen_free(&s);
}

static void test_form_gaps(void)
{
    lang_english = false;
    Team team = {.me = "Sam", .count = 1};
    team.members[0] = (Member){
        .name = "小艾", .role = "工程師", .ai = ai_find("claude"), .can = CAN_RUN
    };
    Member fresh = {
        .name = "阿德", .role = "測試員", .ai = ai_find("claude"), .can = CAN_EDIT
    };
    Form form = {0};
    form_open(&form, FORM_NEW, &team, 0, &fresh);

    /* Tab moves down lines: NAME -> ROLE -> AI. */
    Key k_tab = {.kind = KEY_TAB};
    CHECK(form_key(&form, &k_tab, false) == FORM_NOTHING);
    CHECK(form.line == LINE_ROLE);
    CHECK(form_key(&form, &k_tab, false) == FORM_NOTHING);
    CHECK(form.line == LINE_AI);

    /* Open AI list with Space, test PgDn/PgUp, filter text, Backspace, and empty match. */
    Key k_space = {.kind = KEY_TEXT, .text = " ", .length = 1};
    CHECK(form_key(&form, &k_space, false) == FORM_NOTHING);
    CHECK(form.listing);
    Key k_pgdn = {.kind = KEY_PAGE_DOWN};
    Key k_pgup = {.kind = KEY_PAGE_UP};
    CHECK(form_key(&form, &k_pgdn, false) == FORM_NOTHING);
    CHECK(form_key(&form, &k_pgup, false) == FORM_NOTHING);
    /* Typing an unmatched filter shows "找不到這個名字" when only non-custom AIs exist,
       and Backspace edits the filter text. */
    Key k_z = {.kind = KEY_TEXT, .text = "z", .length = 1};
    CHECK(form_key(&form, &k_z, false) == FORM_NOTHING);
    Key k_bs = {.kind = KEY_BACKSPACE};
    CHECK(form_key(&form, &k_bs, false) == FORM_NOTHING);
    CHECK(form.wanted.text.size == 0);

    /* Open backup list (no custom AIs in backup list) and type unmatched text for empty state. */
    Key k_esc = {.kind = KEY_ESCAPE};
    CHECK(form_key(&form, &k_esc, false) == FORM_NOTHING);
    form.line = LINE_BACKUP;
    CHECK(form_key(&form, &k_space, false) == FORM_NOTHING);
    Key k_none = {.kind = KEY_TEXT, .text = "zzz", .length = 3};
    CHECK(form_key(&form, &k_none, false) == FORM_NOTHING);
    Screen s = {0};
    screen_start(&s, COLORS_256);
    screen_clear(&s, 80, 26);
    form_draw(&form, &s, "/project");
    char *txt = render_screen(&s);
    CHECK(strstr(txt, "找不到這個名字") != NULL);
    free(txt);
    CHECK(form_key(&form, &k_esc, false) == FORM_NOTHING);

    /* Model name starting with '-' is rejected. */
    editor_set(&form.texts[LINE_MODEL], "-bad");
    Member out = {0};
    CHECK(!form_finish(&form, &out));
    CHECK(strstr(buffer_string(&form.problem), "模型名稱不能用 - 開頭") != NULL);

    form_free(&form);
    screen_free(&s);
}

static void test_start_and_agree_gaps(void)
{
    lang_english = false;
    Team team = {.me = "Sam", .count = 3};
    static char *const names[3] = {"小艾", "阿德", "小吉"};
    for (size_t i = 0; i < 3; i++) {
        team.members[i] = (Member){
            .name = names[i], .role = "隊員", .persona = "簡短說明",
            .ai = ai_find("claude"), .model = "sonnet-4",
            .backup = ai_find("codex"), .backup_model = "o3-mini",
            .can = CAN_RUN
        };
    }

    /* First-run screen: single AI playing 3 roles, narrow short window scrolling & wheel. */
    Start st = {0};
    Screen s = {0};
    screen_start(&s, COLORS_256);
    screen_clear(&s, 60, 14);
    start_draw(&st, &s, &team, "/project", NULL);
    char *txt = render_screen(&s);
    CHECK(strstr(txt, "這台電腦只有 Claude，所以由它扮演這 3 個角色。") != NULL);
    free(txt);

    Key k_up = {.kind = KEY_UP};
    Key k_down = {.kind = KEY_DOWN};
    Key k_wdown = {.kind = KEY_WHEEL_DOWN};
    Key k_wup = {.kind = KEY_WHEEL_UP};
    Key k_help = {.kind = KEY_HELP};
    CHECK(start_key(&st, &k_wdown) == START_NOTHING);
    CHECK(st.top > 0);
    CHECK(start_key(&st, &k_wup) == START_NOTHING);
    CHECK(start_key(&st, &k_up) == START_NOTHING && st.on_cards);
    CHECK(start_key(&st, &k_down) == START_NOTHING && st.member == 1);
    CHECK(start_key(&st, &k_down) == START_NOTHING && st.member == 2);
    screen_clear(&s, 60, 14);
    start_draw(&st, &s, &team, "/project", NULL);
    CHECK(start_key(&st, &k_up) == START_NOTHING && st.member == 1);
    CHECK(start_key(&st, &k_up) == START_NOTHING && st.member == 0);
    CHECK(start_key(&st, &k_up) == START_NOTHING);
    CHECK(start_key(&st, &k_help) == START_NOTHING);
    /* Clicking Esc hint while on cards returns focus to buttons instead of leaving. */
    CHECK(start_click(&st, DO_ITEM + 3) == START_NOTHING && !st.on_cards);
    CHECK(start_click(&st, DO_ITEM + 3) == START_LEAVE);

    /* Agree screen: displays model + backup_model, scrolls with up/down/wheel/Home/End/click. */
    Agree ag = {0};
    screen_clear(&s, 60, 14);
    agree_draw(&ag, &s, &team, "/project");
    txt = render_screen(&s);
    CHECK(strstr(txt, "sonnet-4") != NULL);
    CHECK(strstr(txt, "o3-mini") != NULL);
    free(txt);
    Key k_end = {.kind = KEY_END};
    Key k_home = {.kind = KEY_HOME};
    CHECK(agree_key(&ag, &k_down) == AGREE_NOTHING && ag.top == 1);
    CHECK(agree_key(&ag, &k_up) == AGREE_NOTHING && ag.top == 0);
    CHECK(agree_key(&ag, &k_wdown) == AGREE_NOTHING && ag.top > 0);
    CHECK(agree_key(&ag, &k_wup) == AGREE_NOTHING && ag.top == 0);
    CHECK(agree_click(&ag, DO_ITEM + 3) == AGREE_NOTHING && ag.top > 0);
    CHECK(agree_key(&ag, &k_home) == AGREE_NOTHING && ag.top == 0);
    CHECK(agree_key(&ag, &k_end) == AGREE_NOTHING && ag.top > 0);
    CHECK(agree_key(&ag, &k_help) == AGREE_NOTHING);
    screen_free(&s);
}

static void acp_feed_line(Acp *acp, Reply *reply, const char *line)
{
    acp_event(acp, reply, json_parse(line));
}

static void start_acp_prompt(Acp *acp, Reply *reply, Can can)
{
    Ask ask = {.prompt = "Go", .can = can};
    *reply = (Reply){.folder = "/project"};
    acp_start(acp, &ask, "/project");
    buffer_clear(&acp->out);
    acp_feed_line(acp, reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    buffer_clear(&acp->out);
    acp_feed_line(acp, reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"s1\"}}");
    buffer_clear(&acp->out);
}

static void test_acp_and_json_gaps(void)
{
    lang_english = false;
    Acp acp;
    Reply reply;

    /* 1. rawInput command as JSON array and paths in JSON array. */
    start_acp_prompt(&acp, &reply, CAN_RUN);
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{\"sessionId\":\"s1\","
        "\"update\":{\"sessionUpdate\":\"tool_call\",\"toolCallId\":\"a1\",\"kind\":\"execute\","
        "\"status\":\"in_progress\",\"rawInput\":{\"cmd\":[\"git\",\"status\"]}}}}");
    CHECK_TEXT(buffer_string(&reply.status), "正在執行 git status");
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{\"sessionId\":\"s1\","
        "\"update\":{\"sessionUpdate\":\"tool_call\",\"toolCallId\":\"a2\",\"kind\":\"read\","
        "\"status\":\"completed\",\"rawInput\":{\"paths\":[\"/project/x.c\",\"/project/y.c\"]}}}}");
    CHECK(list_has(&reply.read, "x.c") && list_has(&reply.read, "y.c"));

    /* 2. Permission request without toolCallId still validates path/command safely. */
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":50,\"method\":\"session/request_permission\",\"params\":{"
        "\"sessionId\":\"s1\",\"toolCall\":{\"kind\":\"read\",\"rawInput\":{\"path\":"
        "\"/project/x.c\"}},\"options\":[{\"optionId\":\"ok\",\"kind\":\"allow_once\"}]}}");
    CHECK(strstr(buffer_string(&acp.out), "\"ok\"") != NULL);
    buffer_clear(&acp.out);

    /* 3. Unsolicited cancelled with text keeps answer; max_tokens/other without text fail. */
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"method\":\"session/update\",\"params\":{\"sessionId\":\"s1\","
        "\"update\":{\"sessionUpdate\":\"agent_message_chunk\","
        "\"content\":{\"type\":\"text\",\"text\":\"Partial [broken](file:no-close\"}}}}");
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"cancelled\"}}");
    CHECK(reply.finished && strstr(buffer_string(&reply.text), "Partial") != NULL);
    acp_free(&acp);
    reply_free(&reply);

    start_acp_prompt(&acp, &reply, CAN_READ);
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"max_tokens\"}}");
    CHECK(!reply.finished && strstr(buffer_string(&reply.error), "長度上限") != NULL);
    acp_free(&acp);
    reply_free(&reply);

    start_acp_prompt(&acp, &reply, CAN_READ);
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"result\":{\"stopReason\":\"custom_stop\"}}");
    CHECK(!reply.finished && strstr(buffer_string(&reply.error), "custom_stop") != NULL);
    acp_free(&acp);
    reply_free(&reply);

    /* 4. Error data as string & object, missing sessionId, non-object result, early cancel. */
    start_acp_prompt(&acp, &reply, CAN_READ);
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":3,\"error\":{\"code\":-32001,\"message\":\"fail\","
        "\"data\":{\"details\":\"more info\"}}}");
    CHECK(reply.failure == FAIL_OTHER && strstr(buffer_string(&reply.error), "more info") != NULL);
    acp_free(&acp);
    reply_free(&reply);

    Ask ask = {.prompt = "Go", .can = CAN_READ};
    reply = (Reply){.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    buffer_clear(&acp.out);
    acp_feed_line(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":\"not-an-object\"}");
    CHECK(reply.failure == FAIL_OTHER);
    acp_free(&acp);
    reply_free(&reply);

    reply = (Reply){.folder = "/project"};
    acp_start(&acp, &ask, "/project");
    buffer_clear(&acp.out);
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1}}");
    buffer_clear(&acp.out);
    acp_feed_line(&acp, &reply, "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{}}");
    CHECK(reply.failure == FAIL_OTHER && strstr(buffer_string(&reply.error), "sessionId") != NULL);
    acp_free(&acp);
    reply_free(&reply);

    /* 5. Nested grouped mode options when resuming with higher rights. */
    Ask resume_ask = {.prompt = "Go", .can = CAN_RUN, .session = "old1"};
    reply = (Reply){.folder = "/project"};
    acp_start(&acp, &resume_ask, "/project");
    buffer_clear(&acp.out);
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{\"protocolVersion\":1,"
        "\"agentCapabilities\":{\"sessionCapabilities\":{\"resume\":{}}}}}");
    buffer_clear(&acp.out);
    acp_feed_line(&acp, &reply,
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"sessionId\":\"old1\","
        "\"configOptions\":[{\"id\":\"m\",\"category\":\"mode\",\"type\":\"select\","
        "\"currentValue\":\"plan\",\"options\":[{\"group\":\"g\",\"options\":["
        "{\"value\":\"plan\",\"name\":\"Plan\"},{\"value\":\"code\",\"name\":\"Code\"}]}]}]}}");
    CHECK(strstr(buffer_string(&acp.out), "\"code\"") != NULL);
    acp_free(&acp);
    reply_free(&reply);

    /* 6. JSON edge cases: lone surrogate -> U+FFFD, truncated inputs -> NULL. */
    char *s1 = json_string(json_parse("\"\\uD800\""));
    CHECK(s1 != NULL && strcmp(s1, "\xef\xbf\xbd") == 0);
    free(s1);
    CHECK(json_parse("\"unterminated").begin == NULL);
    CHECK(json_parse("[1, 2").begin == NULL);
    CHECK(json_parse("{\"a\":1").begin == NULL);
    CHECK(json_parse("tru").begin == NULL);
    CHECK(json_parse("12e").begin == NULL);
    CHECK(json_parse("\"\\u12\"").begin == NULL);
}

static void test_room_gaps(const char *work)
{
    lang_english = false;
    Buffer dir = {0};
    buffer_format(&dir, "%s/room-gaps", work);
    Buffer meta = {0};
    buffer_format(&meta, "%s/.crossplay", dir.data);
    CHECK(folder_create(work) && folder_create(dir.data) && folder_create(meta.data));
    buffer_free(&meta);

    Team team = {0};
    Buffer prob = {0};
    CHECK(team_parse(&team, "me = Sam\n[一]\nai = claude\nbackup = codex\n", &prob));
    Room room;
    CHECK(room_open(&room, dir.data, &team, &prob));

    /* Save team.ini so room_add / room_edit work cleanly. */
    Buffer ini = {0};
    team_template(&ini, "Sam");
    team_write(&ini, &room.team.members[0]);
    Buffer ini_path = {0};
    buffer_format(&ini_path, "%s/.crossplay/team.ini", dir.data);
    CHECK(file_write(ini_path.data, ini.data, ini.size));

    /* Remove backup while on_backup and backup trouble are active. */
    room.on_backup[0] = true;
    room.trouble[0] = (Trouble){FAIL_QUOTA, room.team.members[0].backup};
    Member no_bk = member_copy(&room.team.members[0]);
    no_bk.backup = NULL;
    CHECK(room_edit(&room, 0, &no_bk, &prob) == CHANGE_NOW);
    CHECK(!room.on_backup[0] && room.trouble[0].failure == FAIL_NONE);
    member_free(&no_bk);

    /* Add up to MAX_MEMBERS (8), then verify 9th is rejected. */
    static char *const extra[8] = {"二", "三", "四", "五", "六", "七", "八", "九"};
    for (size_t i = 0; i < 8; i++) {
        Member m = {.name = extra[i], .role = "隊員", .ai = ai_find("claude"), .can = CAN_READ};
        buffer_clear(&prob);
        bool added = room_add(&room, &m, &prob);
        if (i < 7) {
            CHECK(added);
        } else {
            CHECK(!added && strstr(buffer_string(&prob), "已經有 8 個角色了") != NULL);
        }
    }

    /* Editing an out-of-range member fails with missing_member. */
    buffer_clear(&prob);
    CHECK(room_edit(&room, 99, &room.team.members[0], &prob) == CHANGE_FAILED);

    /* room_explain for FAIL_TIMEOUT and FAIL_STOPPED. */
    Buffer exp = {0};
    room_explain(&exp, room.team.members[0].ai, &room.team.members[0], FAIL_TIMEOUT);
    CHECK(strstr(exp.data, "太久沒有回答") != NULL);
    buffer_clear(&exp);
    room_explain(&exp, room.team.members[0].ai, &room.team.members[0], FAIL_STOPPED);
    CHECK(strstr(exp.data, "已經停止") != NULL);

    buffer_free(&exp);
    buffer_free(&ini_path);
    buffer_free(&ini);
    buffer_free(&prob);
    room_close(&room);
    buffer_free(&dir);
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    /* A room remembers in the home folder what the human agreed to. Keep out of the real one. */
    process_setenv("HOME", argv[1]);
    process_setenv("USERPROFILE", argv[1]);
    test_editor_gaps();
    test_view_gaps();
    test_side_gaps();
    test_allow_gaps();
    test_form_gaps();
    test_start_and_agree_gaps();
    test_acp_and_json_gaps();
    test_room_gaps(argv[1]);
    return check_failures != 0;
}
