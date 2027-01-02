#include "lineup.h"
#include "home.h"
#include "lang.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *name[2];
    const char *role[2];
    const char *persona[2];
} Preset;

/* Every persona fits on two lines of a card in both languages. */
static const Preset presets[] = {
    {{"小艾", "Kay"}, {"產品經理", "Product manager"},
     {"先想清楚，再請大家動手", "Thinks first, then asks the others"}},
    {{"阿德", "Ade"}, {"工程師", "Engineer"},
     {"寫程式，先說打算怎麼做", "Says the plan first, then writes the code"}},
    {{"小吉", "Gigi"}, {"測試員", "Tester"},
     {"實際試用，找出問題", "Tries things out and finds problems"}},
    {{"阿碼", "Ama"}, {"設計師", "Designer"},
     {"把畫面和流程整理清楚", "Makes screens easy to understand"}},
    {{"小歐", "Olly"}, {"審查員", "Reviewer"},
     {"檢查細節，挑出風險", "Checks the details and points out risks"}},
    {{"小敏", "Mina"}, {"研究員", "Researcher"},
     {"查資料，比較不同做法", "Looks things up and compares the options"}},
    {{"阿倫", "Leo"}, {"架構師", "Architect"},
     {"看全局，保持程式簡單", "Sees the whole and keeps the code simple"}},
    {{"小文", "Wen"}, {"文件員", "Writer"},
     {"把用法寫得容易看懂", "Writes instructions that are easy to follow"}}
};

static const char *const extra_names[][2] = {
    {"小安", "Ann"}, {"阿傑", "Ben"}, {"小晴", "Cat"}, {"阿哲", "Dan"},
    {"小凱", "Eva"}, {"阿宇", "Max"}, {"小琳", "Nora"}, {"阿誠", "Sam"}
};

enum {
    PRESET_COUNT = (int)(sizeof(presets) / sizeof(*presets)),
    EXTRA_COUNT = (int)(sizeof(extra_names) / sizeof(*extra_names))
};

typedef struct {
    const char *role[2];
    const char *persona[2];
    Can can;
} ReadySlot;

typedef struct {
    const char *text[2];
    const char *several[2];
} ReadyIdea;

static const char *const lineup_names[LINEUP_COUNT][2] = {
    {"寫程式", "Coding"},
    {"做報告", "Report"},
    {"準備考試", "Exam"},
    {"抓錯誤", "Bug hunt"},
    {"說故事", "Story"}
};

/* LINEUP_CODE takes its roles, personas and permissions from presets[0..2]. */
static const ReadySlot ready_slots[LINEUP_COUNT][3] = {
    [LINEUP_REPORT] = {
        {{"企劃", "Planner"},
         {"訂大綱，分配誰寫哪一段",
          "Plans the outline and shares out the parts"}, CAN_EDIT},
        {{"撰稿人", "Writer"},
         {"寫得通順，不講空話", "Writes clearly, without empty words"}, CAN_EDIT},
        {{"審稿人", "Editor"},
         {"挑錯，問這句有沒有根據", "Finds mistakes and asks for evidence"}, CAN_READ}
    },
    [LINEUP_EXAM] = {
        {{"老師", "Teacher"},
         {"用簡單的例子講解", "Explains things with simple examples"}, CAN_READ},
        {{"出題老師", "Quizmaster"},
         {"一次出一題，等你回答",
          "Asks one question at a time, then waits for you"}, CAN_READ},
        {{"助教", "Tutor"},
         {"改答案，把重點寫成筆記",
          "Checks your answers and notes the key points"}, CAN_EDIT}
    },
    [LINEUP_BUGS] = {
        {{"偵探", "Detective"},
         {"先重現問題，再找原因",
          "Reproduces the problem, then finds the cause"}, CAN_RUN},
        {{"工程師", "Engineer"},
         {"只改該改的地方", "Changes only what needs to change"}, CAN_RUN},
        {{"測試員", "Tester"},
         {"確認修好了，也沒弄壞別的",
          "Makes sure it is fixed and nothing else broke"}, CAN_RUN}
    },
    [LINEUP_STORY] = {
        {{"說書人", "Narrator"},
         {"推進劇情，留選擇給你",
          "Moves the story along and leaves choices to you"}, CAN_READ},
        {{"主角", "Hero"},
         {"照自己的個性說話和行動", "Speaks and acts true to character"}, CAN_READ},
        {{"搗蛋鬼", "Troublemaker"},
         {"製造意外，讓故事更有趣",
          "Stirs up surprises that make the story more fun"}, CAN_READ}
    }
};

/* Only CODE's third idea has a different text when the team has more than one character. */
static const ReadyIdea ready_ideas[LINEUP_COUNT][LINEUP_IDEAS] = {
    [LINEUP_CODE] = {
        {{"做一個猜數字的網頁遊戲",
          "Make a number guessing game as a web page"}, {NULL, NULL}},
        {{"看一下這個資料夾，告訴我裡面有什麼",
          "Look at this folder and tell me what is in it"}, {NULL, NULL}},
        {{"幫我想五個專題題目", "Find five ideas for a project"},
         {"幫我想五個專題題目，你們互相討論",
          "Find five ideas for a project and discuss them"}}
    },
    [LINEUP_REPORT] = {
        {{"我要交一份報告，先幫我訂大綱",
          "I have to hand in a report. Start with an outline"}, {NULL, NULL}},
        {{"看一下這個資料夾的資料，整理成一頁重點",
          "Read the files in this folder and sum them up on one page"}, {NULL, NULL}},
        {{"看看我寫的報告，哪裡需要證據",
          "Read my report and tell me where it needs evidence"}, {NULL, NULL}}
    },
    [LINEUP_EXAM] = {
        {{"我要考國中數學，先教我一元二次方程式",
          "I have a math test. Teach me quadratic equations first"}, {NULL, NULL}},
        {{"考我十題歷史，一次一題", "Quiz me on history: ten questions, one at a time"},
         {NULL, NULL}},
        {{"把這個資料夾的筆記整理成考前重點",
          "Turn the notes in this folder into a short study guide"}, {NULL, NULL}}
    },
    [LINEUP_BUGS] = {
        {{"我的程式一打開就當掉，幫我找原因",
          "My program crashes when it starts. Find out why"}, {NULL, NULL}},
        {{"看一下這個資料夾，找出可能的錯誤",
          "Look through this folder for likely bugs"}, {NULL, NULL}},
        {{"先把測試跑一遍，修好沒過的", "Run the tests and fix the ones that fail"},
         {NULL, NULL}}
    },
    [LINEUP_STORY] = {
        {{"說一個在海底城市的冒險故事，讓我當主角的朋友",
          "Tell an adventure in a city under the sea, and I am the hero's friend"},
         {NULL, NULL}},
        {{"說一個校園懸疑故事，線索讓我自己找",
          "Tell a school mystery and let me find the clues"}, {NULL, NULL}},
        {{"接著我的開頭說下去：那天早上，鬧鐘沒有響",
          "Go on from here: that morning, the alarm never rang"}, {NULL, NULL}}
    }
};

/* The first ones in the table come first, because Crossplay knows them best. The others only
   make sure that two different AIs can talk to each other, unless "all" of them are wanted. */
static size_t installed_ais(const Ai *found[AI_COUNT], bool all)
{
    size_t count = 0;
    for (size_t i = 0; i < AI_COUNT; i++) {
        bool wanted = all || ais[i].acp == NULL || count < 2;
        if (wanted && !ais[i].common && ai_installed(&ais[i])) {
            found[count++] = &ais[i];
        }
    }
    /* With nothing better, the table for a character starts with one of the others. There the
       human sees the name before anything runs. */
    all = all && count == 0;
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (all && ais[i].common && ai_installed(&ais[i])) {
            found[count++] = &ais[i];
        }
    }
    return count;
}

static bool name_taken(const Team *team, const char *name)
{
    return team != NULL && team_has(team, name);
}

static bool role_taken(const Team *team, const char *role)
{
    for (size_t i = 0; team != NULL && i < team->count; i++) {
        const char *other = team->members[i].role;
        if (other != NULL && strlen(other) == strlen(role)
            && text_same(other, role, strlen(role))) {
            return true;
        }
    }
    return false;
}

/* Keeps the preset's own name when free, otherwise picks from the backup pool first so
   later presets keep their usual names. */
static const char *pick_name(const Team *team, const char *preferred)
{
    int en = lang_english ? 1 : 0;
    if (preferred != NULL && !name_taken(team, preferred)) {
        return preferred;
    }
    for (int i = 0; i < EXTRA_COUNT; i++) {
        if (!name_taken(team, extra_names[i][en])) {
            return extra_names[i][en];
        }
    }
    for (int i = 0; i < PRESET_COUNT; i++) {
        if (!name_taken(team, presets[i].name[en])) {
            return presets[i].name[en];
        }
    }
    return extra_names[0][en];
}

static void fill_member(Member *member, const Team *team, const Preset *preset, const Ai *ai,
                        Can can)
{
    int en = lang_english ? 1 : 0;
    *member = (Member){
        .name = copy_text(pick_name(team, preset->name[en])),
        .role = copy_text(preset->role[en]),
        .persona = copy_text(preset->persona[en]),
        .ai = ai,
        .backup = lineup_backup(ai, can),
        .effort = copy_text("medium"),
        .can = can
    };
}

const Ai *lineup_backup(const Ai *ai, Can can)
{
    static const char *const order[] = {"agy", "claude", "opencode", "codex", "grok"};
    const Ai *last = NULL;
    for (size_t i = 0; i < sizeof(order) / sizeof(*order); i++) {
        const Ai *candidate = ai_find(order[i]);
        if (candidate == NULL || candidate == ai || !ai_installed(candidate)) {
            continue;
        }
        if (candidate->guarded || can != CAN_RUN) {
            return candidate;
        }
        last = candidate;
    }
    return last;
}

const char *lineup_name(Lineup which)
{
    if ((int)which < 0 || (int)which >= LINEUP_COUNT) {
        which = LINEUP_CODE;
    }
    return lineup_names[which][lang_english ? 1 : 0];
}

int lineup_find(const char *name)
{
    if (name == NULL || *name == '\0') {
        return -1;
    }
    size_t length = strlen(name);
    for (int i = 0; i < LINEUP_COUNT; i++) {
        for (int en = 0; en < 2; en++) {
            const char *label = lineup_names[i][en];
            if (strlen(label) == length && text_same(label, name, length)) {
                return i;
            }
        }
    }
    return -1;
}

const char *lineup_idea(Lineup which, size_t index, bool several)
{
    if ((int)which < 0 || (int)which >= LINEUP_COUNT || index >= LINEUP_IDEAS) {
        which = LINEUP_CODE;
        index = 0;
    }
    const ReadyIdea *idea = &ready_ideas[which][index];
    int en = lang_english ? 1 : 0;
    if (several && idea->several[en] != NULL) {
        return idea->several[en];
    }
    return idea->text[en];
}

bool lineup_make_ready(Team *team, Lineup which)
{
    if ((int)which < 0 || (int)which >= LINEUP_COUNT) {
        which = LINEUP_CODE;
    }
    const Ai *found[AI_COUNT];
    size_t count = installed_ais(found, false);
    if (team->max_turns == 0) {
        team->max_turns = 12;
    }
    if (team->timeout_minutes == 0) {
        team->timeout_minutes = 15;
    }
    if (count == 0) {
        return false;
    }
    size_t want = count >= 3 ? 3 : 2;
    for (size_t i = 0; i < want && team->count < MAX_MEMBERS; i++) {
        const Ai *ai = found[i < count ? i : 0];
        Preset chosen = presets[i];
        if (which != LINEUP_CODE) {
            const ReadySlot *slot = &ready_slots[which][i];
            chosen.role[0] = slot->role[0];
            chosen.role[1] = slot->role[1];
            chosen.persona[0] = slot->persona[0];
            chosen.persona[1] = slot->persona[1];
        }
        Can can = which == LINEUP_CODE ? CAN_RUN : ready_slots[which][i].can;
        fill_member(&team->members[team->count], team, &chosen, ai, can);
        team->count++;
    }
    return true;
}

bool lineup_make(Team *team)
{
    return lineup_make_ready(team, LINEUP_CODE);
}

static bool role_same(const char *role, const char *other)
{
    if (role == NULL || other == NULL) {
        return false;
    }
    size_t length = strlen(role);
    return length == strlen(other) && text_same(role, other, length);
}

static const char *ready_role(Lineup which, size_t slot, int en)
{
    return which == LINEUP_CODE ? presets[slot].role[en]
        : ready_slots[which][slot].role[en];
}

Lineup lineup_of(const Team *team)
{
    Lineup best = LINEUP_CODE;
    size_t high = 0;
    for (int w = 0; w < LINEUP_COUNT; w++) {
        Lineup which = (Lineup)w;
        size_t count = 0;
        for (size_t i = 0; team != NULL && i < team->count; i++) {
            const char *role = team->members[i].role;
            for (size_t j = 0; role != NULL && j < 3; j++) {
                if (role_same(role, ready_role(which, j, 0))
                    || role_same(role, ready_role(which, j, 1))) {
                    count++;
                    break;
                }
            }
        }
        if (count > high) {
            high = count;
            best = which;
        }
    }
    return best;
}

static size_t ai_uses(const Team *team, const Ai *ai)
{
    size_t uses = 0;
    for (size_t i = 0; team != NULL && i < team->count; i++) {
        uses += team->members[i].ai == ai;
    }
    return uses;
}

void lineup_member(Member *member, const Team *team)
{
    const Ai *found[AI_COUNT];
    size_t count = installed_ais(found, true);
    /* Prefer an installed AI that has no character yet, then the least used one. */
    const Ai *ai = count != 0 ? found[0] : ai_find("custom");
    size_t best = ai_uses(team, ai);
    for (size_t i = 1; i < count; i++) {
        size_t uses = ai_uses(team, found[i]);
        if (uses < best) {
            best = uses;
            ai = found[i];
        }
    }
    int en = lang_english ? 1 : 0;
    const Preset *chosen = NULL;
    for (int i = 0; i < PRESET_COUNT && chosen == NULL; i++) {
        if (!name_taken(team, presets[i].name[en]) && !role_taken(team, presets[i].role[en])) {
            chosen = &presets[i];
        }
    }
    for (int i = 0; i < PRESET_COUNT && chosen == NULL; i++) {
        if (!role_taken(team, presets[i].role[en])) {
            chosen = &presets[i];
        }
    }
    for (int i = 0; i < PRESET_COUNT && chosen == NULL; i++) {
        if (!name_taken(team, presets[i].name[en])) {
            chosen = &presets[i];
        }
    }
    if (chosen == NULL) {
        chosen = &presets[team != NULL ? team->count % (size_t)PRESET_COUNT : 0];
    }
    fill_member(member, team, chosen, ai, CAN_RUN);
}

char *lineup_me(void)
{
    char *name = home_name();
    if (name != NULL && team_name_problem(name) == NULL) {
        return name;
    }
    free(name);
    name = process_user();
    if (name != NULL && team_name_problem(name) == NULL) {
        return name;
    }
    free(name);
    return copy_text(T("使用者", "User"));
}

/* An AI that speaks ACP decides itself when it asks for a permission. */
static bool is_risky(const Ai *ai, Can can)
{
    return ai != NULL && ai_can_work(ai) && (ai->acp != NULL || (can == CAN_RUN && !ai->guarded));
}

const Ai *lineup_risk(const Member *member)
{
    return is_risky(member->ai, member->can) ? member->ai
        : is_risky(member->backup, member->can) ? member->backup : NULL;
}

void lineup_warning(Buffer *out, const Member *member)
{
    const Ai *ai = lineup_risk(member);
    if (ai == NULL) {
        return;
    }
    const char *backup = ai == member->ai ? "" : T("代打的 ", "the backup ");
    const char *who = member->name != NULL && *member->name != '\0'
        ? member->name : T("這個角色", "this character");
    Buffer text = {0};
    if (member->can != CAN_RUN) {
        /* A small window only has room for the start, so that says what matters most. */
        buffer_format(&text, T("提醒：%s%s 這一家沒辦法保證。它想%s時 Crossplay 會拒絕，"
                               "但它不一定會先問。",
                               "Careful: nobody can guarantee this for %s%s. Crossplay refuses "
                               "when it wants to %s, but it may not ask first."),
                      backup, ai_name(ai), member->can == CAN_READ
                      ? T("改檔案或執行指令", "change files or run commands")
                      : T("執行指令", "run commands"));
    } else if (ai->acp != NULL) {
        buffer_format(&text, T("提醒：%s%s 執行指令前可能沒有檢查，%s可能會直接改掉或刪掉檔案。",
                               "Careful: %s%s may run commands without a check, so %s could change "
                               "or delete files right away."), backup, ai_name(ai), who);
    } else {
        buffer_format(&text, T("提醒：%s%s 執行指令前沒有任何檢查，%s可能會直接改掉或刪掉檔案。",
                               "Careful: %s%s does not check commands before it runs them, so %s "
                               "could change or delete files right away."),
                      backup, ai_name(ai), who);
    }
    text_space(out, text.data);
    buffer_free(&text);
}
