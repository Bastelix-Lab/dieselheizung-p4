// Hosttest fuer raumfuehler/firmware/components/ble_melder/ble_hci.c:
// HCI-Befehle byte-genau nach Bluetooth Core Spec (Vol 4 Part E 7.3.2,
// 7.4.6, 7.8.5, 7.8.7, 7.8.9) und Auswertung von "Command Complete".
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ble_hci.h"

static void gleich(const uint8_t *ist, size_t n, const uint8_t *soll, size_t m) {
    assert(n == m);
    assert(memcmp(ist, soll, n) == 0);
}

int main(void) {
    uint8_t b[HCI_PUFFER_MAX];

    const uint8_t reset[] = { 0x01, 0x03, 0x0C, 0x00 };
    gleich(b, hci_reset(b), reset, sizeof(reset));
    const uint8_t bdaddr[] = { 0x01, 0x09, 0x10, 0x00 };
    gleich(b, hci_bdaddr_lesen(b), bdaddr, sizeof(bdaddr));

    // LE Set Advertising Parameters: 20 ms, ADV_NONCONN_IND, public, Kanaele 37-39
    const uint8_t param[] = { 0x01, 0x06, 0x20, 0x0F, 0x20, 0x00, 0x20, 0x00, 0x03, 0x00,
                              0x00, 0, 0, 0, 0, 0, 0, 0x07, 0x00 };
    gleich(b, hci_adv_parameter(b, 0x0020), param, sizeof(param));
    assert(hci_adv_parameter(b, 0x00A0) == 19 && b[4] == 0xA0 && b[5] == 0 && b[6] == 0xA0);

    // LE Set Advertising Data: immer 32 Parameterbytes, Rest genullt
    const uint8_t daten[] = { 2, 1, 6, 3, 0x16, 0xD2, 0xFC };
    memset(b, 0xEE, sizeof(b));
    assert(hci_adv_daten(b, daten, sizeof(daten)) == 36);
    assert(b[0] == 0x01 && b[1] == 0x08 && b[2] == 0x20 && b[3] == 32 && b[4] == sizeof(daten));
    assert(memcmp(b + 5, daten, sizeof(daten)) == 0);
    for (size_t i = 5 + sizeof(daten); i < 36; i++) assert(b[i] == 0);
    uint8_t voll[31];
    memset(voll, 0x5A, sizeof(voll));
    assert(hci_adv_daten(b, voll, 31) == 36 && b[4] == 31 && b[35] == 0x5A);
    assert(hci_adv_daten(b, voll, 32) == 0);

    const uint8_t ein[] = { 0x01, 0x0A, 0x20, 0x01, 0x01 }, aus[] = { 0x01, 0x0A, 0x20, 0x01, 0x00 };
    gleich(b, hci_adv_ein(b, true), ein, sizeof(ein));
    gleich(b, hci_adv_ein(b, false), aus, sizeof(aus));
    puts("OK: HCI-Befehle byte-genau (Reset, BD_ADDR, Advertising-Parameter/-Daten/-Ein/-Aus)");

    // Command Complete auf Read BD_ADDR: Adresse niederwertiges Byte zuerst
    const uint8_t antwort[] = { 0x04, 0x0E, 0x0A, 0x01, 0x09, 0x10, 0x00,
                                0x52, 0x5D, 0x01, 0xCC, 0xBB, 0xAA };
    uint16_t op; uint8_t st; const uint8_t *r; size_t rl;
    assert(hci_befehl_fertig(antwort, sizeof(antwort), &op, &st, &r, &rl));
    assert(op == HCI_OP_BDADDR_LESEN && st == 0 && rl == 6 && r[0] == 0x52 && r[5] == 0xAA);
    const uint8_t fehler[] = { 0x04, 0x0E, 0x04, 0x01, 0x06, 0x20, 0x12 };
    assert(hci_befehl_fertig(fehler, sizeof(fehler), &op, &st, &r, &rl));
    assert(op == HCI_OP_ADV_PARAMETER && st == 0x12 && rl == 0);
    // Kein Command Complete, abgeschnitten, Laenge zu klein oder zu gross
    const uint8_t status[] = { 0x04, 0x0F, 0x04, 0x00, 0x01, 0x03, 0x0C };
    assert(!hci_befehl_fertig(status, sizeof(status), &op, &st, &r, &rl));
    for (size_t l = 0; l < sizeof(antwort); l++) assert(!hci_befehl_fertig(antwort, l, &op, &st, &r, &rl));
    const uint8_t kurz[] = { 0x04, 0x0E, 0x03, 0x01, 0x03, 0x0C, 0x00 };
    assert(!hci_befehl_fertig(kurz, sizeof(kurz), &op, &st, &r, &rl));
    const uint8_t acl[] = { 0x02, 0x0E, 0x04, 0x01, 0x03, 0x0C, 0x00 };
    assert(!hci_befehl_fertig(acl, sizeof(acl), &op, &st, &r, &rl));
    assert(!hci_befehl_fertig(NULL, 7, &op, &st, &r, &rl));
    puts("OK: Command Complete: Opcode/Status/Rueckgabe, Fehlerstatus, fremde/abgeschnittene Ereignisse verworfen");
    return 0;
}
