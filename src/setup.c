#include "setup.h"
#include "files.h"
#include "home.h"
#include "lang.h"
#include "terminal.h"
#include "text.h"
#include "view.h"

#include <stdlib.h>
#include <string.h>

/* Everything in team.ini that decides which programs start and what they may do. */
static char *list_rights(const Team *team)
{
    static const char *const words[] = {
        [CAN_READ] = "read", [CAN_EDIT] = "edit", [CAN_RUN] = "run"
    };
    Buffer rights = {0};
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        buffer_format(&rights, "%s %s %s", member->name, member->ai->id, words[member->can]);
        if (member->backup != NULL) {
            buffer_format(&rights, " %s", member->backup->id);
        }
        if (member->command != NULL) {
            /* Marked, so that a backup cannot pass for the first word of a command. */
            buffer_format(&rights, " command=%s", member->command);
        }
        buffer_text(&rights, "\n");
    }
    return rights.data;
}

/* A project from the internet can bring its own team.ini, and an AI that may edit files
   could give itself more rights. So the human has to agree to every change. */
static bool confirm(const Team *team, bool ask)
{
    if (!ask) {
        terminal_print(TO_ERROR, T("你還沒有同意過這份名單裡的程式和權限。"
                       "請先執行一次 crossplay，看過名單再決定要不要使用。\n",
                       "You have not agreed to the programs and rights of this team yet.\n"
                       "Please run crossplay once, look at the team and decide whether to use "
                       "it.\n"));
        return false;
    }
    int width, height;
    terminal_size(&width, &height);
    View view = {.width = width > 1 ? width - 1 : 1};
    Buffer out = {0};
    view_text(&out, T("這份名單裡的程式或權限，你還沒有同意過：\n\n",
                        "You have not agreed to the programs or rights of this team yet:\n\n"), view);
    view_members(&out, team, view);
    view_text(&out, T("\n同意後，它們就能照上面寫的權限，讀寫這個資料夾或執行指令。\n",
                        "\nIf you agree, they can read and write this folder or run commands, as "
                        "far as it says above.\n"), view);
    terminal_write(TO_OUTPUT, out.data, out.size);
    buffer_free(&out);
    Buffer answer = {0};
    bool yes = terminal_ask(T("要使用這份名單嗎？要的話請輸入 y：", "Use this team? Type y for yes: "),
                            &answer)
        && (strcmp(buffer_string(&answer), "y") == 0 || strcmp(buffer_string(&answer), "Y") == 0);
    buffer_free(&answer);
    return yes;
}

static bool agree(const char *folder, const Team *team, bool ask)
{
    char *rights = list_rights(team);
    bool agreed = home_allows(folder, rights);
    if (!agreed && confirm(team, ask)) {
        home_allow(folder, rights);
        agreed = true;
    }
    free(rights);
    return agreed;
}

/* Whether the human can make a character now. */
static bool can_create(bool ask)
{
    if (!ask) {
        terminal_print(TO_ERROR, T("這個資料夾還沒有角色。請先執行 crossplay 創一個。\n",
                                   "This folder has no characters yet. Please run crossplay to make "
                                   "one.\n"));
        return false;
    }
    for (size_t i = 0; i < AI_COUNT; i++) {
        if (ai_installed(&ais[i])) {
            return true;
        }
    }
    terminal_print(TO_ERROR, T("這台電腦找不到可以用的 AI。請先安裝並登入至少一個命令列工具：\n"
                   "claude、codex、agy（Antigravity）、opencode 或 grok。安裝方式請看 README。\n",
                   "There is no AI on this computer. Please install at least one of these tools\n"
                   "and sign in: claude, codex, agy (Antigravity), opencode or grok.\n"
                   "The README explains how.\n"));
    return false;
}

/* The name from an earlier project. Returns NULL when there is none that still works. */
static char *known_name(void)
{
    char *name = home_name();
    if (name != NULL && team_name_problem(name) != NULL) {
        free(name);
        return NULL;
    }
    return name;
}

static char *data_path(const char *folder, const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/.crossplay%s", folder, name);
    return path.data;
}

bool setup_has_roster(const char *folder)
{
    char *roster = data_path(folder, "/team.ini");
    Buffer text = {0};
    bool exists = file_is_link(roster) || file_read(roster, &text) != FILE_MISSING;
    buffer_free(&text);
    free(roster);
    return exists;
}

Setup setup_project(const char *folder, bool ask, Team *team)
{
    char *roster = data_path(folder, "/team.ini");
    Buffer text = {0};
    Buffer problem = {0};
    Setup setup = SETUP_REFUSED;
    *team = (Team){0};
    FileResult result = file_read(roster, &text);
    if (result == FILE_ERROR) {
        terminal_print(TO_ERROR, T("讀不到 .crossplay/team.ini。\n",
                                   ".crossplay/team.ini cannot be read.\n"));
    } else if (result == FILE_OK && !team_parse(team, buffer_string(&text), &problem)) {
        terminal_print(TO_ERROR, ".crossplay/team.ini %s\n", problem.data);
    } else if (team->count != 0) {
        setup = agree(folder, team, ask) ? SETUP_READY : SETUP_REFUSED;
    } else if (can_create(ask)) {
        if (result == FILE_MISSING) {
            team->me = known_name();
        }
        setup = SETUP_EMPTY;
    }
    buffer_free(&text);
    buffer_free(&problem);
    free(roster);
    return setup;
}

/* Starts a team.ini. The chat stays out of the Git history of the project. */
static bool write_new(const char *folder, const char *roster, const Buffer *text)
{
    char *data = data_path(folder, "");
    char *ignore = data_path(folder, "/.gitignore");
    bool ok = folder_create(data) && file_write(ignore, "*\n", 2)
        && file_write(roster, text->data, text->size);
    free(data);
    free(ignore);
    return ok;
}

/* Whoever makes a character agrees to what it may do. The rights of the others come from the
   team that is in use and not from the file, which somebody else may have changed. */
static void allow(const char *folder, const Team *team, const Member *member)
{
    Team after = *team;
    after.members[after.count++] = *member;
    char *rights = list_rights(&after);
    home_allow(folder, rights);
    free(rights);
}

static void remember_name(const char *me)
{
    char *known = known_name();
    if (known == NULL || strcmp(known, me) != 0) {
        home_save_name(me);
    }
    free(known);
}

bool setup_add(const char *folder, const Team *team, const Member *member, bool new_name,
               Buffer *problem)
{
    char *roster = data_path(folder, "/team.ini");
    Buffer old = {0};
    Buffer added = {0};
    Team changed;
    bool ok = false;
    FileResult result = file_read(roster, &old);
    if (result == FILE_MISSING) {
        team_template(&added, team->me);
    } else if (old.size != 0 && old.data[old.size - 1] != '\n') {
        buffer_text(&added, "\n");
    }
    team_write(&added, member);
    buffer_add(&old, added.data, added.size);
    buffer_text(problem, ".crossplay/team.ini ");
    if (result == FILE_ERROR) {
        buffer_text(problem, T("讀不到，所以沒辦法存。", "cannot be read, so nothing was saved."));
    } else if (team_parse(&changed, old.data, problem)) {
        bool other_name = team->count == 0 && strcmp(changed.me, team->me) != 0;
        team_free(&changed);
        /* A file that is there already only gets longer, so that no change of the human is lost.
           Without members nobody has agreed to it, so it must not be a link to another file. */
        ok = other_name ? false : result == FILE_MISSING ? write_new(folder, roster, &added)
            : (team->count != 0 || !file_is_link(roster))
                && file_append(roster, added.data, added.size);
        buffer_text(problem, other_name
                    ? T("剛剛被改了，裡面有你的另一個名字。請離開，再重新執行 crossplay。",
                        "was changed just now and has another name for you. Please leave and "
                        "start crossplay again.")
                    : T("沒辦法存，請確認你可以在這個資料夾裡建立檔案。",
                               "cannot be saved. Please check that you can create files in this folder."));
    }
    if (ok) {
        buffer_clear(problem);
        allow(folder, team, member);
        if (new_name) {
            remember_name(team->me);
        }
    }
    buffer_free(&old);
    buffer_free(&added);
    free(roster);
    return ok;
}
