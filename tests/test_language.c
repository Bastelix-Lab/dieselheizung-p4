#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "language.h"
#include "bluewire.h"
int main(void) {
 language_t lang=LANG_DE;
 assert(language_parse("en",&lang)&&lang==LANG_EN);
 assert(language_parse("de",&lang)&&lang==LANG_DE);
 for(size_t i=0;i<5;i++)assert(!language_parse((const char*[]){"EN","en ","fr","",NULL}[i],&lang));
 assert(!language_parse("en",NULL));
 assert(!strcmp(language_text(LANG_DE,"Einstellungen"),"Einstellungen"));
 assert(!strcmp(language_text(LANG_EN,"Einstellungen"),"Settings"));
 const char *custom="Meine Küche";assert(language_text(LANG_EN,custom)==custom);
 for(int i=0;i<9;i++)assert(language_find(bluewire_runstate_name(i)));
 for(int i=2;i<11;i++)assert(language_find(bluewire_fehler_text(i)));
 assert(language_find(bluewire_fehler_text(255)));
 assert(!strcmp(language_text(LANG_EN,"Mi"),"Wed"));
 printf("OK: %zu Flash-Systemtexte, Spracheingaben, alle Heizungszustaende und Fehler, unbekannte Namen\n",language_text_count());
}
