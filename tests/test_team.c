/* The roster file and who is meant by an @mention. */

#include "check.h"
#include "team.h"

static void check_problem(const char *text, const char *expected)
{
    Team team;
    Buffer problem = {0};
    CHECK(!team_parse(&team, text, &problem));
    CHECK_TEXT(buffer_string(&problem), expected);
    buffer_free(&problem);
}

static void test_parse(void)
{
    Team team;
    Buffer problem = {0};
    /* With the mark that Notepad writes, Windows line ends, comments and extra spaces. */
    CHECK(team_parse(&team,
        "\xef\xbb\xbf# 名單\r\nme = Sam\r\nmax_turns=5\r\n\r\n"
        "[ 小克 ]\r\nai = Claude  sonnet\r\nrole = 產品 經理\r\npersona = a = b # c\r\n"
        "can = run\r\neffort = HIGH\r\nbackup = agy gemini-3\r\n"
        "; 註解\r\n[小歐]\r\nai = custom\r\ncommand = ollama run gemma3:4b\r\n", &problem));
    CHECK_TEXT(buffer_string(&problem), "");
    CHECK_TEXT(team.me, "Sam");
    CHECK(team.max_turns == 5 && team.timeout_minutes == 15 && team.count == 2);
    const Member *member = &team.members[0];
    CHECK_TEXT(member->name, "小克");
    CHECK(member->ai == ai_find("claude") && member->backup == ai_find("agy"));
    CHECK_TEXT(member->model, "sonnet");
    CHECK_TEXT(member->backup_model, "gemini-3");
    CHECK_TEXT(member->role, "產品 經理");
    CHECK_TEXT(member->persona, "a = b # c");
    CHECK_TEXT(member->effort, "high");
    CHECK(member->can == CAN_RUN);
    CHECK_TEXT(team.members[1].command, "ollama run gemma3:4b");
    CHECK_TEXT(team.members[1].role, "隊員");
    CHECK_TEXT(team_can(&team.members[1]), "只能聊天，不會拿到檔案");
    team_free(&team);

    /* Without members it is still a good file. The human makes the first one in the program. */
    CHECK(team_parse(&team, "# 名單\nmax_turns = 5\n", &problem));
    CHECK(team.count == 0 && team.max_turns == 5);
    CHECK_TEXT(team.me, "使用者");
    team_free(&team);

    check_problem("me = a b\n",
                  "第 1 行：名字裡不能有空格或換行，也不能有 @ [ ] / \" ` 這些符號。");
    check_problem("me =\n", "第 1 行：名字不能是空的。");
    check_problem("max_turns = 0\n", "第 1 行：這裡要寫一個大於 0 的數字，而且不能太大。");
    check_problem("max_turns = 99999999999\n", "第 1 行：這裡要寫一個數字，而且不能太大。");
    check_problem("[甲]\nai = gpt\n",
                  "第 2 行：不認識這個 AI。可以寫 claude、codex、agy、opencode、grok，其他家的寫法在 README。");
    check_problem("[甲]\nrole = x\n", "第 1 行：這個角色還沒有寫 ai = …。");
    check_problem("[甲]\nrole = x\n[乙]\nai = codex\n", "第 1 行：這個角色還沒有寫 ai = …。");
    check_problem("[甲]\nai = codex\n[甲]\nai = agy\n", "第 3 行：這個名字已經有人用了。");
    check_problem("[大家]\nai = codex\n", "第 1 行：這個字是用來叫所有人的，不能當名字。");
    check_problem("[甲\nai = codex\n", "第 1 行：角色名字要寫成 [名字]。");
    check_problem("[甲]\nai = codex\ncan = all\n", "第 3 行：can 只能寫 read、edit 或 run。");
    check_problem("[甲]\nai = codex -x\n", "第 2 行：模型名稱不能用 - 開頭。");
    check_problem("[甲]\nai = codex\nbackup = codex\n",
                  "第 1 行：backup 要寫另一個 AI，而且不能是 custom 或 acp。");
    check_problem("[甲]\nai = custom\n", "第 1 行：ai = custom 和 ai = acp 要再寫一行 command = 要執行的程式。");
    check_problem("[甲]\nai = custom\ncommand = x\ncan = read\n",
                  "第 1 行：custom 只能聊天，不能設定 can。");
    check_problem("[甲]\nai = codex\ncommand = x\n", "第 1 行：command 只能和 ai = custom 或 ai = acp 一起用。");
    check_problem("me = 甲\n[甲]\nai = codex\n", "第 2 行：這是你自己的名字（上面的 me），角色要取別的名字。");
    check_problem("[使用者]\nai = codex\n", "第 2 行：me 不能和角色同名。");
    check_problem("[甲]\nai = codex\nhello\n", "第 3 行：看不懂這一行，設定要寫成 名稱 = 內容。");
    check_problem("[甲]\nai = codex\nrole = a\nrole = b\n", "第 4 行：這個設定重複了。");
}

static void test_names(void)
{
    CHECK(team_name_problem("小艾") == NULL);
    CHECK(team_name_problem("Zo\xc3\xab") == NULL);
    CHECK(team_name_problem("阿德2") == NULL);
    CHECK(team_name_problem("Mary-Ann_2.0") == NULL);
    CHECK(team_name_problem("一二三四五六七八九十一二三四五六") == NULL);
    CHECK_TEXT(team_name_problem("一二三四五六七八九十一二三四五六七"), "名字太長了，最多 16 個中文字");
    CHECK_TEXT(team_name_problem(""), "名字不能是空的");
    CHECK_TEXT(team_name_problem("ALL"), "這個字是用來叫所有人的，不能當名字");
    CHECK_TEXT(team_name_problem("系統"), "「系統」是聊天室自己用的，不能當名字");
    static const char *const unusable[] = {"小 艾", "小　艾", "@小艾", "小＠艾", "[艾", "艾]", "a/b", "\"艾"};
    for (size_t i = 0; i < sizeof(unusable) / sizeof(*unusable); i++) {
        CHECK_TEXT(team_name_problem(unusable[i]),
                   "名字裡不能有空格或換行，也不能有 @ [ ] / \" ` 這些符號");
    }
    static const char *const invisible[] = {
        "小\xe2\x80\x8b" "艾",
        "小\xe2\x80\xae" "艾",
        "\xef\xbb\xbf" "小艾",
        "小\xc2\x85" "艾"
    };
    for (size_t i = 0; i < sizeof(invisible) / sizeof(*invisible); i++) {
        CHECK_TEXT(team_name_problem(invisible[i]),
                   "名字裡有看不見的字，請重新打一次");
    }

    Team team;
    Buffer problem = {0};
    CHECK(team_parse(&team, "me = Sam\n[Bob]\nai = codex\n", &problem));
    CHECK(team_has(&team, "bob") && team_has(&team, "SAM") && !team_has(&team, "Bo"));
    team_free(&team);
}

/* What is written has to mean the same when it is read again. */
static void test_write(void)
{
    Buffer text = {0};
    Buffer problem = {0};
    Team team;
    team_template(&text, "Sam");
    CHECK(team_parse(&team, text.data, &problem));
    CHECK_TEXT(team.me, "Sam");
    CHECK(team.count == 0 && team.max_turns == 12 && team.timeout_minutes == 15);
    CHECK(strstr(text.data, "#   persona  個性和說話方式") != NULL);
    team_free(&team);

    const Member full = {.name = "小艾", .role = "產品 經理", .persona = "a = b # c",
                         .ai = ai_find("claude"), .model = "sonnet", .effort = "low",
                         .backup = ai_find("agy"), .backup_model = "gemini-3", .can = CAN_RUN};
    const Member empty = {.name = "小吉", .role = USUAL_ROLE, .persona = "", .ai = ai_find("codex")};
    const Member custom = {.name = "小歐", .role = "吐槽役", .ai = ai_find("custom"),
                           .command = "ollama run gemma3:4b"};
    team_write(&text, &full);
    team_write(&text, &empty);
    team_write(&text, &custom);
    CHECK(team_parse(&team, text.data, &problem));
    CHECK_TEXT(buffer_string(&problem), "");
    CHECK(team.count == 3);
    const Member *member = &team.members[0];
    CHECK_TEXT(member->name, "小艾");
    CHECK_TEXT(member->role, "產品 經理");
    CHECK_TEXT(member->persona, "a = b # c");
    CHECK_TEXT(member->model, "sonnet");
    CHECK_TEXT(member->effort, "low");
    CHECK_TEXT(member->backup_model, "gemini-3");
    CHECK(member->ai == full.ai && member->backup == full.backup && member->can == CAN_RUN);
    CHECK_TEXT(team.members[1].persona, "");
    CHECK(team.members[1].can == CAN_READ && team.members[1].backup == NULL
          && team.members[1].effort == NULL);
    CHECK_TEXT(team.members[2].command, "ollama run gemma3:4b");
    team_free(&team);
    buffer_free(&text);
}

static void check_patch(const char *ini, const Team *before, const Team *after, const char *expected)
{
    Buffer old = {0}, result = {0}, problem = {0};
    buffer_text(&old, ini);
    CHECK(team_patch(&result, &old, before, after, &problem));
    CHECK_TEXT(buffer_string(&problem), "");
    CHECK_TEXT(buffer_string(&result), expected);
    CHECK(result.size == strlen(expected) && memcmp(result.data, expected, result.size) == 0);
    CHECK_TEXT(old.data, ini);
    buffer_free(&old);
    buffer_free(&result);
    buffer_free(&problem);
}

/* Check the bytes, including the blank lines, trailing spaces and missing final newline. */
static void test_patch(void)
{
    static const char ini[] =
        "\xef\xbb\xbf# team\r\n\tme = Me \t\r\n# future = abc\r\n\r\n"
        "  [ 甲 ] \r\n  ai = Claude   old \t\r\ncan=run\r\n# can=run\r\n"
        "can \t= READ  \r\n; for the next one\r\n\r\n"
        "[乙]\rai=agy\rrole = 乙的工作\r"
        "\n# next\n[丙]\nai = codex\nrole = C";
    Team before;
    Buffer problem = {0};
    CHECK(team_parse(&before, ini, &problem));
    CHECK(before.count == 3 && before.members[0].can == CAN_READ);
    Team after = before;
    check_patch(ini, &before, &after, ini);
    after.members[0].name = "新";
    check_patch(ini, &before, &after,
        "\xef\xbb\xbf# team\r\n\tme = Me \t\r\n# future = abc\r\n\r\n"
        "  [ 新 ] \r\n  ai = Claude   old \t\r\ncan=run\r\n# can=run\r\n"
        "can \t= READ  \r\n; for the next one\r\n\r\n"
        "[乙]\rai=agy\rrole = 乙的工作\r"
        "\n# next\n[丙]\nai = codex\nrole = C");
    after = before;
    after.me = "New";
    after.members[0].model = "new";
    after.members[0].can = CAN_EDIT;
    after.members[0].persona = "a = b # c";
    after.members[0].backup = ai_find("codex");
    after.members[0].backup_model = "other";
    after.members[1].role = "設計師";
    after.members[2].effort = "high";
    check_patch(ini, &before, &after,
        "\xef\xbb\xbf# team\r\n\tme = New \t\r\n# future = abc\r\n\r\n"
        "  [ 甲 ] \r\n  ai = claude new \t\r\ncan=run\r\n# can=run\r\n"
        "can \t= edit  \r\npersona = a = b # c\r\nbackup = codex other\r\n"
        "; for the next one\r\n\r\n[乙]\rai=agy\rrole = 設計師\r\n"
        "# next\n[丙]\nai = codex\nrole = C\neffort = high");
    after = before;
    after.members[0] = before.members[1];
    after.members[1] = before.members[2];
    after.count--;
    check_patch(ini, &before, &after,
        "\xef\xbb\xbf# team\r\n\tme = Me \t\r\n# future = abc\r\n\r\n"
        "; for the next one\r\n\r\n[乙]\rai=agy\rrole = 乙的工作\r\n"
        "# next\n[丙]\nai = codex\nrole = C");
    after = before;
    after.members[0] = (Member){.name = "甲", .ai = ai_find("custom"), .role = USUAL_ROLE,
                                .command = "echo hi"};
    check_patch(ini, &before, &after,
        "\xef\xbb\xbf# team\r\n\tme = Me \t\r\n# future = abc\r\n\r\n"
        "  [ 甲 ] \r\n  ai = custom \t\r\n# can=run\r\ncommand = echo hi\r\n"
        "; for the next one\r\n\r\n[乙]\rai=agy\rrole = 乙的工作\r\n"
        "# next\n[丙]\nai = codex\nrole = C");
    team_free(&before);

    const char *lone = "# start\rmax_turns=9\r[One]\rai=claude\rpersona = short\r"
        "backup = agy m\reffort=low\r# keep\r[Two]\rai=codex\r";
    CHECK(team_parse(&before, lone, &problem));
    after = before;
    after.me = "Me";
    after.members[0].persona = NULL;
    after.members[0].backup = NULL;
    after.members[0].backup_model = NULL;
    after.members[0].effort = NULL;
    after.members[0].can = CAN_RUN;
    after.members[1].can = CAN_EDIT;
    check_patch(lone, &before, &after,
        "# start\rmax_turns=9\rme = Me\r[One]\rai=claude\rcan = run\r"
        "# keep\r[Two]\rai=codex\rcan = edit\r");
    team_free(&before);
    buffer_free(&problem);
}

static void test_rejected_patch(void)
{
    Buffer ini = {0}, out = {0}, problem = {0};
    Team team;
    buffer_text(&ini, "me=Me\n[One]\nai=claude\n");
    CHECK(team_parse(&team, ini.data, &problem));
    Team after = team;
    buffer_text(&out, "unchanged");
    after.members[0].role = "job\rcan = run";
    CHECK(!team_patch(&out, &ini, &team, &after, &problem) && problem.size != 0);
    buffer_clear(&problem);
    after = team;
    after.members[0].can = (Can)99;
    CHECK(!team_patch(&out, &ini, &team, &after, &problem) && problem.size != 0);
    buffer_clear(&problem);
    after = team;
    after.members[0].model = "-x";
    CHECK(!team_patch(&out, &ini, &team, &after, &problem) && problem.size != 0);
    buffer_clear(&problem);
    buffer_text(&ini, "can=run\n");
    CHECK(!team_patch(&out, &ini, &team, &team, &problem));
    CHECK_TEXT(problem.data, ".crossplay/team.ini 剛剛被改過，請重新打開 crossplay。");
    CHECK_TEXT(out.data, "unchanged");
    team_free(&team);
    buffer_free(&ini);
    buffer_free(&out);
    buffer_free(&problem);
}

/* Writes down the found members as numbers. */
static void check_mentions(const Team *team, int speaker, const char *text, const char *expected)
{
    size_t found[MAX_MEMBERS];
    size_t count = team_mentions(team, text, speaker, found);
    char numbers[MAX_MEMBERS + 1] = "";
    for (size_t i = 0; i < count; i++) {
        numbers[i] = (char)('0' + found[i]);
    }
    CHECK_TEXT(numbers, expected);
}

static void test_mentions(void)
{
    Team team;
    Buffer problem = {0};
    CHECK(team_parse(&team, "me = Sam\n[小克]\nai = claude\n[阿德]\nai = codex\n[阿德二號]\n"
                     "ai = agy\n[Bob]\nai = grok\n", &problem));
    int human = MENTION_NOBODY;
    check_mentions(&team, human, "大家好", "");
    check_mentions(&team, human, "@阿德你好", "1");
    check_mentions(&team, human, "請＠阿德 和@小克看看，@阿德 先", "10");
    check_mentions(&team, human, "@阿德二號 來", "2");
    check_mentions(&team, human, "@大家 早", "0123");
    check_mentions(&team, human, "@所有人", "0123");
    check_mentions(&team, 1, "@大家 @阿德", "023");
    check_mentions(&team, human, "@Codex @ANTIGRAVITY @grok", "123");
    check_mentions(&team, human, "@bob, hi", "3");
    check_mentions(&team, human, "@Bobby hi", "");
    check_mentions(&team, 0, "@Sam 你決定", "");
    check_mentions(&team, human, "寫信到 me@codex.com 或 a.@bob", "");
    check_mentions(&team, human, "看 `@阿德` 這個字", "");
    check_mentions(&team, human, "看 ``@阿德`` 和 ``a ` @小克``", "");
    check_mentions(&team, human, "兩個 `` 符號 @阿德", "1");
    check_mentions(&team, human, "```@阿德``` @小克", "0");
    check_mentions(&team, human, "一個 ` 符號 @阿德", "1");
    check_mentions(&team, human, "```\n@阿德\n```\n@小克", "0");
    check_mentions(&team, human, "   ~~~ini\r\n@阿德\r\n ~~~~ \t\r\n@小克", "0");
    check_mentions(&team, human, "````\n```\n@阿德\n~~~~\n@Bob\n````\n@小克", "0");
    check_mentions(&team, human, "~~~\n~~~more\n@阿德", "");
    check_mentions(&team, human, "```code```\n@小克", "0");
    check_mentions(&team, human, "- 範例：\n    ```\n    @阿德\n    ```\n@小克", "0");
    check_mentions(&team, human, "(@小克) \"@阿德\"", "01");
    size_t length = 0;
    const char *sam = "@Sam 好";
    CHECK(team_mention(&team, sam, sam + strlen(sam), ' ', &length) == MENTION_ME && length == 4);
    CHECK(team_mention(&team, sam + 1, sam + strlen(sam), ' ', &length) == MENTION_NOBODY);
    team_free(&team);
}

int main(void)
{
    test_parse();
    test_names();
    test_write();
    test_patch();
    test_rejected_patch();
    test_mentions();
    return check_failures != 0;
}
