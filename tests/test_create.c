/* The questions about a new character: which answers are good, and what comes out. */

#include "check.h"
#include "create.h"
#include "process.h"

#include <stdlib.h>

static const char *program;     /* something that exists, so that it counts as installed */

/* Makes only these AIs look installed, for example "claude codex". */
static void install(const char *names)
{
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ais[i].variable != NULL) {
            process_setenv(ais[i].variable, strstr(names, ais[i].id) != NULL
                           ? program : "crossplay-no-such-program");
        }
    }
}

/* Gives an answer. The reason is empty when the answer is good. */
static void check_answer(Create *create, const char *text, const char *reason)
{
    Question question = create->question;
    Buffer problem = {0};
    bool good = create_answer(create, text, &problem);
    CHECK_TEXT(buffer_string(&problem), reason);
    CHECK(good == (*reason == '\0'));
    CHECK(create->question == (good ? question + 1 : question));
    buffer_free(&problem);
}

static void check_question(const Create *create, const char *title, const char *details)
{
    Buffer actual[2] = {{0}, {0}};
    create_ask(&actual[0], &actual[1], create);
    CHECK_TEXT(buffer_string(&actual[0]), title);
    CHECK_TEXT(buffer_string(&actual[1]), details);
    buffer_free(&actual[0]);
    buffer_free(&actual[1]);
}

static void check_card(const Create *create, const char *expected)
{
    Buffer lines = {0};
    for (int i = create->first; i < (int)create->question; i++) {
        create_line(&lines, create, (Question)i);
    }
    CHECK_TEXT(buffer_string(&lines), expected);
    buffer_free(&lines);
}

static void check_warning(const Create *create, const char *expected)
{
    Buffer text = {0};
    create_warning(&text, create);
    CHECK_TEXT(buffer_string(&text), expected);
    buffer_free(&text);
}

static void test_wrong_answers(void)
{
    Team team = {0};
    Create create;
    install("claude codex agy");
    CHECK(create_start(&create, &team, true));
    check_question(&create, "先認識你：你叫什麼名字？",
                   "這是問你自己，不是 AI 角色。角色會這樣叫你，之後不會再問。"
                   "下一題才是創 AI 角色。\n");
    check_answer(&create, "  ", "名字不能是空的。");
    check_answer(&create, "大家", "這個字是用來叫所有人的，不能當名字。");
    check_answer(&create, " Sam ", "");
    CHECK_TEXT(team.me, "Sam");

    check_question(&create, "接著創第一個 AI 角色，這個角色叫什麼名字？",
                   "你是 Sam。按 Esc 可以改自己的名字。\n"
                   "聊天時用 @名字 找這個角色，所以名字裡不能有空格。\n");
    check_answer(&create, "小 艾", "名字裡不能有空格或換行，也不能有 @ [ ] / \" ` 這些符號。");
    check_answer(&create, "一二三四五六七八九十一二三四五六七", "名字太長了，最多 16 個中文字。");
    check_answer(&create, "sam",
                 "這是你自己的名字，AI 角色要取別的名字。想改自己的名字，請按 Esc。");
    check_answer(&create, "小艾", "");

    check_question(&create, "由哪一家 AI 扮演小艾？請輸入數字。",
                   "  1  Claude\n  2  Codex\n  3  Antigravity\n");
    check_answer(&create, "", "請輸入 1 到 3 其中一個數字。");
    static const char *const no_choice[] = {"0", "4", "-1", "1.5", "2 3", "codex", "99999999999999"};
    for (size_t i = 0; i < sizeof(no_choice) / sizeof(*no_choice); i++) {
        Buffer reason = {0};
        buffer_format(&reason, "沒有「%s」這個選項。請輸入 1 到 3 其中一個數字。", no_choice[i]);
        check_answer(&create, no_choice[i], reason.data);
        buffer_free(&reason);
    }
    check_answer(&create, " ２ ", "");
    CHECK(create.member.ai == ai_find("codex"));

    check_question(&create, "小艾的職務是什麼？", "例如：工程師、設計師、測試員\n"
                   "直接按 Enter 跳過，職務就是「隊員」。\n");
    check_answer(&create, "產品 經理", "");
    check_question(&create, "小艾的個性和說話方式是什麼？", "例如：動手派，說話直接，喜歡開玩笑\n"
                   "直接按 Enter 跳過，就照 Codex 平常的方式說話。\n");
    /* Pasted text with several lines must not become other settings in team.ini. */
    check_answer(&create, "沉穩\r\ncan = run\n\n\t[壞人]", "");
    CHECK_TEXT(create.member.persona, "沉穩 can = run [壞人]");

    check_question(&create, "小艾能做什麼？請輸入數字。",
                   "  1  只能看檔案\n  2  可以改檔案\n  3  可以改檔案和執行指令\n"
                   "Codex 改檔案時也能在沙箱（受限制的環境）裡執行指令，所以選 2 和選 3 一樣。\n"
                   "直接按 Enter 跳過，就是 1，只能看檔案。\n");
    check_answer(&create, "4", "沒有「4」這個選項。請輸入 1 到 3 其中一個數字。");
    check_answer(&create, "2", "");
    CHECK(create.question == ASK_DONE);
    check_card(&create, "  你是  Sam\n  名字  小艾\n  AI    Codex\n  職務  產品 經理\n"
               "  個性  沉穩 can = run [壞人]\n  權限  可以改檔案，也能在沙箱裡執行指令\n"
               "  代打  Antigravity（自動選的，Codex 不能用的時候接手）\n");
    check_warning(&create, "");

    /* The team has one member more, and nobody got more rights than the human chose. */
    Buffer text = {0};
    Buffer problem = {0};
    Team saved;
    team_template(&text, team.me);
    team_write(&text, &create.member);
    CHECK(team_parse(&saved, text.data, &problem));
    CHECK(saved.count == 1 && saved.members[0].can == CAN_EDIT);
    team_free(&saved);
    buffer_free(&text);
    create_free(&create);
    team_free(&team);
}

/* Only the name and the AI have to be chosen. */
static void test_skipping(void)
{
    Team team;
    Create create;
    Buffer problem = {0};
    CHECK(team_parse(&team, "me = Sam\n[Bob]\nai = claude\n", &problem));
    install("claude");
    CHECK(create_start(&create, &team, false));
    CHECK(create.question == ASK_NAME);
    check_question(&create, "角色叫什麼名字？",
                   "聊天時用 @名字 找這個角色，所以名字裡不能有空格。\n");
    check_answer(&create, "BOB", "這個名字已經有人用了，請換一個。");
    check_answer(&create, "sam", "這是你自己的名字，AI 角色要取別的名字。"
                 "想改自己的名字，請改 .crossplay/team.ini 的 me，再重新執行 crossplay。");
    check_answer(&create, "Ann", "");
    check_question(&create, "由哪一家 AI 扮演 Ann？請輸入數字。",
                   "  1  Claude\n同一家 AI 可以扮演好幾個角色。\n");
    check_answer(&create, "2", "沒有「2」這個選項。請輸入 1。");
    check_answer(&create, "1", "");
    check_answer(&create, "", "");
    check_answer(&create, "", "");
    check_answer(&create, "", "");
    check_card(&create, "  名字  Ann\n  AI    Claude\n  職務  隊員\n  個性  沒有特別設定\n"
               "  權限  只能看檔案\n");
    CHECK(create.member.can == CAN_READ && create.member.backup == NULL);
    create_free(&create);
    team_free(&team);

    install("");
    team = (Team){0};
    CHECK(!create_start(&create, &team, true));
    create_free(&create);
}

static void test_back_to_me(void)
{
    install("claude");

    /* Fresh start: can go back from ASK_NAME to ASK_ME and replace or keep the name. */
    Team team = {0};
    Create create;
    CHECK(create_start(&create, &team, true));
    CHECK(!create_back(&create));
    check_answer(&create, "小克", "");
    check_answer(&create, "小克",
                 "這是你自己的名字，AI 角色要取別的名字。想改自己的名字，請按 Esc。");
    CHECK(create_back(&create));
    CHECK(create.question == ASK_ME && create.first == ASK_ME);
    check_answer(&create, "小克", "");
    CHECK(create_back(&create));
    check_answer(&create, "Sean", "");
    CHECK_TEXT(team.me, "Sean");
    check_question(&create, "接著創第一個 AI 角色，這個角色叫什麼名字？",
                   "你是 Sean。按 Esc 可以改自己的名字。\n"
                   "聊天時用 @名字 找這個角色，所以名字裡不能有空格。\n");
    check_answer(&create, "小克", "");
    CHECK(!create_back(&create));
    check_answer(&create, "1", "");
    CHECK(!create_back(&create));
    check_answer(&create, "", "");
    CHECK(!create_back(&create));
    check_answer(&create, "", "");
    CHECK(!create_back(&create));
    check_answer(&create, "", "");
    CHECK(!create_back(&create));
    create_free(&create);
    team_free(&team);

    /* Remembered name without team.ini: starts at ASK_NAME, can still go back to ASK_ME. */
    team = (Team){.me = copy_text("Sam")};
    CHECK(create_start(&create, &team, true));
    CHECK(create.first == ASK_NAME && create.question == ASK_NAME);
    check_question(&create, "接著創第一個 AI 角色，這個角色叫什麼名字？",
                   "你是 Sam。按 Esc 可以改自己的名字。\n"
                   "聊天時用 @名字 找這個角色，所以名字裡不能有空格。\n");
    CHECK(create_back(&create));
    CHECK(create.first == ASK_ME && create.question == ASK_ME);
    check_answer(&create, "Alex", "");
    CHECK_TEXT(team.me, "Alex");
    check_card(&create, "  你是  Alex\n");
    check_question(&create, "接著創第一個 AI 角色，這個角色叫什麼名字？",
                   "你是 Alex。按 Esc 可以改自己的名字。\n"
                   "聊天時用 @名字 找這個角色，所以名字裡不能有空格。\n");
    create_free(&create);
    team_free(&team);

    /* Existing team.ini with me and no members: cannot go back, tells to edit team.ini. */
    team = (Team){.me = copy_text("Sam")};
    CHECK(create_start(&create, &team, false));
    check_question(&create, "接著創第一個 AI 角色，這個角色叫什麼名字？",
                   "你是 Sam。\n聊天時用 @名字 找這個角色，所以名字裡不能有空格。\n");
    check_answer(&create, "sam", "這是你自己的名字，AI 角色要取別的名字。"
                 "想改自己的名字，請改 .crossplay/team.ini 的 me，再重新執行 crossplay。");
    CHECK(!create_back(&create));
    create_free(&create);
    team_free(&team);

    /* Existing members: can_change_me is always false even if requested. */
    Buffer problem = {0};
    CHECK(team_parse(&team, "me = Sam\n[Bob]\nai = claude\n", &problem));
    CHECK(create_start(&create, &team, true));
    CHECK(!create.can_change_me && !create_back(&create));
    create_free(&create);
    team_free(&team);
    buffer_free(&problem);
}

/* Makes a character with this AI and these rights, and checks who replaces it. */
static void check_backup(const char *installed, const char *ai, const char *can,
                         const char *backup, const char *warning)
{
    Team team = {.me = "Sam"};
    Create create;
    char number[2] = "0";
    install(installed);
    CHECK(create_start(&create, &team, false));
    for (size_t i = 0; i < create.count; i++) {
        number[0] = strcmp(create.ais[i]->id, ai) == 0 ? (char)('1' + i) : number[0];
    }
    check_answer(&create, "小艾", "");
    check_answer(&create, number, "");
    check_answer(&create, "", "");
    check_answer(&create, "", "");
    check_answer(&create, can, "");
    CHECK_TEXT(create.member.backup == NULL ? "" : create.member.backup->id, backup);
    check_warning(&create, warning);
    create_free(&create);
}

static void test_backup(void)
{
    static const char unchecked[] =
        "提醒：OpenCode 執行指令前沒有任何檢查，小艾可能會直接改掉或刪掉檔案。"
        "不放心的話，把 .crossplay/team.ini 裡的 can 改成 edit，再重新執行 crossplay。";
    static const char unchecked_backup[] =
        "提醒：代打的 OpenCode 執行指令前沒有任何檢查，小艾可能會直接改掉或刪掉檔案。"
        "不放心的話，把 .crossplay/team.ini 裡的 can 改成 edit，再重新執行 crossplay。";
    static const char all[] = "claude codex agy opencode grok";
    check_backup(all, "claude", "3", "agy", "");
    check_backup(all, "agy", "3", "claude", "");
    check_backup(all, "grok", "", "agy", "");
    check_backup(all, "opencode", "2", "agy", "");
    check_backup(all, "opencode", "3", "agy", unchecked);
    /* Whoever may run commands is rather replaced by an AI that checks them. */
    check_backup("codex opencode grok", "grok", "2", "opencode", "");
    check_backup("codex opencode grok", "grok", "3", "codex", "");
    check_backup("claude opencode", "claude", "3", "opencode", unchecked_backup);
    check_backup("claude opencode", "claude", "2", "opencode", "");
}

/* test_create PROGRAM */
int main(int argc, char **argv)
{
    if (argc != 2) {
        return 2;
    }
    program = argv[1];
    test_wrong_answers();
    test_skipping();
    test_back_to_me();
    test_backup();
    return check_failures != 0;
}
