#include <stddef.h>
#include "c6_waechter.h"

static void ausloesen(c6_waechter_t *w, c6w_grund_t g) {
    // Ein Transportfehler wiegt schwerer als ein totes Heimnetz.
    if (w->ausloeser == C6W_GRUND_KEINER || w->ausloeser == C6W_GRUND_HEIMNETZ)
        w->ausloeser = g;
    w->gesund_seit_ms = 0;
}

void c6w_init(c6_waechter_t *w, int64_t jetzt_ms, unsigned p4_neustarts) {
    *w = (c6_waechter_t){
        .lebenszeichen_ms = jetzt_ms,
        .probe_ab_ms = jetzt_ms,
        .p4_neustarts = p4_neustarts,
    };
}

void c6w_lebenszeichen(c6_waechter_t *w, int64_t jetzt_ms, bool heartbeat) {
    w->lebenszeichen_ms = jetzt_ms;
    w->probe_fehler = 0;
    if (heartbeat) w->heartbeat_gesehen = true;
    if (w->ausloeser == C6W_GRUND_STILLE) w->ausloeser = C6W_GRUND_KEINER;
    if (!w->gesund_seit_ms && w->ausloeser == C6W_GRUND_KEINER) w->gesund_seit_ms = jetzt_ms;
}

void c6w_probe_ergebnis(c6_waechter_t *w, int64_t jetzt_ms, bool ok) {
    w->probe_laeuft = false;
    w->probe_ab_ms = jetzt_ms + C6W_PROBE_PAUSE_MS;
    if (ok && w->heartbeat_gesehen) {
        // Der C6 antwortet, schickt aber keinen Heartbeat mehr: Den hat er
        // bei einem eigenen Neustart vergessen — und mit ihm Betriebsart,
        // Zugangsdaten und AP. Slave 2.3.0 meldet diesen Neustart nicht.
        ausloesen(w, C6W_GRUND_C6_NEUSTART);
        return;
    }
    if (ok) {
        c6w_lebenszeichen(w, jetzt_ms, false);
        return;
    }
    w->gesund_seit_ms = 0;
    if (++w->probe_fehler >= C6W_PROBE_FEHLER_MAX) {
        w->probe_fehler = 0;
        ausloesen(w, C6W_GRUND_STILLE);
    }
}

void c6w_probe_verschoben(c6_waechter_t *w, int64_t jetzt_ms) {
    w->probe_laeuft = false;
    w->probe_ab_ms = jetzt_ms + C6W_PROBE_PAUSE_MS;
}

void c6w_rpc(c6_waechter_t *w, bool transport_ok) {
    // Absichtlich KEIN Lebenszeichen: Sonst verdeckten die regelmaessigen
    // RSSI-Abfragen, dass der Heartbeat nach einem C6-Neustart ausbleibt.
    if (transport_ok) {
        w->rpc_fehler = 0;
    } else if (++w->rpc_fehler >= C6W_RPC_FEHLER_MAX) {
        w->rpc_fehler = 0;
        ausloesen(w, C6W_GRUND_STILLE);
    }
}

void c6w_transportfehler(c6_waechter_t *w) { ausloesen(w, C6W_GRUND_TRANSPORT); }
void c6w_c6_neustart(c6_waechter_t *w)     { ausloesen(w, C6W_GRUND_C6_NEUSTART); }

void c6w_sta_eingriff(c6_waechter_t *w) {
    // Ein Eingriff unterbricht auch die gesunde Phase: Ein haengender
    // WLAN-Stack im C6 soll die Neustart-Grenze nicht zuruecksetzen.
    w->gesund_seit_ms = 0;
    if (++w->sta_eingriffe >= C6W_STA_EINGRIFFE_MAX) {
        w->sta_eingriffe = 0;
        ausloesen(w, C6W_GRUND_HEIMNETZ);
    }
}

void c6w_sta_gesund(c6_waechter_t *w) {
    w->sta_eingriffe = 0;
    if (w->ausloeser == C6W_GRUND_HEIMNETZ) w->ausloeser = C6W_GRUND_KEINER;
}

bool c6w_aufgegeben(const c6_waechter_t *w) {
    return w->ausloeser != C6W_GRUND_KEINER && w->p4_neustarts >= C6W_P4_NEUSTARTS_MAX;
}

c6w_aktion_t c6w_entscheiden(c6_waechter_t *w, int64_t jetzt_ms, bool heizung_steht) {
    if (w->gesund_seit_ms && jetzt_ms - w->gesund_seit_ms >= C6W_GESUND_MS)
        w->p4_neustarts = 0;

    if (w->ausloeser == C6W_GRUND_KEINER) {
        if (!w->probe_laeuft && jetzt_ms - w->lebenszeichen_ms >= C6W_STILLE_MS &&
            jetzt_ms >= w->probe_ab_ms) {
            w->probe_laeuft = true;
            return C6W_PROBE;
        }
        return C6W_NICHTS;
    }
    if (heizung_steht && w->p4_neustarts < C6W_P4_NEUSTARTS_MAX) return C6W_P4_NEUSTART;
    return C6W_NICHTS;
}

const char *c6w_grund_text(c6w_grund_t g) {
    switch (g) {
    case C6W_GRUND_STILLE:      return "C6 antwortet nicht";
    case C6W_GRUND_TRANSPORT:   return "SDIO-Transportfehler";
    case C6W_GRUND_C6_NEUSTART: return "C6 neu gestartet";
    case C6W_GRUND_HEIMNETZ:    return "Heimnetz trotz Neuverbindung tot";
    default:                    return "-";
    }
}
