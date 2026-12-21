// Hardwareersatz fuer die Funksimulation (nrf52_bsim). Nie auf einem Geraet.
// Statt eines Panels gibt er jedes neue Bild als Hexzeile aus
// (250 Spalten zu 16 Byte, 1 = weiss).
#include "hardware.h"

#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

static int s_messungen;

int hw_start(void) { return 0; }

int hw_messen(int16_t *temp_cC, uint16_t *feuchte_cP) {
    *temp_cC = (int16_t)(1840 + 25 * (s_messungen++ % 8));
    *feuchte_cP = 5500;
    return 0;
}

bool hw_akku(uint16_t *mV) { *mV = 3920; return true; }

int hw_zeigen(const zeichenflaeche_t *bild) {
    static zeichenflaeche_t alt;
    if (memcmp(&alt, bild, sizeof(alt)) != 0) {
        alt = *bild;
        k_msleep(700);                  // Dauer eines Teilaufbaus
        printk("SIM Bild ");
        for (size_t i = 0; i < sizeof(bild->punkte); i++) printk("%02x", bild->punkte[i]);
        printk("\n");
    }
    return 0;
}

void hw_lebt(void) {}
