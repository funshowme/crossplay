#include "setup.h"
#include "chat.h"
#include "files.h"
#include "home.h"
#include "lang.h"
#include "terminal.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>

/* Everything in team.ini that decides which programs start and what they may do. */
static char *list_rights(const Team *team)
{
    Buffer rights = {0};
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        buffer_format(&rights, "%s %s %s", member->name, member->ai->id,
                      team_can_word(member->can));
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
static bool agreed(const char *folder, const Team *team)
{
    char *rights = list_rights(team);
    /* Without members there are no rights. */
    bool known = rights != NULL && home_allows(folder, rights);
    free(rights);
    return known;
}

void setup_agree(const char *folder, const Team *team)
{
    if (team->count != 0 && !agreed(folder, team)) {
        char *rights = list_rights(team);
        home_allow(folder, rights);
        free(rights);
    }
}

static char *data_path(const char *folder, const char *name)
{
    Buffer path = {0};
    buffer_format(&path, "%s/.crossplay%s", folder, name);
    return path.data;
}

Setup setup_project(const char *folder, bool chat, Team *team)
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
        setup = agreed(folder, team) ? SETUP_READY : chat ? SETUP_UNKNOWN : SETUP_REFUSED;
        if (setup == SETUP_REFUSED) {
            terminal_print(TO_ERROR, T("你還沒有同意過這份名單裡的程式和權限。"
                           "請先執行一次 crossplay，看過名單再決定要不要使用。\n",
                           "You have not agreed to the programs and rights of this team yet.\n"
                           "Please run crossplay once, look at the team and decide whether to "
                           "use it.\n"));
        }
    } else if (chat) {
        setup = SETUP_EMPTY;
    } else {
        terminal_print(TO_ERROR, T("這個資料夾還沒有角色。請先執行 crossplay 創一個。\n",
                                   "This folder has no characters yet. Please run crossplay to make "
                                   "one.\n"));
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
    bool ok = folder_create(data) && !file_is_link(data) && file_write(ignore, "*\n", 2)
        && file_create(roster, text->data, text->size) == FILE_OK;
    free(data);
    free(ignore);
    return ok;
}

/* New projects call the human the same as the first one, until they choose another name. */
static void remember_name(const char *me)
{
    char *known = home_name();
    if (known == NULL) {
        home_save_name(me);
    }
    free(known);
}

static bool linked(const char *folder, const char *roster)
{
    char *data = data_path(folder, "");
    bool link = file_is_link(data) || file_is_link(roster);
    free(data);
    return link;
}

static bool save_problem(Buffer *problem)
{
    buffer_text(problem, T(".crossplay/team.ini 沒辦法存，請確認你可以在這個資料夾裡建立檔案。",
                           ".crossplay/team.ini cannot be saved. Please check that you can "
                           "create files in this folder."));
    return false;
}

bool setup_save(const char *folder, const Team *before, const Team *after, Buffer *problem)
{
    char *roster = data_path(folder, "/team.ini");
    Buffer old = {0};
    Buffer changed = {0};
    FileResult result = linked(folder, roster) ? FILE_ERROR : file_read(roster, &old);
    bool ok = false;
    if (result == FILE_MISSING) {
        buffer_text(problem, T(".crossplay/team.ini 剛剛被改過，請重新打開 crossplay。",
                               ".crossplay/team.ini just changed. Please reopen crossplay."));
    } else if (result != FILE_OK) {
        save_problem(problem);
    } else if (team_patch(&changed, &old, before, after, problem)) {
        ok = (old.size == changed.size && strcmp(buffer_string(&old), buffer_string(&changed)) == 0)
            || file_replace(roster, buffer_string(&changed), changed.size);
        if (ok) {
            setup_agree(folder, after);
        } else {
            save_problem(problem);
        }
    }
    buffer_free(&old);
    buffer_free(&changed);
    free(roster);
    return ok;
}

static bool archive_roster(const char *folder, const Buffer *old, Buffer *saved)
{
    char *now = chat_time("%Y%m%d-%H%M%S");
    char *dir = data_path(folder, "/old");
    FileResult result = FILE_ERROR;
    if (!file_is_link(dir) && folder_create(dir) && !file_is_link(dir)) {
        buffer_format(saved, "%s/team-%s.ini", dir, now);
        result = file_create(saved->data, buffer_string(old), old->size);
        for (unsigned number = 2; result == FILE_EXISTS; number++) {
            buffer_clear(saved);
            buffer_format(saved, "%s/team-%s-%u.ini", dir, now, number);
            result = file_create(saved->data, buffer_string(old), old->size);
        }
    }
    free(dir);
    free(now);
    return result == FILE_OK;
}

/* Keeps at most one line break at the end so repeated switches do not pile up blank lines. */
static void trim_blank_lines(Buffer *text)
{
    size_t end = text->size;
    while (end > 0) {
        size_t line = end;
        if (line > 0 && text->data[line - 1] == '\n') {
            line--;
        }
        if (line > 0 && text->data[line - 1] == '\r') {
            line--;
        }
        size_t start = line;
        while (start > 0 && (text->data[start - 1] == ' ' || text->data[start - 1] == '\t')) {
            start--;
        }
        bool blank = start == 0 || text->data[start - 1] == '\n' || text->data[start - 1] == '\r';
        if (!blank || line == end) {
            break;
        }
        end = start;
    }
    text->size = end;
    if (text->data != NULL) {
        text->data[end] = '\0';
    }
}

bool setup_change(const char *folder, const Team *before, const Team *after, Buffer *copy,
                  Buffer *problem)
{
    if (copy != NULL) {
        buffer_clear(copy);
    }
    if (after->me == NULL || after->count == 0 || after->count > MAX_MEMBERS) {
        buffer_text(problem, T("請先填好你的名字和角色。", "Please enter your name and team first."));
        return false;
    }
    char *roster = data_path(folder, "/team.ini");
    Buffer old = {0};
    Buffer cleared = {0};
    Buffer changed = {0};
    Buffer backup = {0};
    FileResult result = linked(folder, roster) ? FILE_ERROR : file_read(roster, &old);
    bool ok = false;
    if (result == FILE_MISSING) {
        buffer_text(problem, T(".crossplay/team.ini 剛剛被改過，請重新打開 crossplay。",
                               ".crossplay/team.ini just changed. Please reopen crossplay."));
    } else if (result != FILE_OK) {
        save_problem(problem);
    } else {
        Team empty = *before;
        empty.count = 0;
        if (team_patch(&cleared, &old, before, &empty, problem)) {
            trim_blank_lines(&cleared);
            if (team_patch(&changed, &cleared, &empty, after, problem)) {
                if (!archive_roster(folder, &old, &backup)) {
                    save_problem(problem);
                } else if (!file_replace(roster, buffer_string(&changed), changed.size)) {
                    file_remove(backup.data);
                    save_problem(problem);
                } else {
                    setup_agree(folder, after);
                    if (copy != NULL) {
                        buffer_text(copy, backup.data);
                    }
                    ok = true;
                }
            }
        }
    }
    buffer_free(&backup);
    buffer_free(&changed);
    buffer_free(&cleared);
    buffer_free(&old);
    free(roster);
    return ok;
}

void setup_change_back(const char *folder, const Team *before, const char *copy)
{
    if (copy == NULL || *copy == '\0') {
        return;
    }
    char *roster = data_path(folder, "/team.ini");
    Buffer old = {0};
    if (!linked(folder, roster) && !file_is_link(copy) && file_read(copy, &old) == FILE_OK
        && file_replace(roster, buffer_string(&old), old.size)) {
        file_remove(copy);
        setup_agree(folder, before);
    }
    buffer_free(&old);
    free(roster);
}

bool setup_begin(const char *folder, const Team *team, Buffer *problem)
{
    if (team->me == NULL || team->count == 0 || team->count > MAX_MEMBERS) {
        buffer_text(problem, T("請先填好你的名字和角色。", "Please enter your name and team first."));
        return false;
    }
    char *roster = data_path(folder, "/team.ini");
    Buffer old = {0};
    Buffer changed = {0};
    FileResult result = linked(folder, roster) ? FILE_ERROR : file_read(roster, &old);
    bool ok = false;
    if (result == FILE_MISSING) {
        team_template(&old, team->me);
    }
    Team empty = {0};
    if (result == FILE_ERROR) {
        save_problem(problem);
    } else if (team_parse(&empty, buffer_string(&old), problem)) {
        if (empty.count != 0) {
            buffer_text(problem, T(".crossplay/team.ini 已經有角色了，請重新打開 crossplay。",
                                   ".crossplay/team.ini already has characters. Please reopen "
                                   "crossplay."));
        } else if (result == FILE_OK && (strcmp(empty.me, team->me) != 0
                   || empty.max_turns != team->max_turns
                   || empty.timeout_minutes != team->timeout_minutes)) {
            buffer_text(problem, T(".crossplay/team.ini 剛剛被改過，請重新打開 crossplay。",
                                   ".crossplay/team.ini just changed. Please reopen crossplay."));
        } else if (team_patch(&changed, &old, &empty, team, problem)) {
            ok = result == FILE_MISSING ? write_new(folder, roster, &changed)
                : file_replace(roster, changed.data, changed.size);
            if (ok) {
                setup_agree(folder, team);
                remember_name(team->me);
            } else {
                save_problem(problem);
            }
        }
    }
    team_free(&empty);
    buffer_free(&old);
    buffer_free(&changed);
    free(roster);
    return ok;
}
