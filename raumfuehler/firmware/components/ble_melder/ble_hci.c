// HCI-Bausteine fuer den reinen Sender — siehe ble_hci.h.
#include "ble_hci.h"

#include <string.h>

static size_t kopf(uint8_t *b, uint16_t opcode, uint8_t plen) {
    b[0] = 0x01;
    b[1] = (uint8_t)opcode;
    b[2] = (uint8_t)(opcode >> 8);
    b[3] = plen;
    return 4;
}

size_t hci_reset(uint8_t *b)        { return kopf(b, HCI_OP_RESET, 0); }
size_t hci_bdaddr_lesen(uint8_t *b) { return kopf(b, HCI_OP_BDADDR_LESEN, 0); }

size_t hci_adv_parameter(uint8_t *b, uint16_t intervall) {
    size_t n = kopf(b, HCI_OP_ADV_PARAMETER, 15);
    b[n++] = (uint8_t)intervall;          // Intervall min
    b[n++] = (uint8_t)(intervall >> 8);
    b[n++] = (uint8_t)intervall;          // Intervall max
    b[n++] = (uint8_t)(intervall >> 8);
    b[n++] = HCI_ADV_NICHT_VERBINDBAR;
    b[n++] = 0x00;                        // eigene Adresse: oeffentlich
    b[n++] = 0x00;                        // Gegenstelle (unbenutzt)
    memset(b + n, 0, 6);                  // Gegenstellenadresse (unbenutzt)
    n += 6;
    b[n++] = 0x07;                        // Kanaele 37, 38, 39
    b[n++] = 0x00;                        // kein Filter
    return n;
}

size_t hci_adv_daten(uint8_t *b, const uint8_t *daten, uint8_t len) {
    if (len > 31) return 0;
    size_t n = kopf(b, HCI_OP_ADV_DATEN, 32);
    b[n++] = len;
    memset(b + n, 0, 31);
    if (len) memcpy(b + n, daten, len);
    return n + 31;
}

size_t hci_adv_ein(uint8_t *b, bool ein) {
    size_t n = kopf(b, HCI_OP_ADV_EIN, 1);
    b[n++] = ein ? 1 : 0;
    return n;
}

bool hci_befehl_fertig(const uint8_t *e, size_t len, uint16_t *opcode,
                       uint8_t *status, const uint8_t **rueckgabe, size_t *rueck_len) {
    // 0x04 Ereignis, 0x0E Command Complete, Laenge, Anzahl, Opcode(2), Status
    if (!e || len < 7 || e[0] != 0x04 || e[1] != 0x0E) return false;
    const size_t plen = e[2];
    if (plen < 4 || 3 + plen > len) return false;
    *opcode = (uint16_t)(e[4] | (e[5] << 8));
    *status = e[6];
    *rueckgabe = e + 7;
    *rueck_len = plen - 4;
    return true;
}
