#include "create.h"
#include "text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

enum { CAN_COUNT = CAN_RUN + 1 };

static const char *can_choice(size_t can)
{
    return can == CAN_READ ? T("只能看檔案", "Only read files")
        : can == CAN_EDIT ? T("可以改檔案", "Change files")
        : T("可以改檔案和執行指令", "Change files and run commands");
}

bool create_start(Create *create, Team *team, bool can_change_me)
{
    *create = (Create){.team = team, .can_change_me = can_change_me && team->count == 0};
    create->first = team->me == NULL ? ASK_ME : ASK_NAME;
    create->question = create->first;
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ai_installed(&ais[i])) {
            create->ais[create->count++] = &ais[i];
        }
    }
    if (create->count == 0) {
        return false;
    }
    create->member.effort = copy_text("medium");
    return true;
}

void create_free(Create *create)
{
    member_free(&create->member);
    *create = (Create){0};
}

bool create_back(Create *create)
{
    if (!create->can_change_me || create->question != ASK_NAME) {
        return false;
    }
    create->first = ASK_ME;
    create->question = ASK_ME;
    return true;
}

static void add_choice(Buffer *out, size_t number, const char *text)
{
    buffer_format(out, "  %u  %s\n", (unsigned)number, text);
}

void create_ask(Buffer *title, Buffer *details, const Create *create)
{
    const Member *member = &create->member;
    Buffer text = {0};
    switch (create->question) {
    case ASK_ME:
        buffer_text(&text, T("先認識你：你叫什麼名字？", "First, about you: what is your name?"));
        buffer_text(details, T("這是問你自己，不是 AI 角色。角色會這樣叫你，之後不會再問。"
                    "下一題才是創 AI 角色。\n",
                    "This is about you, not about an AI character. The characters will call you "
                    "this, and you will not be asked again. The AI character comes next.\n"));
        break;
    case ASK_NAME:
        if (create->team->count == 0) {
            buffer_text(&text, T("接著創第一個 AI 角色，這個角色叫什麼名字？",
                                 "Now your first AI character: what is its name?"));
            if (create->team->me != NULL) {
                buffer_format(details, T("你是 %s。%s\n", "You are %s.%s\n"), create->team->me,
                              !create->can_change_me ? ""
                              : T("按 Esc 可以改自己的名字。", " Press Esc to change your own name."));
            }
        } else {
            buffer_text(&text, T("角色叫什麼名字？", "What is the name of the character?"));
        }
        buffer_text(details, T("聊天時用 @名字 找這個角色，所以名字裡不能有空格。\n",
                               "In the chat you call it with @name, so the name cannot have "
                               "spaces.\n"));
        break;
    case ASK_AI:
        buffer_format(&text, T("由哪一家 AI 扮演%s？請輸入數字。", "Which AI plays %s? Type a number."),
                      member->name);
        for (size_t i = 0; i < create->count; i++) {
            add_choice(details, i + 1, create->ais[i]->name);
        }
        if (create->team->count != 0) {
            buffer_text(details, T("同一家 AI 可以扮演好幾個角色。\n",
                                   "One AI can play several characters.\n"));
        }
        break;
    case ASK_ROLE:
        buffer_format(&text, T("%s的職務是什麼？", "What is %s's job?"), member->name);
        buffer_format(details, T("例如：工程師、設計師、測試員\n"
                                 "直接按 Enter 跳過，職務就是「%s」。\n",
                                 "For example: Engineer, Designer, Tester\n"
                                 "Press Enter to skip this. The job is then \"%s\".\n"),
                      USUAL_ROLE);
        break;
    case ASK_PERSONA:
        buffer_format(&text, T("%s的個性和說話方式是什麼？",
                              "What are %s's personality and way of speaking?"),
                      member->name);
        buffer_format(details, T("例如：動手派，說話直接，喜歡開玩笑\n"
                      "直接按 Enter 跳過，就照 %s 平常的方式說話。\n",
                      "For example: gets things done, direct, likes to joke\n"
                      "Press Enter to skip this. It then speaks the way %s usually does.\n"),
                      ai_name(member->ai));
        break;
    case ASK_CAN:
        buffer_format(&text, T("%s能做什麼？請輸入數字。", "What may %s do? Type a number."), member->name);
        for (size_t i = 0; i < CAN_COUNT; i++) {
            add_choice(details, i + 1, can_choice(i));
        }
        if (strcmp(member->ai->id, "codex") == 0) {
            buffer_text(details, T("Codex 改檔案時也能在沙箱（受限制的環境）裡執行指令，"
                        "所以選 2 和選 3 一樣。\n",
                        "When Codex may change files, it can also run commands in a sandbox (a "
                        "closed-off environment), so 2 and 3 are the same.\n"));
        }
        buffer_format(details, T("直接按 Enter 跳過，就是 1，%s。\n",
                      "Press Enter to skip this. It is then 1: %s.\n"), can_choice(CAN_READ));
        break;
    default:
        break;
    }
    text_space(title, buffer_string(&text));
    buffer_free(&text);
}

/* Reads "2", or "２" from a Chinese keyboard. Returns 0 for anything else. */
static size_t read_number(const char *text)
{
    size_t number = 0;
    while (*text != '\0') {
        Glyph glyph = text_glyph(text);
        uint32_t digit = glyph.code - (glyph.code >= 0xff10 ? 0xff10 : '0');
        if (digit > 9 || number > 99) {
            return 0;
        }
        number = number * 10 + digit;
        text += glyph.bytes;
    }
    return number;
}

/* Returns the chosen number, or 0 after it added why there is no such choice. */
static size_t read_choice(const char *text, size_t count, Buffer *problem)
{
    size_t number = read_number(text);
    if (number != 0 && number <= count) {
        return number;
    }
    if (*text != '\0') {
        buffer_text(problem, T("沒有「", "There is no choice \""));
        text_fit(problem, text, 20);
        buffer_text(problem, T("」這個選項。", "\". "));
    }
    buffer_text(problem, T("請輸入 1", "Please type 1"));
    if (count > 1) {
        buffer_format(problem, T(" 到 %u 其中一個數字", " to %u"), (unsigned)count);
    }
    buffer_text(problem, T("。", "."));
    return 0;
}

/* Another AI on this computer, because every company has its own usage limit. For someone who
   may run commands, one that checks them comes first. */
static const Ai *choose_backup(const Create *create)
{
    static const char *const order[] = {"agy", "claude", "opencode", "codex", "grok"};
    const Ai *last = NULL;
    for (size_t i = 0; i < sizeof(order) / sizeof(*order); i++) {
        for (size_t j = 0; j < create->count; j++) {
            const Ai *ai = create->ais[j];
            if (ai == create->member.ai || strcmp(ai->id, order[i]) != 0) {
                continue;
            }
            if (ai->guarded || create->member.can != CAN_RUN) {
                return ai;
            }
            last = ai;
        }
    }
    return last;
}

static bool same_as_me(const Team *team, const char *name)
{
    return team->me != NULL && strlen(team->me) == strlen(name)
        && text_same(team->me, name, strlen(name));
}

bool create_answer(Create *create, const char *text, Buffer *problem)
{
    Member *member = &create->member;
    Buffer line = {0};
    /* Pasted text can have several lines, but in team.ini every setting has only one. */
    text_fit(&line, text, INT_MAX);
    const char *answer = buffer_string(&line);
    bool skipped = *answer == '\0';
    bool good = true;
    switch (create->question) {
    case ASK_ME: {
        const char *wrong = team_name_problem(answer);
        if (wrong == NULL && !same_as_me(create->team, answer)
            && team_has(create->team, answer)) {
            wrong = T("這個名字已經有人用了，請換一個",
                      "Somebody already has this name, please choose another one");
        }
        good = wrong == NULL;
        if (!good) {
            buffer_format(problem, T("%s。", "%s."), wrong);
        } else {
            create->new_me |= create->team->me == NULL || strcmp(create->team->me, answer) != 0;
            free(create->team->me);
            create->team->me = copy_text(answer);
        }
        break;
    }
    case ASK_NAME: {
        const char *wrong = team_name_problem(answer);
        if (wrong == NULL && same_as_me(create->team, answer)) {
            wrong = create->can_change_me
                ? T("這是你自己的名字，AI 角色要取別的名字。想改自己的名字，請按 Esc",
                    "This is your own name. The AI character needs another one. To change your "
                    "own name, press Esc")
                : T("這是你自己的名字，AI 角色要取別的名字。"
                    "想改自己的名字，請改 .crossplay/team.ini 的 me，再重新執行 crossplay",
                    "This is your own name. The AI character needs another one. To change your "
                    "own name, change me in .crossplay/team.ini and start crossplay again");
        } else if (wrong == NULL && team_has(create->team, answer)) {
            wrong = T("這個名字已經有人用了，請換一個",
                      "Somebody already has this name, please choose another one");
        }
        good = wrong == NULL;
        if (!good) {
            buffer_format(problem, T("%s。", "%s."), wrong);
        } else {
            free(member->name);
            member->name = copy_text(answer);
        }
        break;
    }
    case ASK_AI: {
        size_t number = read_choice(answer, create->count, problem);
        good = number != 0;
        member->ai = good ? create->ais[number - 1] : NULL;
        break;
    }
    case ASK_ROLE:
        member->role = copy_text(skipped ? USUAL_ROLE : answer);
        break;
    case ASK_PERSONA:
        member->persona = copy_text(answer);
        break;
    case ASK_CAN: {
        size_t number = skipped ? 1 : read_choice(answer, CAN_COUNT, problem);
        good = number != 0;
        if (good) {
            member->can = (Can)(number - 1);
            member->backup = choose_backup(create);
        }
        break;
    }
    default:
        break;
    }
    buffer_free(&line);
    create->question = good ? create->question + 1 : create->question;
    return good;
}

void create_line(Buffer *out, const Create *create, Question question)
{
    const Member *member = &create->member;
    switch (question) {
    case ASK_ME:
        buffer_format(out, T("  你是  %s\n", "  You     %s\n"), create->team->me);
        break;
    case ASK_NAME:
        buffer_format(out, T("  名字  %s\n", "  Name    %s\n"), member->name);
        break;
    case ASK_AI:
        buffer_format(out, T("  AI    %s\n", "  AI      %s\n"), ai_name(member->ai));
        break;
    case ASK_ROLE:
        buffer_format(out, T("  職務  %s\n", "  Job     %s\n"), member->role);
        break;
    case ASK_PERSONA:
        buffer_format(out, T("  個性  %s\n", "  Style   %s\n"), *member->persona != '\0'
                      ? member->persona : T("沒有特別設定", "nothing special"));
        break;
    case ASK_CAN:
        buffer_format(out, T("  權限  %s\n", "  Rights  %s\n"), team_can(member));
        if (member->backup != NULL) {
            buffer_format(out, T("  代打  %s（自動選的，%s 不能用的時候接手）\n",
                          "  Backup  %s (chosen for you, steps in when %s does not work)\n"),
                          ai_name(member->backup), ai_name(member->ai));
        }
        break;
    default:
        break;
    }
}

void create_warning(Buffer *out, const Create *create)
{
    const Member *member = &create->member;
    bool by_backup = member->ai->guarded;
    const Ai *ai = by_backup ? member->backup : member->ai;
    if (member->can != CAN_RUN || ai == NULL || ai->guarded) {
        return;
    }
    Buffer text = {0};
    buffer_format(&text, T("提醒：%s%s 執行指令前沒有任何檢查，%s可能會直接改掉或刪掉檔案。"
                  "不放心的話，把 .crossplay/team.ini 裡的 can 改成 edit，再重新執行 crossplay。",
                  "Careful: %s%s does not check commands before it runs them, so %s could change or "
                  "delete files right away. If you do not want that, change can to edit in "
                  ".crossplay/team.ini and start crossplay again."),
                  by_backup ? T("代打的 ", "the backup ") : "", ai_name(ai), member->name);
    text_space(out, text.data);
    buffer_free(&text);
}
