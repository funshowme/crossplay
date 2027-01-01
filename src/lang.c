#include "lang.h"
#include "process.h"
#include "text.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif

bool lang_english;

static bool is_language(const char *word, const char *language)
{
    size_t length = strlen(language);
    return strlen(word) >= length && text_same(word, language, length)
        && (word[length] == '\0' || strchr("_-.@", word[length]) != NULL);
}

bool lang_set(const char *word)
{
    bool english = is_language(word, "en");
    if (!english && !is_language(word, "zh")) {
        return false;
    }
    lang_english = english;
    return true;
}

#ifdef _WIN32
static void use_system(void)
{
    lang_english = PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_CHINESE;
}
#else
static void use_system(void)
{
    static const char *const names[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    lang_english = false;
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
        char *word = process_getenv(names[i]);
        /* "C" does not name a language. Many small systems have nothing else. */
        bool known = word != NULL && !is_language(word, "C") && !is_language(word, "POSIX");
        if (known) {
            lang_english = !is_language(word, "zh");
        }
        free(word);
        if (known) {
            return;
        }
    }
}
#endif

void lang_detect(void)
{
    char *word = process_getenv("CROSSPLAY_LANG");
    if (word == NULL || !lang_set(word)) {
        use_system();
    }
    free(word);
}
