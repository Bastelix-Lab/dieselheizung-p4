#include "zeitplan_logik.h"
#include <string.h>

typedef struct { time_t ein, aus; int slot; } intervall_t;
#define MAX_INTERVALLE (ZEITPLAN_SLOTS * 9)

static time_t schaltzeit(struct tm tag, int versatz, int stunde, int minute) {
    tag.tm_mday += versatz;
    tag.tm_hour = stunde;
    tag.tm_min = minute;
    tag.tm_sec = 0;
    tag.tm_isdst = -1;   // Ortszeit inklusive Sommerzeit, keine festen 86400-s-Tage
    return mktime(&tag);
}

static time_t zusammenhaengend_bis(const intervall_t *liste, size_t n, time_t ende) {
    bool weiter;
    do {
        weiter = false;
        for (size_t i = 0; i < n; i++)
            if (liste[i].ein <= ende && liste[i].aus > ende) {
                ende = liste[i].aus;
                weiter = true;
            }
    } while (weiter);
    return ende;
}

void zeitplan_berechnen(const zeitplan_t plan[ZEITPLAN_SLOTS], time_t jetzt,
                        zeitplan_lage_t *lage) {
    *lage = (zeitplan_lage_t){ .start_slot = -1 };
    struct tm heute;
    localtime_r(&jetzt, &heute);
    intervall_t liste[MAX_INTERVALLE];
    size_t n = 0;
    // Gestern fuer Nachtplaene, naechste Woche fuer denselben Wochentag.
    for (int d = -1; d <= 7; d++) {
        const int wday = (heute.tm_wday + d + 7) % 7;
        for (int i = 0; i < ZEITPLAN_SLOTS; i++) {
            const zeitplan_t *z = &plan[i];
            if (!z->aktiv || !(z->tage & ZEITPLAN_TAG(wday))) continue;
            const int ein = z->ein_std * 60 + z->ein_min;
            const int aus = z->aus_std * 60 + z->aus_min;
            liste[n++] = (intervall_t){
                schaltzeit(heute, d, z->ein_std, z->ein_min),
                schaltzeit(heute, d + (aus <= ein), z->aus_std, z->aus_min), i };
        }
    }
    for (size_t i = 0; i < n; i++) {
        const intervall_t z = liste[i];
        if (z.ein <= jetzt && jetzt < z.aus) {
            lage->aktiv = true;
            if (z.aus > lage->aktiv_bis) lage->aktiv_bis = z.aus;
        }
        if (z.ein <= jetzt && jetzt - z.ein < 60 &&
            (lage->start_slot < 0 || z.ein >= lage->start_zeit)) {
            lage->start_slot = z.slot;
            lage->start_zeit = z.ein;
        }
    }
    if (lage->aktiv)
        lage->aktiv_bis = zusammenhaengend_bis(liste, n, lage->aktiv_bis);
    // Ein Ende mitten in einer anderen Heizphase ist kein Ausschaltpunkt.
    for (size_t i = 0; i < n; i++) {
        const time_t punkte[2] = { liste[i].ein,
            zusammenhaengend_bis(liste, n, liste[i].aus) };
        for (int k = 0; k < 2; k++)
            if (punkte[k] > jetzt && (!lage->naechster || punkte[k] < lage->naechster)) {
                lage->naechster = punkte[k];
                lage->naechster_ein = (k == 0);
            }
    }
}
