// Entscheidungslogik des C6-Waechters: Erkennung, Neustart nur im
// Stillstand, Neustart-Grenze, Ende einer Ausfallserie.
#include <assert.h>
#include <stdio.h>
#include "c6_waechter.h"

#define S(x) ((int64_t)(x) * 1000)

static c6_waechter_t w;

// Laesst die Zeit laufen und beantwortet jede Probe mit `ok`, bis eine
// andere Aktion als Probe/Nichts verlangt wird. Liefert diese Aktion.
static c6w_aktion_t laufen(int64_t *t, int64_t bis, bool ok, bool steht) {
    for (; *t <= bis; *t += 1000) {
        const c6w_aktion_t a = c6w_entscheiden(&w, *t, steht);
        if (a == C6W_PROBE) { c6w_probe_ergebnis(&w, *t + 5000, ok); continue; }
        if (a != C6W_NICHTS) return a;
    }
    return C6W_NICHTS;
}

static void gesund_mit_heartbeat(void) {
    c6w_init(&w, 0, 0);
    for (int64_t t = 0; t < S(600); t += S(10)) {
        c6w_lebenszeichen(&w, t, true);
        assert(c6w_entscheiden(&w, t + 1, true) == C6W_NICHTS);
    }
    assert(w.heartbeat_gesehen && w.ausloeser == C6W_GRUND_KEINER);
}

static void stiller_c6_im_stillstand(void) {
    int64_t t = 0;
    c6w_init(&w, 0, 0);
    c6w_lebenszeichen(&w, 0, true);
    // 30 s Stille, dann drei Proben im 10-s-Takt (je bis 5 s): kein Fehlalarm
    // vor der dritten gescheiterten Probe.
    assert(laufen(&t, S(29), false, true) == C6W_NICHTS);
    assert(laufen(&t, S(120), false, true) == C6W_P4_NEUSTART);
    assert(w.ausloeser == C6W_GRUND_STILLE);
    assert(t >= S(50) && t <= S(70));
}

static void heizung_laeuft_kein_neustart(void) {
    int64_t t = 0;
    c6w_init(&w, 0, 0);
    c6w_lebenszeichen(&w, 0, true);
    assert(laufen(&t, S(3600), false, false) == C6W_NICHTS);
    assert(w.ausloeser == C6W_GRUND_STILLE);
    // Sobald sie steht, sofort.
    assert(c6w_entscheiden(&w, t, true) == C6W_P4_NEUSTART);
}

static void ein_heartbeat_verhindert_den_alarm(void) {
    int64_t t = 0;
    c6w_init(&w, 0, 0);
    c6w_lebenszeichen(&w, 0, true);
    assert(laufen(&t, S(45), false, true) == C6W_NICHTS);   // zwei Probefehler
    c6w_lebenszeichen(&w, t, true);
    assert(!w.probe_fehler);
    assert(laufen(&t, t + S(25), false, true) == C6W_NICHTS);
}

static void stiller_neustart_des_c6_wird_erkannt(void) {
    // Slave 2.3.0: kein ESPInit. Der C6 antwortet nach seinem Neustart auf
    // RPCs, hat aber den Heartbeat vergessen.
    int64_t t = 0;
    c6w_init(&w, 0, 0);
    c6w_lebenszeichen(&w, 0, true);
    assert(laufen(&t, S(60), true, true) == C6W_P4_NEUSTART);
    assert(w.ausloeser == C6W_GRUND_C6_NEUSTART);
}

static void ohne_heartbeat_reicht_eine_antwort(void) {
    // Heartbeat nie gesehen (Einrichtung gescheitert): Proben genuegen.
    int64_t t = 0;
    c6w_init(&w, 0, 0);
    assert(laufen(&t, S(3600), true, true) == C6W_NICHTS);
}

static void rpc_erfolge_verdecken_keinen_c6_neustart(void) {
    int64_t t = 0;
    c6w_init(&w, 0, 0);
    c6w_lebenszeichen(&w, 0, true);
    for (; t < S(25); t += S(5)) c6w_rpc(&w, true);   // RSSI-Abfragen
    assert(laufen(&t, S(60), true, true) == C6W_P4_NEUSTART);
    assert(w.ausloeser == C6W_GRUND_C6_NEUSTART);
}

static void haengender_sendeweg_trotz_heartbeat(void) {
    c6w_init(&w, 0, 0);
    for (int i = 0; i < C6W_RPC_FEHLER_MAX - 1; i++) {
        c6w_lebenszeichen(&w, S(i), true);
        c6w_rpc(&w, false);
    }
    c6w_rpc(&w, true);                     // Antwort dazwischen: Serie vorbei
    for (int i = 0; i < C6W_RPC_FEHLER_MAX - 1; i++) c6w_rpc(&w, false);
    assert(c6w_entscheiden(&w, S(5), true) == C6W_NICHTS);
    c6w_lebenszeichen(&w, S(6), true);
    c6w_rpc(&w, false);
    assert(c6w_entscheiden(&w, S(7), true) == C6W_P4_NEUSTART);
    assert(w.ausloeser == C6W_GRUND_STILLE);
}

static void verschobene_probe_kommt_wieder(void) {
    c6w_init(&w, 0, 0);
    assert(c6w_entscheiden(&w, S(30), false) == C6W_PROBE);
    assert(c6w_entscheiden(&w, S(31), false) == C6W_NICHTS);   // laeuft noch
    c6w_probe_verschoben(&w, S(31));
    assert(c6w_entscheiden(&w, S(40), false) == C6W_NICHTS);
    assert(c6w_entscheiden(&w, S(41), false) == C6W_PROBE);
    assert(!w.probe_fehler);
}

static void transportfehler_ueberschreibt_heimnetz(void) {
    c6w_init(&w, 0, 0);
    for (int i = 0; i < C6W_STA_EINGRIFFE_MAX; i++) c6w_sta_eingriff(&w);
    assert(w.ausloeser == C6W_GRUND_HEIMNETZ);
    c6w_transportfehler(&w);
    assert(w.ausloeser == C6W_GRUND_TRANSPORT);
    c6w_sta_gesund(&w);                    // klaert keinen Transportfehler
    c6w_lebenszeichen(&w, 5, true);        // auch kein Heartbeat
    assert(w.ausloeser == C6W_GRUND_TRANSPORT);
}

static void heimnetz_klaert_sich_selbst(void) {
    c6w_init(&w, 0, 0);
    for (int i = 0; i < C6W_STA_EINGRIFFE_MAX - 1; i++) c6w_sta_eingriff(&w);
    c6w_sta_gesund(&w);                    // Router antwortet zwischendurch
    for (int i = 0; i < C6W_STA_EINGRIFFE_MAX - 1; i++) c6w_sta_eingriff(&w);
    assert(c6w_entscheiden(&w, 1, true) == C6W_NICHTS);
    c6w_sta_eingriff(&w);
    assert(w.ausloeser == C6W_GRUND_HEIMNETZ);
    c6w_sta_gesund(&w);                    // vor dem Stillstand erholt
    assert(c6w_entscheiden(&w, 2, true) == C6W_NICHTS);
}

static void neustarts_sind_begrenzt(void) {
    c6w_init(&w, 0, C6W_P4_NEUSTARTS_MAX);
    assert(!c6w_aufgegeben(&w));
    c6w_transportfehler(&w);
    assert(c6w_entscheiden(&w, 1, true) == C6W_NICHTS);
    assert(c6w_aufgegeben(&w));
}

static void gesunde_phase_beendet_die_serie(void) {
    c6w_init(&w, 0, 2);
    c6w_lebenszeichen(&w, 0, true);
    // Ein Watchdog-Eingriff unterbricht die gesunde Phase.
    c6w_sta_eingriff(&w);
    c6w_entscheiden(&w, C6W_GESUND_MS, true);
    assert(w.p4_neustarts == 2);
    c6w_lebenszeichen(&w, S(10), true);
    c6w_entscheiden(&w, S(10) + C6W_GESUND_MS - 1, true);
    assert(w.p4_neustarts == 2);
    c6w_entscheiden(&w, S(10) + C6W_GESUND_MS, true);
    assert(w.p4_neustarts == 0);
}

int main(void) {
    gesund_mit_heartbeat();
    stiller_c6_im_stillstand();
    heizung_laeuft_kein_neustart();
    ein_heartbeat_verhindert_den_alarm();
    stiller_neustart_des_c6_wird_erkannt();
    ohne_heartbeat_reicht_eine_antwort();
    rpc_erfolge_verdecken_keinen_c6_neustart();
    haengender_sendeweg_trotz_heartbeat();
    verschobene_probe_kommt_wieder();
    transportfehler_ueberschreibt_heimnetz();
    heimnetz_klaert_sich_selbst();
    neustarts_sind_begrenzt();
    gesunde_phase_beendet_die_serie();
    puts("OK: C6-Waechter (Stille, stiller C6-Neustart, Transport, Sendeweg, "
         "Heimnetz, Neustart nur im Stillstand, Grenze, Serienende)");
    return 0;
}
