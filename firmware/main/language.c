#include "language.h"
#include <string.h>

// const-Tabellen und Texte bleiben im Flash. Keine JSON-Woerterbuecher,
// keine Laufzeitkopien und kein neuer Textpuffer auf einem Task-Stack.
static const translation_t s_texts[] = {
#define X(de, en) { de, en },
#include "language_texts.def"
#undef X
};
size_t language_text_count(void) { return sizeof(s_texts) / sizeof(s_texts[0]); }
const char *language_code(language_t language) { return language == LANG_EN ? "en" : "de"; }
bool language_parse(const char *code, language_t *language) {
    if (!code || !language) return false;
    if (!strcmp(code, "de")) *language = LANG_DE;
    else if (!strcmp(code, "en")) *language = LANG_EN;
    else return false;
    return true;
}
const translation_t *language_find(const char *de) {
    if (!de) return NULL;
    size_t lo = 0, hi = language_text_count();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int cmp = strcmp(de, s_texts[mid].de);
        if (!cmp) return &s_texts[mid];
        if (cmp < 0) hi = mid; else lo = mid + 1;
    }
    return NULL;
}
const char *language_text(language_t language, const char *de) {
    const translation_t *text = language == LANG_EN ? language_find(de) : NULL;
    return text ? text->en : de;
}
