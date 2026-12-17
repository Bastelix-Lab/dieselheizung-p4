#include "betriebslogik.h"
#include "bluewire.h"

#define START_HALTEZEIT_US (20LL * 1000000)
#define PRIMING_MAX_US     (30LL * 1000000)

static bool stillstand(betriebsstand_t s) {
    return s.bus_ok && s.run_state == BLUEWIRE_RS_OFF && !s.an;
}

bool betrieb_start_moeglich(const betriebslogik_t *b, betriebsstand_t s) {
    return stillstand(s) && !s.tank_gesperrt && !b->wartung && !b->priming && b->befehl == BETRIEB_RUHE;
}

bool betrieb_starten(betriebslogik_t *b, betriebsstand_t s) {
    if (!betrieb_start_moeglich(b, s)) return false;
    b->befehl = BETRIEB_START;
    b->start_bis_us = s.jetzt_us + START_HALTEZEIT_US;
    return true;
}

void betrieb_stoppen(betriebslogik_t *b) {
    b->priming = false;
    b->priming_abgelaufen = false;
    // Ein Stop darf bei einem ausgefallenen Rueckkanal nicht nach 20 s verschwinden.
    b->befehl = BETRIEB_STOP;
}

bool betrieb_priming(betriebslogik_t *b, betriebsstand_t s, bool an) {
    if (!an) { b->priming = false; b->priming_abgelaufen = false; return true; }
    if (!stillstand(s) || s.tank_gesperrt || b->wartung || b->befehl != BETRIEB_RUHE || b->priming_abgelaufen) return false;
    // Wiederholte Requests halten dieselbe Sitzung; sie verlaengern die Frist nicht.
    if (!b->priming) {
        b->priming = true;
        b->priming_bis_us = s.jetzt_us + PRIMING_MAX_US;
    }
    return true;
}

bool betrieb_wartung_beginnen(betriebslogik_t *b, betriebsstand_t s) {
    if (!stillstand(s) || b->wartung || b->priming || b->befehl != BETRIEB_RUHE)
        return false;
    b->wartung = true;
    return true;
}

void betrieb_wartung_beenden(betriebslogik_t *b) { b->wartung = false; }

uint8_t betrieb_kommando(betriebslogik_t *b, betriebsstand_t s) {
    if (b->priming && s.jetzt_us >= b->priming_bis_us) b->priming_abgelaufen = true;
    if (b->priming && (!stillstand(s) || s.tank_gesperrt || b->wartung ||
        b->befehl != BETRIEB_RUHE || s.jetzt_us >= b->priming_bis_us))
        b->priming = false;
    if (b->befehl == BETRIEB_START) {
        if (b->wartung || (s.tank_gesperrt && stillstand(s)) || s.jetzt_us >= b->start_bis_us ||
            (s.bus_ok && !stillstand(s))) {
            b->befehl = BETRIEB_RUHE;
        } else if (s.bus_ok) {
            return BLUEWIRE_CMD_START;
        }
    }
    if (b->befehl == BETRIEB_STOP) {
        if (s.bus_ok && ((s.run_state == BLUEWIRE_RS_OFF && !s.an) ||
                         (s.run_state >= BLUEWIRE_RS_STOPACK &&
                          s.run_state <= BLUEWIRE_RS_COOLDOWN)))
            b->befehl = BETRIEB_RUHE;
        else
            return BLUEWIRE_CMD_STOP;
    }
    return BLUEWIRE_CMD_IDLE;
}
