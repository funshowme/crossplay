/* Automatic team lineup, new character defaults, backups, user name and warnings. */

#include "check.h"
#include "fake_path.h"
#include "files.h"
#include "home.h"
#include "lang.h"
#include "lineup.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

static const char *program;
static char *work_folder;

/* An empty place for programs, with a name of its own for every test. */
static void no_programs(const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/%s", work_folder, name);
    fake_path(path.data);
    buffer_free(&path);
}

/* Makes only these of the first five AIs look installed, for example "claude codex". */
static void install(const char *names)
{
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ais[i].variable != NULL) {
            process_setenv(ais[i].variable, strstr(names, ais[i].id) != NULL
                           ? program : "crossplay-no-such-program");
        }
    }
}

static void check_english(const char *text)
{
    for (const char *p = text; *p != '\0';) {
        Glyph glyph = text_glyph(p);
        CHECK(glyph.code < 0x2e80);
        p += glyph.bytes;
    }
}

static void check_member_fits(const Member *member, bool english)
{
    CHECK(member->name != NULL && team_name_problem(member->name) == NULL);
    CHECK(member->role != NULL && *member->role != '\0');
    CHECK(member->persona != NULL && *member->persona != '\0');
    CHECK(text_width(member->persona, strlen(member->persona)) <= 48);
    CHECK(member->can == CAN_RUN);
    CHECK_TEXT(member->effort, "medium");
    if (english) {
        check_english(member->name);
        check_english(member->role);
        check_english(member->persona);
    }
}

static void test_make(void)
{
    /* No AI installed. */
    install("");
    Team team = {.me = copy_text("Alex")};
    CHECK(!lineup_make(&team));
    CHECK(team.count == 0);
    team_free(&team);

    /* One AI plays two characters with no backup. */
    install("codex");
    team = (Team){.me = copy_text("Alex")};
    CHECK(lineup_make(&team));
    CHECK(team.count == 2);
    CHECK_TEXT(team.members[0].name, "小艾");
    CHECK_TEXT(team.members[0].role, "產品經理");
    CHECK_TEXT(team.members[0].persona, "先想清楚，再請大家動手");
    CHECK(team.members[0].ai == ai_find("codex") && team.members[0].backup == NULL);
    CHECK_TEXT(team.members[1].name, "阿德");
    CHECK_TEXT(team.members[1].role, "工程師");
    CHECK_TEXT(team.members[1].persona, "寫程式，先說打算怎麼做");
    CHECK(team.members[1].ai == ai_find("codex") && team.members[1].backup == NULL);
    check_member_fits(&team.members[0], false);
    check_member_fits(&team.members[1], false);
    team_free(&team);

    /* Two AIs get two characters, backing each other up. */
    install("claude opencode");
    team = (Team){.me = copy_text("Alex")};
    CHECK(lineup_make(&team));
    CHECK(team.count == 2);
    CHECK(team.members[0].ai == ai_find("claude") && team.members[0].backup == ai_find("opencode"));
    CHECK(team.members[1].ai == ai_find("opencode") && team.members[1].backup == ai_find("claude"));
    team_free(&team);

    /* Five AIs pick the first three in order: claude, codex, agy. */
    install("claude codex agy opencode grok");
    team = (Team){.me = copy_text("Alex")};
    CHECK(lineup_make(&team));
    CHECK(team.count == 3);
    CHECK_TEXT(team.members[0].name, "小艾");
    CHECK_TEXT(team.members[1].name, "阿德");
    CHECK_TEXT(team.members[2].name, "小吉");
    CHECK_TEXT(team.members[2].role, "測試員");
    CHECK_TEXT(team.members[2].persona, "實際試用，找出問題");
    CHECK(team.members[0].ai == ai_find("claude") && team.members[0].backup == ai_find("agy"));
    CHECK(team.members[1].ai == ai_find("codex") && team.members[1].backup == ai_find("agy"));
    CHECK(team.members[2].ai == ai_find("agy") && team.members[2].backup == ai_find("claude"));

    /* Generated team round-trips cleanly through team_write and team_parse. */
    Buffer text = {0};
    Buffer problem = {0};
    team_template(&text, team.me);
    for (size_t i = 0; i < team.count; i++) {
        check_member_fits(&team.members[i], false);
        team_write(&text, &team.members[i]);
    }
    Team parsed;
    CHECK(team_parse(&parsed, text.data, &problem));
    CHECK(parsed.count == 3 && parsed.members[0].can == CAN_RUN);
    team_free(&parsed);
    buffer_free(&text);
    buffer_free(&problem);
    team_free(&team);

    /* Other three AIs follow claude, codex, agy, opencode, grok order. */
    install("codex opencode grok");
    team = (Team){.me = copy_text("Alex")};
    CHECK(lineup_make(&team));
    CHECK(team.count == 3);
    CHECK(team.members[0].ai == ai_find("codex") && team.members[0].backup == ai_find("grok"));
    CHECK(team.members[1].ai == ai_find("opencode") && team.members[1].backup == ai_find("codex"));
    CHECK(team.members[2].ai == ai_find("grok") && team.members[2].backup == ai_find("codex"));
    team_free(&team);

    /* Collision with team->me replaces only the colliding character's name. */
    install("claude codex agy");
    team = (Team){.me = copy_text("小艾")};
    CHECK(lineup_make(&team));
    CHECK(team.count == 3);
    CHECK(strcmp(team.members[0].name, "小艾") != 0);
    CHECK_TEXT(team.members[0].role, "產品經理");
    CHECK_TEXT(team.members[1].name, "阿德");
    CHECK_TEXT(team.members[2].name, "小吉");
    team_free(&team);

    /* English lineup and case-insensitive collision with me. */
    lang_english = true;
    team = (Team){.me = copy_text("KAY")};
    CHECK(lineup_make(&team));
    CHECK(team.count == 3);
    CHECK(!text_same(team.members[0].name, "Kay", 4));
    CHECK_TEXT(team.members[0].role, "Product manager");
    CHECK_TEXT(team.members[1].name, "Ade");
    CHECK_TEXT(team.members[1].role, "Engineer");
    CHECK_TEXT(team.members[2].name, "Gigi");
    CHECK_TEXT(team.members[2].role, "Tester");
    for (size_t i = 0; i < team.count; i++) {
        check_member_fits(&team.members[i], true);
    }
    team_free(&team);
    lang_english = false;
}

static void test_member(void)
{
    install("");
    Member member;
    Team empty = {.me = copy_text("Alex")};
    lineup_member(&member, &empty);
    CHECK(member.ai == ai_find("custom") && member.backup == NULL && member.command == NULL);
    member_free(&member);
    team_free(&empty);

    /* Eight members in a row must have distinct names and prefer unused AIs first. */
    install("claude codex agy opencode grok");
    for (int en = 0; en < 2; en++) {
        lang_english = en != 0;
        Team team = {.me = copy_text(en ? "ade" : "阿德")};
        for (size_t i = 0; i < MAX_MEMBERS; i++) {
            lineup_member(&member, &team);
            check_member_fits(&member, en != 0);
            CHECK(!team_has(&team, member.name));
            if (i < 5) {
                static const char *const expected_ai[] = {"claude", "codex", "agy", "opencode", "grok"};
                CHECK(member.ai == ai_find(expected_ai[i]));
            }
            team.members[team.count++] = member;
        }
        team_free(&team);
    }
    lang_english = false;
}

/* The AIs from the public list only fill up a team that would have less than two AIs. */
static void test_more_ais(void)
{
    no_programs("only-claude");
    install("claude");
    CHECK(fake_install("qwen", program) && fake_install("gemini", program));
    CHECK(fake_install("goose", program));      /* this can be something else */
    Team team = {.me = copy_text("Alex")};
    CHECK(lineup_make(&team) && team.count == 2);
    CHECK(team.members[0].ai == ai_find("claude") && team.members[0].backup == NULL);
    CHECK(team.members[1].ai == ai_find("gemini") && team.members[1].backup == ai_find("claude"));
    CHECK(team.members[1].can == CAN_RUN);
    /* Somebody new is played by an AI that nobody has yet. */
    Member member;
    lineup_member(&member, &team);
    CHECK(member.ai == ai_find("qwen-code"));
    member_free(&member);
    team_free(&team);

    install("claude codex");
    team = (Team){.me = copy_text("Alex")};
    CHECK(lineup_make(&team) && team.count == 2);
    CHECK(team.members[0].ai == ai_find("claude") && team.members[1].ai == ai_find("codex"));
    lineup_member(&member, &team);
    CHECK(member.ai == ai_find("gemini"));
    member_free(&member);
    team_free(&team);

    install("");
    team = (Team){.me = copy_text("Alex")};
    CHECK(lineup_make(&team) && team.count == 2);
    CHECK(team.members[0].ai == ai_find("gemini") && team.members[1].ai == ai_find("qwen-code"));
    CHECK(team.members[0].backup == NULL && team.members[1].backup == NULL);
    team_free(&team);

    no_programs("only-goose");
    CHECK(fake_install("goose", program));
    CHECK(ai_installed(ai_find("goose")) && !ai_installed(ai_find("gemini")));
    team = (Team){.me = copy_text("Alex")};
    CHECK(!lineup_make(&team) && team.count == 0);
    CHECK(team.max_turns == 12 && team.timeout_minutes == 15);
    /* In the table the human sees it, and there is nothing better. */
    lineup_member(&member, &team);
    CHECK(member.ai == ai_find("goose") && member.backup == NULL);
    /* The second character gets another one. */
    CHECK(fake_install("copilot", program));
    team.members[team.count++] = (Member){.name = copy_text("Al"),
                                          .ai = ai_find("github-copilot-cli")};
    member_free(&member);
    lineup_member(&member, &team);
    CHECK(member.ai == ai_find("goose"));
    member_free(&member);
    install("claude");
    team.members[team.count++] = (Member){.name = copy_text("Bo"), .ai = ai_find("claude")};
    lineup_member(&member, &team);
    CHECK(member.ai == ai_find("claude"));
    member_free(&member);
    team_free(&team);
}

static void check_warning(Member member, const char *expected)
{
    Buffer out = {0};
    lineup_warning(&out, &member);
    CHECK_TEXT(buffer_string(&out), expected);
    CHECK((lineup_risk(&member) == NULL) == (*expected == '\0'));
    if (lang_english) {
        check_english(buffer_string(&out));
    }
    buffer_free(&out);
}

/* Nobody knows whether an AI of the public list asks before it does something. */
static void test_no_guarantee(void)
{
    const Ai *gemini = ai_find("gemini");
    const Ai *claude = ai_find("claude");
    check_warning((Member){.name = "小艾", .ai = gemini, .can = CAN_RUN},
                  "提醒：Gemini CLI 執行指令前可能沒有檢查，小艾可能會直接改掉或刪掉檔案。");
    check_warning((Member){.name = "小艾", .ai = gemini, .can = CAN_EDIT},
                  "提醒：Gemini CLI 這一家沒辦法保證。它想執行指令時 Crossplay 會拒絕，"
                  "但它不一定會先問。");
    check_warning((Member){.ai = gemini, .backup = claude, .can = CAN_READ},
                  "提醒：Gemini CLI 這一家沒辦法保證。它想改檔案或執行指令時 Crossplay 會拒絕，"
                  "但它不一定會先問。");
    check_warning((Member){.ai = claude, .backup = gemini, .can = CAN_READ},
                  "提醒：代打的 Gemini CLI 這一家沒辦法保證。它想改檔案或執行指令時 Crossplay "
                  "會拒絕，但它不一定會先問。");
    check_warning((Member){.ai = ai_find("acp"), .command = "bot", .can = CAN_RUN},
                  "提醒：自訂的 AI 執行指令前可能沒有檢查，這個角色可能會直接改掉或刪掉檔案。");
    check_warning((Member){.ai = claude, .backup = ai_find("codex"), .can = CAN_READ}, "");
    lang_english = true;
    check_warning((Member){.name = "Kay", .ai = gemini, .can = CAN_RUN},
                  "Careful: Gemini CLI may run commands without a check, so Kay could change or "
                  "delete files right away.");
    check_warning((Member){.name = "Kay", .ai = claude, .backup = gemini, .can = CAN_EDIT},
                  "Careful: nobody can guarantee this for the backup Gemini CLI. Crossplay "
                  "refuses when it wants to run commands, but it may not ask first.");
    lang_english = false;
}

static void test_backup_and_warning(void)
{
    install("claude codex agy opencode grok");
    CHECK(lineup_backup(ai_find("claude"), CAN_RUN) == ai_find("agy"));
    CHECK(lineup_backup(ai_find("agy"), CAN_RUN) == ai_find("claude"));
    CHECK(lineup_backup(ai_find("grok"), CAN_READ) == ai_find("agy"));
    CHECK(lineup_backup(ai_find("opencode"), CAN_EDIT) == ai_find("agy"));

    install("codex opencode grok");
    CHECK(lineup_backup(ai_find("grok"), CAN_EDIT) == ai_find("opencode"));
    CHECK(lineup_backup(ai_find("grok"), CAN_RUN) == ai_find("codex"));

    install("claude opencode");
    CHECK(lineup_backup(ai_find("claude"), CAN_RUN) == ai_find("opencode"));
    CHECK(lineup_backup(ai_find("claude"), CAN_EDIT) == ai_find("opencode"));

    install("claude");
    CHECK(lineup_backup(ai_find("claude"), CAN_RUN) == NULL);

    Buffer out = {0};
    Member safe = {.name = "小艾", .ai = ai_find("claude"), .backup = ai_find("agy"), .can = CAN_RUN};
    lineup_warning(&out, &safe);
    CHECK_TEXT(buffer_string(&out), "");

    Member unguarded = {.name = "小艾", .ai = ai_find("opencode"), .can = CAN_RUN};
    lineup_warning(&out, &unguarded);
    CHECK_TEXT(buffer_string(&out),
               "提醒：OpenCode 執行指令前沒有任何檢查，小艾可能會直接改掉或刪掉檔案。");

    buffer_clear(&out);
    unguarded.can = CAN_EDIT;
    lineup_warning(&out, &unguarded);
    CHECK_TEXT(buffer_string(&out), "");

    Member backup_unguarded = {
        .name = "小艾", .ai = ai_find("claude"), .backup = ai_find("opencode"), .can = CAN_RUN
    };
    lineup_warning(&out, &backup_unguarded);
    CHECK_TEXT(buffer_string(&out),
               "提醒：代打的 OpenCode 執行指令前沒有任何檢查，小艾可能會直接改掉或刪掉檔案。");

    lang_english = true;
    buffer_clear(&out);
    unguarded.name = "Kay";
    unguarded.can = CAN_RUN;
    lineup_warning(&out, &unguarded);
    CHECK(strstr(buffer_string(&out), "so Kay could change or delete files") != NULL);
    check_english(buffer_string(&out));

    buffer_clear(&out);
    backup_unguarded.name = "Kay";
    lineup_warning(&out, &backup_unguarded);
    CHECK(strstr(buffer_string(&out), "the backup OpenCode") != NULL);
    check_english(buffer_string(&out));
    lang_english = false;

    Member custom = {.name = "Olly", .ai = ai_find("custom"), .can = CAN_RUN};
    buffer_clear(&out);
    lineup_warning(&out, &custom);
    CHECK_TEXT(buffer_string(&out), "");
    buffer_free(&out);
}

static void test_me(void)
{
#ifdef _WIN32
    const char *home_var = "USERPROFILE";
    const char *user_var = "USERNAME";
#else
    const char *home_var = "HOME";
    const char *user_var = "USER";
#endif
    char *old_home = process_getenv(home_var);
    char *old_user = process_getenv(user_var);
#ifndef _WIN32
    char *old_logname = process_getenv("LOGNAME");
#endif
    Buffer home = {0};
    buffer_format(&home, "%s/home", work_folder);
    CHECK(folder_create(home.data));
    process_setenv(home_var, home.data);

    /* System account name from environment. */
    process_setenv(user_var, "Alice");
    char *me = lineup_me();
    CHECK_TEXT(me, "Alice");
    free(me);

#ifndef _WIN32
    process_setenv("USER", NULL);
    process_setenv("LOGNAME", "Bob");
    me = lineup_me();
    CHECK_TEXT(me, "Bob");
    free(me);

    /* Fallback to getpwuid when both USER and LOGNAME are unset. */
    process_setenv("LOGNAME", NULL);
    char *sys_user = process_user();
    CHECK(sys_user != NULL && *sys_user != '\0');
    free(sys_user);
#endif

    /* Invalid system account name falls back to the default in each language. */
    process_setenv(user_var, "bad name");
    lang_english = false;
    me = lineup_me();
    CHECK_TEXT(me, "使用者");
    free(me);
    lang_english = true;
    me = lineup_me();
    CHECK_TEXT(me, "User");
    free(me);
    lang_english = false;

    /* Remembered name wins over system account name. */
    process_setenv(user_var, "Alice");
    home_save_name("Sam");
    me = lineup_me();
    CHECK_TEXT(me, "Sam");
    free(me);

    /* Invalid remembered name is ignored and falls back to system account name. */
    home_save_name("everyone");
    me = lineup_me();
    CHECK_TEXT(me, "Alice");
    free(me);

    process_setenv(home_var, old_home);
    process_setenv(user_var, old_user);
    free(old_home);
    free(old_user);
#ifndef _WIN32
    process_setenv("LOGNAME", old_logname);
    free(old_logname);
#endif
    buffer_free(&home);
}

/* test_lineup PROGRAM WORK-FOLDER */
int main(int argc, char **argv)
{
    if (argc != 3) {
        return 2;
    }
    program = argv[1];
    CHECK(folder_create(argv[2]));
    work_folder = folder_resolve(argv[2]);
    CHECK(work_folder != NULL);
    no_programs("nothing");
    test_make();
    test_member();
    test_more_ais();
    test_no_guarantee();
    test_backup_and_warning();
    test_me();
    free(work_folder);
    return check_failures != 0;
}
