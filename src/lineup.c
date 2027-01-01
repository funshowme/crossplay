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

static void fill_member(Member *member, const Team *team, const Preset *preset, const Ai *ai)
{
    int en = lang_english ? 1 : 0;
    *member = (Member){
        .name = copy_text(pick_name(team, preset->name[en])),
        .role = copy_text(preset->role[en]),
        .persona = copy_text(preset->persona[en]),
        .ai = ai,
        .backup = lineup_backup(ai, CAN_RUN),
        .effort = copy_text("medium"),
        .can = CAN_RUN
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

bool lineup_make(Team *team)
{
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
        fill_member(&team->members[team->count], team, &presets[i], ai);
        team->count++;
    }
    return true;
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
    fill_member(member, team, chosen, ai);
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
