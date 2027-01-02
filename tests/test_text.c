/* Text, JSON, the message editor and the way messages look on the screen. */

#include "check.h"
#include "editor.h"
#include "json.h"
#include "lang.h"
#include "text.h"
#include "view.h"

#include <stdlib.h>

static void test_json(void)
{
    Json json = json_parse(" {\"a\": {\"b\": [1, \"x\\n\\u4e2d\\ud83d\\ude00\", true]}, \"n\": 42} ");
    CHECK(json.begin != NULL);
    CHECK(json_number(json_member(json, "n")) == 42);
    CHECK(json_member(json, "missing").begin == NULL);
    Json items = json_items(json_member(json_member(json, "a"), "b"));
    CHECK(json_number(json_next(&items)) == 1);
    char *text = json_string(json_next(&items));
    CHECK_TEXT(text, "x\n中😀");
    free(text);
    CHECK(json_true(json_next(&items)));
    CHECK(json_next(&items).begin == NULL);
    CHECK(json_parse("{\"a\":").begin == NULL);
    CHECK(json_parse("{\"a\":1} x").begin == NULL);
    CHECK(json_parse("not json").begin == NULL);

    uint64_t number = 1;
    CHECK(json_uint64(json_parse("0"), &number) && number == 0);
    CHECK(json_uint64(json_member(json, "n"), &number) && number == 42);
    CHECK(json_uint64(json_parse("18446744073709551615"), &number) && number == UINT64_MAX);
    CHECK(!json_uint64(json_member(json, "missing"), &number));
    const char *const invalid[] = {
        "-1", "1.5", "2e3", "\"4\"", "null", "false", "[]", "{}", "18446744073709551616"
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++) {
        CHECK(!json_uint64(json_parse(invalid[i]), &number));
    }
    CHECK(number == UINT64_MAX);

    Buffer out = {0};
    json_add_string(&out, "\"引號\"\\\n\t\x01");
    CHECK_TEXT(out.data, "\"\\\"引號\\\"\\\\\\n\\u0009\\u0001\"");
    char *back = json_string(json_parse(out.data));
    CHECK_TEXT(back, "\"引號\"\\\n\t\x01");
    free(back);
    buffer_free(&out);
}

static void check_clean(const char *text, const char *expected)
{
    Buffer out = {0};
    text_clean(&out, text, strlen(text));
    CHECK_TEXT(buffer_string(&out), expected);
    buffer_free(&out);
}

static void check_fit(const char *text, int columns, const char *expected)
{
    Buffer out = {0};
    text_fit(&out, text, columns);
    CHECK_TEXT(buffer_string(&out), expected);
    buffer_free(&out);
}

static void test_text(void)
{
    check_clean("a\x1b[31mred\x1b[0m b", "ared b");
    check_clean("\x1b]0;title\a" "x\x1b]8;;http://a\x1b\\link", "xlink");
    check_clean("one\r\ntwo\rthree", "one\ntwo\nthree");
    check_clean("bad \xff\xfe end", "bad \xef\xbf\xbd\xef\xbf\xbd end");
    check_clean("cut \xe4\xb8", "cut \xef\xbf\xbd\xef\xbf\xbd");
    check_clean("a\x07\x08" "b\xe2\x80\xae" "c", "abc");

    CHECK(text_width("ab中文", strlen("ab中文")) == 6);
    CHECK(text_width("e\xcc\x81", 3) == 1);
    /* A soft hyphen, a mark for the direction, a joiner, an empty letter, and two that only an
       AI can read. */
    CHECK(text_width("\xc2\xad\xd8\x9c\xe2\x80\x8d\xe3\x85\xa4\xf3\xa0\x81\x81\xf3\xa0\x80\x81", 18) == 0);
    CHECK(text_width("😀", strlen("😀")) == 2);
    CHECK(text_width("─●…", strlen("─●…")) == 3);
    text_wide_symbols(true);
    CHECK(text_width("─●…a中", strlen("─●…a中")) == 9);
    text_wide_symbols(false);

    check_fit("  one\n two  three ", 20, "one two three");
    check_fit("a   bcde", 6, "a bcde");
    check_fit("a\n\t  b", 3, "a b");
    check_fit("中文字很長", 6, "中文…");
    check_fit("abcdef", 6, "abcdef");
    check_fit("abcdefg", 6, "abcde…");
    text_wide_symbols(true);
    check_fit("一二三四", 5, "一…");
    check_fit("一二三四", 6, "一二…");
    text_wide_symbols(false);
}

static void type(Editor *editor, const char *text)
{
    editor_insert(editor, text, strlen(text));
}

static void test_editor(void)
{
    Editor editor = {0};
    type(&editor, "中文 ab");
    CHECK(editor_key(&editor, KEY_LEFT, 20));
    CHECK(editor_key(&editor, KEY_BACKSPACE, 20));
    CHECK_TEXT(editor.text.data, "中文 b");
    editor_key(&editor, KEY_HOME, 20);
    CHECK(!editor_key(&editor, KEY_LEFT, 20));
    editor_key(&editor, KEY_DELETE, 20);
    CHECK_TEXT(editor.text.data, "文 b");
    type(&editor, "好\n");
    CHECK_TEXT(editor.text.data, "好\n文 b");
    editor_key(&editor, KEY_END, 20);
    editor_key(&editor, KEY_DELETE_WORD, 20);
    CHECK_TEXT(editor.text.data, "好\n文 ");
    editor_key(&editor, KEY_DELETE_BEFORE, 20);
    CHECK_TEXT(editor.text.data, "好\n");
    editor_set(&editor, "");
    CHECK(editor.text.size == 0 && editor.caret == 0);
    CHECK(!editor_key(&editor, KEY_UP, 20));

    /* Ten columns hold five Chinese characters. */
    editor_set(&editor, "一二三四五六七");
    Place end = editor_place(&editor, editor.caret, 10);
    CHECK(end.row == 1 && end.column == 4);
    CHECK(editor_key(&editor, KEY_UP, 10));
    CHECK(editor.caret == strlen("一二"));
    CHECK(!editor_key(&editor, KEY_UP, 10));
    CHECK(editor_key(&editor, KEY_DOWN, 10));
    CHECK(editor.caret == editor.text.size);
    Buffer row = {0};
    editor_row(&editor, 1, 10, &row);
    CHECK_TEXT(row.data, "六七");
    buffer_free(&row);

    /* The caret after a full line waits at the start of the next one. */
    editor_set(&editor, "一二三四五");
    end = editor_place(&editor, editor.caret, 10);
    CHECK(end.row == 1 && end.column == 0);

    editor_set(&editor, "@co 你好");
    editor_replace(&editor, 0, 3, "@阿德");
    CHECK_TEXT(editor.text.data, "@阿德 你好");
    CHECK(editor.caret == strlen("@阿德"));
    editor_free(&editor);
}

/* Reads all keys and writes them down as letters. */
static void check_keys(const char *bytes, bool last, const char *expected)
{
    static const char letters[] = ".xEN\tQICRBDwba<>^v[]{}";
    Buffer seen = {0};
    size_t count = strlen(bytes);
    size_t used = 0;
    while (used < count) {
        Key key;
        size_t length = key_read(bytes + used, count - used, last, &key);
        if (length == 0) {
            buffer_text(&seen, "?");
            break;
        }
        if (key.kind == KEY_TEXT) {
            buffer_add(&seen, key.text, key.length);
        } else {
            buffer_add(&seen, &letters[key.kind], 1);
        }
        used += length;
    }
    CHECK_TEXT(buffer_string(&seen), expected);
    buffer_free(&seen);
}

static void test_keys(void)
{
    check_keys("a中\r", true, "a中E");
    check_keys("\n\x1b\r", true, "NN");
    check_keys("\x1b[A\x1b[B\x1b[C\x1b[D\x1bOH\x1b[F\x1b[3~", true, "^v><[]D");
    check_keys("\x1b[200~x\x1b[201~", true, "{x}");
    check_keys("\x1b", false, "?");
    check_keys("\x1b", true, "Q");
    check_keys("\x1b[", false, "?");
    check_keys("\x1b[1;5A", true, "^");
    check_keys("\xe4\xb8", false, "?");
    check_keys("\x03\x04\t\x7f\x17\x15\x0b\x0c", true, "IC\tBwbaR");
}

static char *render(const Team *team, Message message, View view)
{
    Buffer out = {0};
    view_message(&out, team, &message, view);
    return out.data;
}

static void check_view(const Team *team, Message message, View view, const char *expected)
{
    char *text = render(team, message, view);
    CHECK_TEXT(text, expected);
    free(text);
}

static void check_wrap(const char *text, int width, const char *expected)
{
    Buffer out = {0};
    view_text(&out, text, (View){.width = width});
    CHECK_TEXT(buffer_string(&out), expected);
    buffer_free(&out);
}

/* Lines with two columns go on below the second one, when there is room for it. */
static void test_view_text(void)
{
    check_wrap("  ↑ ↓   one two three\n", 20, "  ↑ ↓   one two\n        three\n");
    check_wrap("  /quit      one two\n", 20, "  /quit      one two\n");
    check_wrap("  /quit      one two three\n", 22, "  /quit      one two\n  three\n");
    check_wrap("  one two three four\n", 14, "  one two\n  three four\n");
    check_wrap("  有人正在回答時也可以插話\n", 14, "  有人正在回答\n  時也可以插話\n");
}

static void test_view(void)
{
    Team team;
    Buffer problem = {0};
    CHECK(team_parse(&team, "me = Sam\n[小克]\nai = claude\nrole = 隊長\n[阿德]\nai = codex\n"
                     "backup = agy\n", &problem));
    char *files[] = {"a.c", "b.c"};
    char *commands[] = {"make", "make test"};
    View plain = {0};
    View narrow = {.width = 20};
    View color = {.width = 40, .color = true};

    check_view(&team, (Message){.name = "Sam", .text = "嗨 **大家**"}, plain, "Sam：嗨 **大家**\n\n");
    check_view(&team, (Message){.text = "通知"}, plain, "系統：通知\n\n");
    /* The colors end before the empty line, so that the screen can see it. */
    char *notice = render(&team, (Message){.text = "通知"}, color);
    CHECK(strstr(notice, view_warning) != NULL);
    CHECK_TEXT(notice + strlen(notice) - 2, "\n\n");
    free(notice);
    check_view(&team, (Message){.name = "阿德", .ai = "codex", .text = "好了",
                                .changed = {files, 2}, .ran = {commands, 2}}, plain,
               "阿德：好了\n（改了 a.c、b.c；執行了 2 個指令，最後是 make test）\n\n");

    /* Punctuation never starts a line, and words stay in one piece. */
    check_view(&team, (Message){.name = "Sam", .text = "一二三四五六七八九，然後 hello wonderful world"},
               narrow, "Sam\n  一二三四五六七八\n  九，然後 hello\n  wonderful world\n\n");
    check_view(&team, (Message){.name = "小克", .ai = "claude",
                                .text = "# 標題\n- 第一點，內容比一行還要長\n```c\nint  x;\n```\n`a*b*c`"},
               narrow, "小克 · 隊長（Claude）\n  標題\n  • 第一點，內容比一\n    行還要長\n"
               "    int  x;\n  a*b*c\n\n");
    check_view(&team, (Message){.name = "Sam", .text = "~~~ini\n# title\n~~~~\n# end"},
               narrow, "Sam\n    # title\n  end\n\n");
    check_view(&team, (Message){.name = "阿德", .ai = "agy", .text = "[說明](https://a.b)"},
               (View){.width = 60}, "阿德 · 隊員（Antigravity 代打）\n  說明 (https://a.b)\n\n");
    check_view(&team, (Message){.text = "第一行\n第二行"}, narrow, "※ 第一行\n  第二行\n\n");
    check_view(&team, (Message){.name = "Sam", .text = ""}, narrow, "Sam\n\n");

    char *text = render(&team, (Message){.name = "小克", .ai = "claude",
                                         .text = "@阿德 **快** `x`"}, color);
    CHECK(strstr(text, "\x1b[0m\x1b[1;35m@阿德\x1b[0m") != NULL);
    CHECK(strstr(text, "\x1b[1m快") != NULL);
    CHECK(strstr(text, "**") == NULL && strstr(text, "`") == NULL);
    free(text);

    /* Mentions follow the same rules as team_mentions: addresses and code are left alone. */
    text = render(&team, (Message){.name = "Sam",
                                   .text = "me@codex.com a.@阿德 ``@阿德`` ``a ` b``"}, color);
    CHECK(strstr(text, "\x1b[1;35m") == NULL);
    CHECK(strstr(text, "\x1b[36m@阿德\x1b[0m") != NULL);
    CHECK(strstr(text, "\x1b[36ma ` b\x1b[0m") != NULL);
    free(text);

    Team stars;
    CHECK(team_parse(&stars, "me = Sam\n[A**]\nai = claude\n[A]\nai = codex\n", &problem));
    text = render(&stars, (Message){.name = "Sam", .text = "**hi @A**"}, color);
    CHECK(strstr(text, "**") == NULL);
    CHECK(strstr(text, "\x1b[1;35m@A\x1b[0m") != NULL);
    free(text);
    team_free(&stars);

    Buffer members = {0};
    view_members(&members, &team, plain);
    CHECK_TEXT(members.data, "  小克  隊長  Claude，只能看檔案\n"
               "  阿德  隊員  Codex，只能看檔案（Antigravity 代打）\n");
    buffer_free(&members);
    team_free(&team);
}

static size_t count_of(const char *text, const char *part)
{
    size_t count = 0;
    for (; (text = strstr(text, part)) != NULL; text += strlen(part)) {
        count++;
    }
    return count;
}

/* How often it says that the last command failed, no matter where the lines are broken. */
static size_t failures_shown(const Team *team, const char *command, const char *mark, int width)
{
    Buffer last = {0};
    Buffer line = {0};
    buffer_format(&last, "%s%s", command, mark);
    char *ran[] = {"true", last.data};
    char *text = render(team, (Message){.name = "小吉", .ai = "agy", .text = "好", .ran = {ran, 2}},
                        (View){.width = width});
    for (const char *p = text; *p != '\0'; p++) {
        if (*p != '\n' && *p != ' ') {
            buffer_add(&line, p, 1);
        }
    }
    size_t count = count_of(line.data, lang_english ? "(failed)" : "（沒有成功）");
    size_t wrong = count_of(line.data, lang_english ? "（沒有成功）" : "(failed)");
    free(text);
    buffer_free(&last);
    buffer_free(&line);
    return wrong == 0 ? count : 99;
}

/* This is visible in every width and in both languages, even when crossplay spoke the other
   language at the time of the command. */
static void test_failed_command(void)
{
    static const char *const commands[] = {
        "make",
        "ls -la; which node python3 chromium google-chrome firefox playwright 2>&1; python3 -c 1",
        "echo 一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十"
    };
    static const int widths[] = {0, 20, 40, 60, 80, 200};
    Team team;
    Buffer problem = {0};
    CHECK(team_parse(&team, "me = Sam\n[小吉]\nai = agy\n", &problem));
    for (size_t i = 0; i < 3; i++) {
        for (size_t j = 0; j < 6; j++) {
            for (int english = 0; english < 2; english++) {
                lang_english = english != 0;
                CHECK(failures_shown(&team, commands[i], "", widths[j]) == 0);
                CHECK(failures_shown(&team, commands[i], "（沒有成功）", widths[j]) == 1);
                CHECK(failures_shown(&team, commands[i], " (failed)", widths[j]) == 1);
            }
        }
    }
    lang_english = false;

    char *commands_ran[] = {"make（沒有成功）", "ls -la; which node python3 chromium google-chrome "
                            "firefox playwright 2>&1; python3 -c 1（沒有成功）"};
    Message message = {.name = "小吉", .ai = "agy", .text = "看完了", .ran = {commands_ran, 2}};
    check_view(&team, message, (View){0}, "小吉：看完了\n（執行了 2 個指令，最後是 ls -la; which "
               "node python3 chromium google-chrome firefox p…（沒有成功））\n\n");
    check_view(&team, message, (View){.width = 40}, "小吉 · 隊員（Antigravity）\n  看完了\n"
               "  ↳ 執行了 2 個指令，最後是 ls -la;\n    which node python3 chromium "
               "google-\n    chrome firefox p…（沒有成功）\n\n");
    /* Only the one that is shown matters, and the same words inside a command mean nothing. */
    commands_ran[1] = "echo （沒有成功）嗎";
    check_view(&team, message, (View){0}, "小吉：看完了\n（執行了 2 個指令，最後是 "
               "echo （沒有成功）嗎）\n\n");
    lang_english = true;
    message.ran.count = 1;
    check_view(&team, message, (View){0}, "小吉: 看完了\n(ran make (failed))\n\n");
    lang_english = false;
    team_free(&team);
}

static void test_list(void)
{
    List list = {0};
    CHECK(!list_remove(&list, "a"));
    list_add(&list, "a");
    list_add(&list, "b");
    list_add(&list, "a");
    list_add(&list, "c");
    CHECK(!list_remove(&list, "missing"));
    CHECK(list.count == 4);
    /* Removes only one matching item (the newest one) and keeps the order of the rest. */
    CHECK(list_remove(&list, "a"));
    CHECK(list.count == 3);
    CHECK_TEXT(list.items[0], "a");
    CHECK_TEXT(list.items[1], "b");
    CHECK_TEXT(list.items[2], "c");
    CHECK(list_remove(&list, "b"));
    CHECK(list.count == 2 && strcmp(list.items[0], "a") == 0 && strcmp(list.items[1], "c") == 0);
    CHECK(list_remove(&list, "a"));
    CHECK(list.count == 1 && strcmp(list.items[0], "c") == 0);
    CHECK(list_remove(&list, "c"));
    CHECK(list.count == 0);
    CHECK(!list_remove(&list, "c"));
    list_free(&list);
}

int main(void)
{
    test_list();
    test_json();
    test_text();
    test_editor();
    test_keys();
    test_view();
    test_view_text();
    test_failed_command();
    return check_failures != 0;
}
