#include "prompt.h"
#include "lang.h"

#include <string.h>

enum {
    HISTORY_BYTES = 24 * 1024,
    SMALL_HISTORY_BYTES = 6 * 1024,     /* small models at home forget the start of long texts */
    SHOWN_COMMANDS = 5
};

const char *prompt_silent(void)
{
    return T("你剛剛沒有留下任何文字，所以聊天室裡沒有人知道結果。請直接用一到三句話告訴大家你做了什麼、"
             "結果如何，或是卡在哪裡。先不要再做別的事。需要隊友接手時才寫 @名字。",
             "You did not leave any words, so nobody in the chat room knows what happened. Please "
             "tell everybody in one to three sentences what you did and how it went, or what is in "
             "your way. Do not do anything else first. Write @name only if a teammate has to take "
             "over.");
}

const char *prompt_check(void)
{
    return T("這是連線測試。請只回覆 OK 兩個字母，不要使用任何工具，也不要說別的。",
             "This is a connection test. Answer with the two letters OK only. Do not use any tools "
             "and do not say anything else.");
}

static const char rules_chinese[] =
    "# 聊天規則\n"
    "1. 你的回覆會原封不動貼到聊天室，所以只寫你要說的話。開頭不要寫自己的名字，也不要替別人發言。\n"
    "2. 用角色的口吻，像在群組裡聊天一樣說話，通常一到五句就好。程式碼寫進檔案，不要整段貼出來。\n"
    "3. 需要某位隊友接著做事或回答時，寫 @名字，並說清楚要對方做什麼。被 @ 到的人才會接著說話，"
    "所以只找真正需要的人，盡量一次找一位。\n"
    "4. 只是提到、感謝或同意某位隊友時，直接寫名字，不要加 @，否則對方會被叫起來白白多說一次。\n"
    "5. 事情做完了，或需要真人決定時，直接說出結論或問題，不要 @ 任何隊友。對話會停下來等真人回答。\n"
    "6. 你可以有自己的看法。覺得隊友說得不對，就說出理由。\n"
    "7. 只說真的做過的事。沒有測試就說沒有測試，不確定就說不確定。\n"
    "8. 除非真人要求，不要刪除檔案，不要 git commit 或 push，也不要動 .crossplay 資料夾。\n"
    "9. 使用真人說話的語言。中文一律用繁體中文（台灣用語）。\n"
    "10. 你的個人設定檔（例如 CLAUDE.md、AGENTS.md）如果規定每次開頭怎麼稱呼使用者，"
    "那是一對一聊天用的，在這個聊天室不必照做。\n";

static const char rules_english[] =
    "# Rules of the chat\n"
    "1. Your reply is posted in the chat room exactly as you write it, so write only what you want "
    "to say. Do not put your own name in front, and do not speak for others.\n"
    "2. Talk the way your character would in a group chat. One to five sentences are usually "
    "enough. Put code into files instead of pasting all of it.\n"
    "3. When a teammate has to do or answer something next, write @name and say clearly what you "
    "need. Only somebody with an @ speaks next, so call only who is really needed, if possible one "
    "at a time.\n"
    "4. When you only mention, thank or agree with a teammate, write the name without @. Otherwise "
    "they are called and speak once more for nothing.\n"
    "5. When the work is done, or the human has to decide, say the result or the question and do "
    "not @ any teammate. The chat then waits for the human.\n"
    "6. You may have your own opinion. When you think that a teammate is wrong, say why.\n"
    "7. Only say what you really did. If you did not test it, say so. If you are not sure, say "
    "so.\n"
    "8. Unless the human asks for it, do not delete files, do not git commit or push, and do not "
    "touch the .crossplay folder.\n"
    "9. Use the language that the human speaks. When you write Chinese, always use Traditional "
    "Chinese as in Taiwan.\n"
    "10. Your personal settings (such as CLAUDE.md or AGENTS.md) may say how to address the user at "
    "the start of every answer. That is meant for talking to you alone. You do not need to do it in "
    "this chat room.\n";

void prompt_message(Buffer *out, const Message *message)
{
    if (message->name == NULL) {
        buffer_format(out, T("（聊天室通知：%s）\n", "(Notice: %s)\n"), message->text);
    } else {
        buffer_format(out, "[%s] %s\n", message->name, message->text);
    }
    if (message->changed.count != 0) {
        buffer_text(out, T("（改了檔案：", "(Changed files: "));
        for (size_t i = 0; i < message->changed.count; i++) {
            buffer_format(out, "%s%s", i == 0 ? "" : T("、", ", "), message->changed.items[i]);
        }
        buffer_text(out, T("）\n", ")\n"));
    }
    if (message->ran.count != 0) {
        /* The last commands are usually the ones that checked the result. */
        size_t count = message->ran.count;
        size_t first = count > SHOWN_COMMANDS ? count - SHOWN_COMMANDS : 0;
        buffer_format(out, count == 1 ? T("（執行了 %u 個指令%s", "(Ran %u command%s")
                      : T("（執行了 %u 個指令%s", "(Ran %u commands%s"), (unsigned)count,
                      first == 0 ? T("：", ": ") : T("，最後幾個是：", ", the last ones: "));
        for (size_t i = first; i < count; i++) {
            buffer_format(out, "%s%s", i == first ? "" : T("；", "; "), message->ran.items[i]);
        }
        buffer_text(out, T("）\n", ")\n"));
    }
}

/* An AI already knows its own answers. What a backup AI said for the same character is new. */
static bool said_by(const Message *message, const char *name, const Ai *ai)
{
    return ai != NULL && message->ai != NULL && strcmp(message->ai, ai->id) == 0
        && message->name != NULL && strcmp(message->name, name) == 0;
}

/* Adds the newest messages that fit, but always the last one. */
static void add_history(Buffer *out, const Chat *chat, size_t from, const char *name, const Ai *ai,
                        size_t most, bool has_files)
{
    Buffer text = {0};
    size_t first = chat->count;
    size_t size = 0;
    while (first > from) {
        if (said_by(&chat->messages[first - 1], name, ai)) {
            first--;
            continue;
        }
        buffer_clear(&text);
        prompt_message(&text, &chat->messages[first - 1]);
        if (size != 0 && size + text.size > most) {
            break;
        }
        size += text.size;
        first--;
    }
    buffer_free(&text);
    if (first > from) {
        buffer_text(out, has_files
                    ? T("（更早的對話省略了，需要時可以讀 .crossplay/chat.jsonl）\n\n",
                        "(Earlier messages were left out. Read .crossplay/chat.jsonl if you need "
                        "them.)\n\n")
                    : T("（更早的對話省略了）\n\n", "(Earlier messages were left out.)\n\n"));
    }
    for (size_t i = first; i < chat->count; i++) {
        if (!said_by(&chat->messages[i], name, ai)) {
            prompt_message(out, &chat->messages[i]);
            buffer_text(out, "\n");
        }
    }
}

static void add_teammates(Buffer *out, const Team *team, size_t self, const char *before,
                          const char *between)
{
    bool first = true;
    for (size_t i = 0; i < team->count; i++) {
        const Member *member = &team->members[i];
        if (i != self) {
            buffer_format(out, T("%s@%s（%s，%s）", "%s@%s (%s, %s)"), first ? before : between,
                          member->name, member->role, team_can(member));
            first = false;
        }
    }
}

static void add_character(Buffer *out, const Team *team, size_t index)
{
    const Member *member = &team->members[index];
    buffer_format(out, T("名字：%s\n職務：%s\n", "Name: %s\nJob: %s\n"), member->name, member->role);
    if (member->persona != NULL && *member->persona != '\0') {
        buffer_format(out, T("個性：%s\n", "Personality: %s\n"), member->persona);
    }
    buffer_format(out, T("權限：你%s。", "Permissions: you %s."), team_can(member));
    if (member->can == CAN_READ) {
        bool helper = false;
        for (size_t i = 0; i < team->count; i++) {
            helper |= team->members[i].can != CAN_READ;
        }
        if (helper) {
            buffer_text(out, T("需要動手做時，請有權限的隊友幫忙。",
                               " When something has to be done, ask a teammate who may do it."));
        } else {
            buffer_format(out, T("現在沒有人可以動手改檔案，需要時請告訴%s。",
                                 " Nobody may change files now. If that is needed, tell %s."),
                          team->me);
        }
    } else if (member->can == CAN_RUN) {
        buffer_text(out, T("有指令被你的工具擋下時，先把其他做得到的事做完，再說哪個指令沒有執行。",
                           " When your tool refuses a command, first finish everything else that "
                           "you can do, and then say which command did not run."));
    }
    buffer_text(out, "\n");
}

void prompt_first(Buffer *out, const Team *team, size_t index, const Chat *chat)
{
    const Member *member = &team->members[index];
    bool has_files = member->ai->program != NULL;
    buffer_text(out,
        T("這裡是終端機裡的一間聊天室。一位真人和幾個 AI 角色在同一個專案資料夾裡一起工作、互相聊天，"
          "每個角色各自有獨立的對話和記憶。你扮演其中一個角色，請全程用這個角色的身分說話。\n\n"
          "# 你的角色\n",
          "This is a chat room in a terminal. One human and some AI characters work and talk "
          "together in the same project folder. Each character has its own conversation and "
          "memory. You play one of them, so please always speak as this character.\n\n"
          "# Your character\n"));
    add_character(out, team, index);
    buffer_format(out, T("\n# 聊天室裡的其他人\n%s：真人，是這個專案的主人，事情由%s決定",
                         "\n# The others in the chat room\n%s: the human, who owns this project. "
                         "%s decides"), team->me, team->me);
    add_teammates(out, team, index, "\n", "\n");
    buffer_format(out, T("\n\n%s\n# 到目前為止的對話\n", "\n\n%s\n# The conversation so far\n"),
                  T(rules_chinese, rules_english));
    add_history(out, chat, 0, member->name, NULL,
                has_files ? HISTORY_BYTES : SMALL_HISTORY_BYTES, has_files);
    buffer_format(out, T("# 現在輪到你\n請以「%s」的身分接著說話。\n",
                         "# It is your turn\nPlease go on as %s.\n"), member->name);
}

void prompt_next(Buffer *out, const Team *team, size_t index, const Chat *chat, size_t seen,
                 const Ai *ai)
{
    const Member *member = &team->members[index];
    buffer_text(out, T("聊天室有新訊息：\n\n", "There are new messages in the chat room:\n\n"));
    add_history(out, chat, seen, member->name, ai, HISTORY_BYTES, true);
    buffer_text(out, T("# 現在輪到你\n", "# It is your turn\n"));
    add_character(out, team, index);
    add_teammates(out, team, index, T("可以找的隊友：", "Teammates you can call: "), T("、", ", "));
    buffer_text(out, team->count > 1 ? T("。\n", ".\n") : "");
    buffer_text(out, T("照原本的聊天規則回覆：只寫你要說的話，保持簡短和角色的口吻。"
                       "真的需要隊友接手才寫 @名字；做完了或要真人決定，就不要 @ 隊友。\n",
                       "Follow the same rules as before: write only what you want to say, short and "
                       "in the voice of your character. Write @name only if a teammate really has to "
                       "take over. When the work is done or the human has to decide, do not @ a "
                       "teammate.\n"));
}
