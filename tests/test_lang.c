#include "check.h"
#include "lang.h"
#include "process.h"
#include "prompt.h"
#include "text.h"

#include <stdlib.h>

static void clear(void)
{
    static const char *const names[] = {"CROSSPLAY_LANG", "LC_ALL", "LC_MESSAGES", "LANG"};
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
        process_setenv(names[i], NULL);
    }
}

static void test_words(void)
{
    CHECK(lang_set("en") && lang_english);
    CHECK(lang_set("zh") && !lang_english);
    CHECK(lang_set("en_US.UTF-8") && lang_english);
    CHECK(lang_set("ZH-tw") && !lang_english);
    CHECK(!lang_set("") && !lang_set("english") && !lang_set("fr") && !lang_set("z"));
    CHECK(!lang_english);
}

static void test_detect(void)
{
    clear();
    process_setenv("LANG", "zh_TW.UTF-8");
    process_setenv("CROSSPLAY_LANG", "en");
    lang_detect();
    CHECK(lang_english);
    process_setenv("LANG", "en_US.UTF-8");
    process_setenv("CROSSPLAY_LANG", "zh");
    lang_detect();
    CHECK(!lang_english);
#ifndef _WIN32
    static const struct {
        const char *all;
        const char *messages;
        const char *lang;
        bool english;
    } cases[] = {
        {NULL, NULL, "zh_TW.UTF-8", false}, {NULL, NULL, "zh_CN.GB18030", false},
        {NULL, NULL, "en_US.UTF-8", true}, {NULL, NULL, "ja_JP.UTF-8", true},
        /* These say nothing about the language. */
        {NULL, NULL, NULL, false}, {NULL, NULL, "C", false}, {NULL, NULL, "C.UTF-8", false},
        {NULL, NULL, "POSIX", false}, {"C.UTF-8", NULL, "en_US.UTF-8", true},
        /* The first one counts. */
        {"zh_TW.UTF-8", "en_US.UTF-8", "en_US.UTF-8", false},
        {NULL, "en_US.UTF-8", "zh_TW.UTF-8", true}
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
        clear();
        process_setenv("CROSSPLAY_LANG", i % 2 == 0 ? NULL : "klingon");
        process_setenv("LC_ALL", cases[i].all);
        process_setenv("LC_MESSAGES", cases[i].messages);
        process_setenv("LANG", cases[i].lang);
        lang_english = !cases[i].english;
        lang_detect();
        if (lang_english != cases[i].english) {
            check_failures++;
            fprintf(stderr, "case %u: wrong language\n", (unsigned)i);
        }
    }
#endif
    clear();
}

/* Chinese signs in the English text mean that something was forgotten. The names of the
   characters in these tests are English too. */
static void check_english(const char *text)
{
    for (const char *p = text; *p != '\0';) {
        Glyph glyph = text_glyph(p);
        if (glyph.code >= 0x2e80) {
            check_failures++;
            fprintf(stderr, "not English: %s\n", text);
            return;
        }
        p += glyph.bytes;
    }
}

static void test_team(void)
{
    static const char *const bad[] = {
        "[a b]\n", "[]\n", "[everyone]\n", "[A]\nai = x\n", "[A]\nai = claude -x\n",
        "[A]\nai = claude\nai = codex\n", "max_turns = x\n", "max_turns = 0\n", "x = 1\n",
        "[A]\nai = claude\neffort = x\n", "[A]\nai = claude\ncan = x\n", "[A]\nx = 1\n", "[A\n",
        "[A]\nai = claude\n[a]\nai = codex\n", "[A]\n", "[A]\nai = custom\n", "words\n",
        "[A]\nai = custom\ncommand = x\ncan = run\n", "[A]\nai = claude\ncommand = x\n",
        "[A]\nai = claude\nbackup = claude\n", "me = A\n[A]\nai = claude\n",
        "[12345678901234567890123456789012345678901234567890]\n"
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); i++) {
        Team team;
        Buffer problem = {0};
        CHECK(!team_parse(&team, bad[i], &problem));
        CHECK(strncmp(buffer_string(&problem), "line ", 5) == 0);
        check_english(buffer_string(&problem));
        buffer_free(&problem);
    }
    /* What crossplay writes in one language works in the other. */
    Team team;
    Buffer text = {0};
    Buffer problem = {0};
    team_template(&text, "Sam");
    check_english(text.data);
    buffer_text(&text, "[Ann]\nai = claude\n[Bob]\nai = codex\ncan = edit\n[Cat]\nai = agy\ncan = run\n");
    lang_english = false;
    CHECK(team_parse(&team, text.data, &problem));
    CHECK_TEXT(team.me, "Sam");
    CHECK_TEXT(team.members[0].role, "隊員");
    team_free(&team);
    lang_english = true;
    CHECK(team_parse(&team, text.data, &problem));
    CHECK_TEXT(team.members[0].role, "Teammate");
    CHECK_TEXT(team_can(&team.members[0]), "can only read files");

    /* Older teams may have a character with this name. Notices look different. */
    Team system;
    CHECK(team_parse(&system, "[System]\nai = claude\n", &problem));
    team_free(&system);

    List changed = {0};
    List ran = {0};
    list_add(&changed, "a.c");
    list_add(&changed, "b.c");
    for (int i = 0; i < 6; i++) {
        list_add(&ran, "make");
    }
    Message messages[] = {
        {.name = "Sam", .text = "Hello"}, {.text = "Bob is here."},
        {.name = "Ann", .text = "Done", .ai = "claude", .changed = changed, .ran = ran}
    };
    Chat chat = {.messages = messages, .count = 3};
    Buffer prompt = {0};
    prompt_first(&prompt, &team, 1, &chat);
    CHECK(strstr(prompt.data, "Name: Bob\nJob: Teammate\nPermissions: you can change files") != NULL);
    CHECK(strstr(prompt.data, "\n@Ann (Teammate, can only read files)\n") != NULL);
    CHECK(strstr(prompt.data, "(Notice: Bob is here.)") != NULL);
    CHECK(strstr(prompt.data, "(Changed files: a.c, b.c)") != NULL);
    CHECK(strstr(prompt.data, "(Ran 6 commands, the last ones: make; make;") != NULL);
    CHECK(strstr(prompt.data, "Please go on as Bob.") != NULL);
    CHECK(strstr(prompt.data, "Use the language that the human speaks.") != NULL);
    CHECK(strstr(prompt.data, "different companies") == NULL);
    CHECK(strstr(prompt.data, "Each character has its own conversation and memory.") != NULL);
    check_english(prompt.data);
    lang_english = false;
    buffer_clear(&prompt);
    prompt_first(&prompt, &team, 1, &chat);
    CHECK(strstr(prompt.data, "不同公司") == NULL);
    CHECK(strstr(prompt.data, "每個角色各自有獨立的對話和記憶") != NULL);
    lang_english = true;
    buffer_clear(&prompt);
    prompt_next(&prompt, &team, 0, &chat, 1, team.members[0].ai);
    CHECK(strstr(prompt.data, "There are new messages") != NULL);
    CHECK(strstr(prompt.data, "ask a teammate who may do it") != NULL);
    CHECK(strstr(prompt.data, "Teammates you can call: @Bob (") != NULL);
    CHECK(strstr(prompt.data, "), @Cat (") != NULL);
    check_english(prompt.data);
    check_english(prompt_silent());
    check_english(prompt_check());
    buffer_free(&prompt);
    list_free(&changed);
    list_free(&ran);
    team_free(&team);
    buffer_free(&text);
    buffer_free(&problem);
    lang_english = false;
}

int main(void)
{
    test_words();
    test_detect();
    lang_english = true;
    test_team();
    return check_failures != 0;
}
