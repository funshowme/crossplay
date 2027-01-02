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

static void check_member_fits(const Member *member, bool english, Can can)
{
    CHECK(member->name != NULL && team_name_problem(member->name) == NULL);
    CHECK(member->role != NULL && *member->role != '\0');
    CHECK(member->persona != NULL && *member->persona != '\0');
    CHECK(text_width(member->persona, strlen(member->persona)) <= 48);
    CHECK(member->can == can);
    CHECK_TEXT(member->effort, "medium");
    if (english) {
        check_english(member->name);
        check_english(member->role);
        check_english(member->persona);
    }
}

typedef struct {
    const char *name[2];
    const char *role[2];
    const char *persona[2];
    Can can;
} Expected;

static const Expected expected_members[LINEUP_COUNT][3] = {
    [LINEUP_CODE] = {
        {{"小艾", "Kay"}, {"產品經理", "Product manager"},
         {"先想清楚，再請大家動手", "Thinks first, then asks the others"}, CAN_RUN},
        {{"阿德", "Ade"}, {"工程師", "Engineer"},
         {"寫程式，先說打算怎麼做",
          "Says the plan first, then writes the code"}, CAN_RUN},
        {{"小吉", "Gigi"}, {"測試員", "Tester"},
         {"實際試用，找出問題", "Tries things out and finds problems"}, CAN_RUN}
    },
    [LINEUP_REPORT] = {
        {{"小艾", "Kay"}, {"企劃", "Planner"},
         {"訂大綱，分配誰寫哪一段",
          "Plans the outline and shares out the parts"}, CAN_EDIT},
        {{"阿德", "Ade"}, {"撰稿人", "Writer"},
         {"寫得通順，不講空話", "Writes clearly, without empty words"}, CAN_EDIT},
        {{"小吉", "Gigi"}, {"審稿人", "Editor"},
         {"挑錯，問這句有沒有根據", "Finds mistakes and asks for evidence"}, CAN_READ}
    },
    [LINEUP_EXAM] = {
        {{"小艾", "Kay"}, {"老師", "Teacher"},
         {"用簡單的例子講解", "Explains things with simple examples"}, CAN_READ},
        {{"阿德", "Ade"}, {"出題老師", "Quizmaster"},
         {"一次出一題，等你回答",
          "Asks one question at a time, then waits for you"}, CAN_READ},
        {{"小吉", "Gigi"}, {"助教", "Tutor"},
         {"改答案，把重點寫成筆記",
          "Checks your answers and notes the key points"}, CAN_EDIT}
    },
    [LINEUP_BUGS] = {
        {{"小艾", "Kay"}, {"偵探", "Detective"},
         {"先重現問題，再找原因",
          "Reproduces the problem, then finds the cause"}, CAN_RUN},
        {{"阿德", "Ade"}, {"工程師", "Engineer"},
         {"只改該改的地方", "Changes only what needs to change"}, CAN_RUN},
        {{"小吉", "Gigi"}, {"測試員", "Tester"},
         {"確認修好了，也沒弄壞別的",
          "Makes sure it is fixed and nothing else broke"}, CAN_RUN}
    },
    [LINEUP_STORY] = {
        {{"小艾", "Kay"}, {"說書人", "Narrator"},
         {"推進劇情，留選擇給你",
          "Moves the story along and leaves choices to you"}, CAN_READ},
        {{"阿德", "Ade"}, {"主角", "Hero"},
         {"照自己的個性說話和行動", "Speaks and acts true to character"}, CAN_READ},
        {{"小吉", "Gigi"}, {"搗蛋鬼", "Troublemaker"},
         {"製造意外，讓故事更有趣",
          "Stirs up surprises that make the story more fun"}, CAN_READ}
    }
};

static const char *const expected_names[LINEUP_COUNT][2] = {
    {"寫程式", "Coding"}, {"做報告", "Report"}, {"準備考試", "Exam"},
    {"抓錯誤", "Bug hunt"}, {"說故事", "Story"}
};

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
    check_member_fits(&team.members[0], false, CAN_RUN);
    check_member_fits(&team.members[1], false, CAN_RUN);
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
        check_member_fits(&team.members[i], false, CAN_RUN);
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
        check_member_fits(&team.members[i], true, CAN_RUN);
    }
    team_free(&team);
    lang_english = false;
}

static void test_ready_teams(void)
{
    static const char *const ai_ids[] = {"claude", "codex", "agy"};
    install("claude codex agy");
    for (int en = 0; en < 2; en++) {
        lang_english = en != 0;
        for (int w = 0; w < LINEUP_COUNT; w++) {
            Team team = {.me = copy_text("Alex")};
            CHECK(lineup_make_ready(&team, (Lineup)w));
            CHECK(team.count == 3);
            for (size_t i = 0; i < team.count; i++) {
                const Expected *want = &expected_members[w][i];
                CHECK(team.members[i].ai == ai_find(ai_ids[i]));
                CHECK_TEXT(team.members[i].name, want->name[en]);
                CHECK_TEXT(team.members[i].role, want->role[en]);
                CHECK_TEXT(team.members[i].persona, want->persona[en]);
                CHECK(team.members[i].can == want->can);
                check_member_fits(&team.members[i], en != 0, want->can);
            }
            team_free(&team);
        }
    }
    lang_english = false;
}

static void test_ready_counts(void)
{
    for (int en = 0; en < 2; en++) {
        lang_english = en != 0;
        for (int w = 0; w < LINEUP_COUNT; w++) {
            install("claude codex");
            Team team = {.me = copy_text("Alex")};
            CHECK(lineup_make_ready(&team, (Lineup)w));
            CHECK(team.count == 2);
            for (size_t i = 0; i < team.count; i++) {
                const Expected *want = &expected_members[w][i];
                CHECK(team.members[i].ai == ai_find(i == 0 ? "claude" : "codex"));
                CHECK_TEXT(team.members[i].name, want->name[en]);
                CHECK_TEXT(team.members[i].role, want->role[en]);
                CHECK(team.members[i].can == want->can);
                check_member_fits(&team.members[i], en != 0, want->can);
            }
            team_free(&team);

            install("codex");
            team = (Team){.me = copy_text("Alex")};
            CHECK(lineup_make_ready(&team, (Lineup)w));
            CHECK(team.count == 2);
            for (size_t i = 0; i < team.count; i++) {
                const Expected *want = &expected_members[w][i];
                CHECK(team.members[i].ai == ai_find("codex"));
                CHECK_TEXT(team.members[i].name, want->name[en]);
                CHECK_TEXT(team.members[i].role, want->role[en]);
                CHECK(team.members[i].can == want->can);
                check_member_fits(&team.members[i], en != 0, want->can);
            }
            team_free(&team);

            install("");
            team = (Team){.me = copy_text("Alex")};
            CHECK(!lineup_make_ready(&team, (Lineup)w));
            CHECK(team.count == 0);
            CHECK(team.max_turns == 12 && team.timeout_minutes == 15);
            team_free(&team);
        }
    }
    lang_english = false;
}

static void test_ready_round_trip(void)
{
    install("claude codex agy");
    for (int en = 0; en < 2; en++) {
        lang_english = en != 0;
        for (int w = 0; w < LINEUP_COUNT; w++) {
            Team team = {.me = copy_text("Alex")};
            CHECK(lineup_make_ready(&team, (Lineup)w));
            Buffer text = {0};
            Buffer problem = {0};
            team_template(&text, team.me);
            for (size_t i = 0; i < team.count; i++) {
                team_write(&text, &team.members[i]);
            }
            Team parsed;
            CHECK(team_parse(&parsed, text.data, &problem));
            CHECK(parsed.count == 3);
            for (size_t i = 0; i < parsed.count; i++) {
                CHECK(parsed.members[i].can == expected_members[w][i].can);
                CHECK_TEXT(parsed.members[i].role, expected_members[w][i].role[en]);
            }
            team_free(&parsed);
            buffer_free(&text);
            buffer_free(&problem);
            team_free(&team);
        }
    }
    lang_english = false;
}

static void test_make_matches_code(void)
{
    install("claude codex agy opencode grok");
    for (int en = 0; en < 2; en++) {
        lang_english = en != 0;
        Team first = {.me = copy_text("Alex")};
        Team second = {.me = copy_text("Alex")};
        CHECK(lineup_make(&first));
        CHECK(lineup_make_ready(&second, LINEUP_CODE));
        Buffer a = {0};
        Buffer b = {0};
        team_template(&a, first.me);
        team_template(&b, second.me);
        CHECK(first.count == second.count);
        for (size_t i = 0; i < first.count; i++) {
            team_write(&a, &first.members[i]);
            team_write(&b, &second.members[i]);
        }
        CHECK_TEXT(buffer_string(&a), buffer_string(&b));
        CHECK(a.size == b.size);
        buffer_free(&a);
        buffer_free(&b);
        team_free(&first);
        team_free(&second);
    }
    lang_english = false;
}

static void test_ready_backup(void)
{
    install("codex opencode grok");
    Team report = {.me = copy_text("Alex")};
    CHECK(lineup_make_ready(&report, LINEUP_REPORT));
    CHECK(report.count == 3);
    CHECK(report.members[0].can == CAN_EDIT);
    CHECK(report.members[0].ai == ai_find("codex"));
    CHECK(report.members[0].backup == lineup_backup(ai_find("codex"), CAN_EDIT));
    for (size_t i = 0; i < report.count; i++) {
        const Member *member = &report.members[i];
        CHECK(member->backup == lineup_backup(member->ai, member->can));
    }
    team_free(&report);

    Team bugs = {.me = copy_text("Alex")};
    CHECK(lineup_make_ready(&bugs, LINEUP_BUGS));
    CHECK(bugs.count == 3);
    CHECK(bugs.members[0].can == CAN_RUN);
    CHECK(bugs.members[0].ai == ai_find("codex"));
    CHECK(bugs.members[0].backup == lineup_backup(ai_find("codex"), CAN_RUN));
    for (size_t i = 0; i < bugs.count; i++) {
        const Member *member = &bugs.members[i];
        CHECK(member->backup == lineup_backup(member->ai, member->can));
    }
    team_free(&bugs);
}

static void test_lineup_of(void)
{
    install("claude codex agy");
    for (int en = 0; en < 2; en++) {
        lang_english = en != 0;
        for (int w = 0; w < LINEUP_COUNT; w++) {
            Team team = {.me = copy_text("Alex")};
            CHECK(lineup_make_ready(&team, (Lineup)w));
            CHECK(lineup_of(&team) == (Lineup)w);
            lang_english = en == 0;
            CHECK(lineup_of(&team) == (Lineup)w);
            Team fewer = team;
            fewer.count = 2;
            CHECK(lineup_of(&fewer) == (Lineup)w);
            lang_english = en != 0;
            CHECK(lineup_of(&fewer) == (Lineup)w);
            lang_english = en == 0;
            CHECK(lineup_of(&fewer) == (Lineup)w);
            lang_english = en != 0;
            team_free(&team);
        }
    }
    lang_english = false;

    Team empty = {0};
    CHECK(lineup_of(&empty) == LINEUP_CODE);
    Team null_role = {.count = 2};
    null_role.members[0].role = NULL;
    null_role.members[1].role = NULL;
    CHECK(lineup_of(&null_role) == LINEUP_CODE);
    Team unknown = {.count = 2};
    unknown.members[0].role = "廚師";
    unknown.members[1].role = "No such role";
    CHECK(lineup_of(&unknown) == LINEUP_CODE);

    Team tie = {.count = 2};
    tie.members[0].role = "工程師";
    tie.members[1].role = "測試員";
    CHECK(lineup_of(&tie) == LINEUP_CODE);
    tie.members[0].role = "eNgInEeR";
    tie.members[1].role = "TESTER";
    CHECK(lineup_of(&tie) == LINEUP_CODE);

    Team lower = {.count = 2};
    lower.members[0].role = "pLaNnEr";
    lower.members[1].role = "writer";
    CHECK(lineup_of(&lower) == LINEUP_REPORT);
}

static void test_lineup_find(void)
{
    static const char *const zh[LINEUP_COUNT] = {
        "寫程式", "做報告", "準備考試", "抓錯誤", "說故事"
    };
    static const char *const en[LINEUP_COUNT] = {
        "Coding", "Report", "Exam", "Bug hunt", "Story"
    };
    static const char *const mixed[LINEUP_COUNT] = {
        "CODING", "report", "ExAm", "BUG HUNT", "sToRy"
    };
    for (int i = 0; i < LINEUP_COUNT; i++) {
        CHECK(lineup_find(zh[i]) == i);
        CHECK(lineup_find(en[i]) == i);
        CHECK(lineup_find(mixed[i]) == i);
    }
    CHECK(lineup_find("abc") == -1);
    CHECK(lineup_find("") == -1);
    CHECK(lineup_find(NULL) == -1);
}

static void test_ready_text(void)
{
    for (int en = 0; en < 2; en++) {
        lang_english = en != 0;
        for (int w = 0; w < LINEUP_COUNT; w++) {
            const char *name = lineup_name((Lineup)w);
            CHECK(name != NULL && *name != '\0');
            CHECK_TEXT(name, expected_names[w][en]);
            if (en != 0) {
                check_english(name);
            }
            for (size_t i = 0; i < LINEUP_IDEAS; i++) {
                const char *one = lineup_idea((Lineup)w, i, false);
                const char *many = lineup_idea((Lineup)w, i, true);
                CHECK(one != NULL && *one != '\0');
                CHECK(many != NULL && *many != '\0');
                CHECK(text_width(one, strlen(one)) <= 72);
                CHECK(text_width(many, strlen(many)) <= 72);
                if (en != 0) {
                    check_english(one);
                    check_english(many);
                }
                bool differs = w == LINEUP_CODE && i == 2;
                CHECK(differs ? strcmp(one, many) != 0 : strcmp(one, many) == 0);
            }
            for (size_t several = 0; several < 2; several++) {
                const char *first = lineup_idea((Lineup)w, 0, several != 0);
                const char *second = lineup_idea((Lineup)w, 1, several != 0);
                const char *third = lineup_idea((Lineup)w, 2, several != 0);
                CHECK(strcmp(first, second) != 0);
                CHECK(strcmp(first, third) != 0);
                CHECK(strcmp(second, third) != 0);
            }
        }
    }
    lang_english = false;

    CHECK(strcmp(lineup_name((Lineup)99), lineup_name(LINEUP_CODE)) == 0);
    CHECK(strcmp(lineup_idea((Lineup)99, 0, false),
                 lineup_idea(LINEUP_CODE, 0, false)) == 0);
    CHECK(strcmp(lineup_idea((Lineup)99, 2, true),
                 lineup_idea(LINEUP_CODE, 0, false)) == 0);
    CHECK(strcmp(lineup_idea(LINEUP_CODE, 9, false),
                 lineup_idea(LINEUP_CODE, 0, false)) == 0);
    CHECK(strcmp(lineup_idea(LINEUP_STORY, 9, true),
                 lineup_idea(LINEUP_CODE, 0, false)) == 0);
    CHECK(lineup_name((Lineup)-1) != NULL && *lineup_name((Lineup)-1) != '\0');
    CHECK(lineup_idea((Lineup)-1, 9, true) != NULL);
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
            check_member_fits(&member, en != 0, CAN_RUN);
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
    test_ready_teams();
    test_ready_counts();
    test_ready_round_trip();
    test_make_matches_code();
    test_ready_backup();
    test_lineup_of();
    test_lineup_find();
    test_ready_text();
    test_member();
    test_more_ais();
    test_no_guarantee();
    test_backup_and_warning();
    test_me();
    free(work_folder);
    return check_failures != 0;
}
