#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { LANG_DE = 0, LANG_EN = 1 } language_t;
typedef struct { const char *de; const char *en; } translation_t;

const char *language_code(language_t language);
bool language_parse(const char *code, language_t *language);
// Nur bekannte Systemtexte uebersetzen; Fuehlernamen bleiben Nutzerdaten.
const translation_t *language_find(const char *de);
const char *language_text(language_t language, const char *de);
size_t language_text_count(void);
