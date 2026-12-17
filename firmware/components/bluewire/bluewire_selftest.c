// Selbsttest des Protokoll-Kerns — laeuft beim Boot und beweist auf echter
// Hardware, dass CRC, Frame-Bau und Dekodierung stimmen (unabhaengig von
// Heizung, Display, UART und WLAN).
#include "bluewire.h"
#include "esp_log.h"

static const char *TAG = "bluewire-test";

static int g_pass, g_fail;

static void check(bool cond, const char *what) {
    if (cond) { g_pass++; ESP_LOGI(TAG, "  OK   %s", what); }
    else      { g_fail++; ESP_LOGE(TAG, "  FAIL %s", what); }
}

// Echte Frames eines Original-Bedienteils, abgedruckt in Ray Jones'
// Protokolldokument (Abschnitt "CRC-16 DECODING", Rotary Controller an einer
// 5-kW-Heizung) — MIT den originalen CRC-Bytes. Nur damit laesst sich die
// eigene CRC-Rechnung wirklich pruefen: setzt man das CRC selbst und
// vergleicht danach, bestaetigt der Test nur sich selbst.
typedef struct { const char *name; uint8_t f[BLUEWIRE_FRAME_LEN]; } referenz_t;

static const referenz_t REFERENZ[] = {
  { "Power On", { 0x78,0x16,0x00,0x16,0x23,0x10,0x37,0x06,0x90,0x11,0x94,0xF0,
                  0x01,0x32,0x08,0x23,0x05,0x00,0x01,0x2C,0x0D,0xAC,0xDC,0xED } },
  { "10 secs",  { 0x78,0x16,0x00,0x17,0x23,0x10,0x37,0x06,0x90,0x11,0x94,0xF0,
                  0x01,0x32,0x08,0x23,0x05,0x00,0x01,0x2C,0x0D,0xAC,0x20,0xD0 } },
  { "Stop",     { 0x78,0x16,0x05,0x17,0x23,0x10,0x37,0x06,0x90,0x11,0x94,0xF0,
                  0x01,0x32,0x08,0x23,0x05,0x00,0x01,0x2C,0x0D,0xAC,0x75,0x1C } },
  { "Priming",  { 0x78,0x16,0x05,0x17,0x23,0x10,0x37,0x06,0x90,0x11,0x94,0xF0,
                  0x01,0x32,0x08,0x23,0x05,0x5A,0x01,0x2C,0x0D,0xAC,0x78,0x44 } },
  { "Fest-Hz",  { 0x78,0x16,0x05,0x00,0x23,0x10,0x37,0x06,0x90,0x11,0x94,0xF0,
                  0x01,0xCD,0x08,0x23,0x05,0x00,0x01,0x2C,0x0D,0xAC,0x36,0x28 } },
};

int bluewire_selftest(void) {
    g_pass = g_fail = 0;
    ESP_LOGI(TAG, "=== Blue-Wire Protokoll-Selbsttest ===");

    // 0) CRC gegen echte Frames mit Original-Pruefsumme
    for (unsigned i = 0; i < sizeof(REFERENZ) / sizeof(REFERENZ[0]); i++)
        check(bluewire_crc_ok(REFERENZ[i].f), REFERENZ[i].name);

    // Und die Bytes muessen sich so zurueckgewinnen lassen, wie die Doku
    // sie beschreibt: 1,6/5,5 Hz, 1680/4500 rpm, 24 V, SN-1, PF-5.
    bluewire_ctrl_t ref;
    bluewire_decode_ctrl(REFERENZ[0].f, &ref);
    check(ref.min_pump_dHz == 16 && ref.max_pump_dHz == 55 &&
          ref.min_fan_rpm == 1680 && ref.max_fan_rpm == 4500,
          "Referenz-Frame: Pumpen- und Lueftergrenzen");
    check(ref.voltage_dV == 240 && ref.fan_sensor == 1 && ref.glow_power == 5 &&
          ref.mode == BLUEWIRE_MODE_THERMOSTAT,
          "Referenz-Frame: Spannung/Sensor/Gluehkerze/Betriebsart");
    check(ref.temp_min_C == 8 && ref.temp_max_C == 35 &&
          ref.unbekannt == 0x012C && ref.altitude_m == 3500,
          "Referenz-Frame: Konstanten 8/35 °C, 0x012C, Hoehe 3500");

    bluewire_ctrl_t prime;
    bluewire_decode_ctrl(REFERENZ[3].f, &prime);
    check(prime.priming, "Referenz-Frame: Priming-Flag erkannt");
    bluewire_ctrl_t fest;
    bluewire_decode_ctrl(REFERENZ[4].f, &fest);
    check(fest.mode == BLUEWIRE_MODE_FIXED_HZ && fest.ist_temp == 0 &&
          fest.soll_temp == 0x23,
          "Referenz-Frame: Fest-Hz, gemessene Temperatur auf 0, Sollwert bleibt");

    // Gegenprobe im Sendepfad: derselbe Frame muss auch so gebaut werden.
    bluewire_ctrl_t fest_bau;
    bluewire_ctrl_defaults(&fest_bau);
    fest_bau.start = BLUEWIRE_START_ROTARY;
    fest_bau.cmd   = BLUEWIRE_CMD_STOP;
    fest_bau.mode  = BLUEWIRE_MODE_FIXED_HZ;
    fest_bau.ist_temp  = 22;          // muss beim Bauen verworfen werden
    fest_bau.soll_temp = 0x23;
    fest_bau.voltage_dV = 240;
    fest_bau.unbekannt = BLUEWIRE_ID_18_19_ALT;  // Referenz ist ein Rotary
    uint8_t fest_frame[BLUEWIRE_FRAME_LEN];
    bluewire_build_ctrl(&fest_bau, fest_frame);
    bool fest_gleich = true;
    for (int i = 0; i < BLUEWIRE_FRAME_LEN; i++)
        if (fest_frame[i] != REFERENZ[4].f[i]) { fest_gleich = false; break; }
    check(fest_gleich, "Fest-Hz-Nachbau trifft den Referenz-Frame");

    // Gegenprobe: unser eigener Frame-Bau muss denselben Frame erzeugen.
    // Das prueft Byte-Reihenfolge und Belegung in einem Zug.
    bluewire_ctrl_t nachbau;
    bluewire_ctrl_defaults(&nachbau);
    nachbau.start      = BLUEWIRE_START_ROTARY;
    nachbau.cmd        = BLUEWIRE_CMD_IDLE;
    nachbau.ist_temp   = 0x16;
    nachbau.soll_temp  = 0x23;
    nachbau.voltage_dV = 240;
    nachbau.unbekannt  = BLUEWIRE_ID_18_19_ALT;  // Referenz ist ein Rotary
    uint8_t gebaut[BLUEWIRE_FRAME_LEN];
    bluewire_build_ctrl(&nachbau, gebaut);
    bool gleich = true;
    for (int i = 0; i < BLUEWIRE_FRAME_LEN; i++)
        if (gebaut[i] != REFERENZ[0].f[i]) { gleich = false; break; }
    check(gleich, "Nachbau trifft den Referenz-Frame Byte fuer Byte");

    // 1) Controller-Frame: bauen -> CRC gueltig -> zurueck dekodieren
    bluewire_ctrl_t c;
    bluewire_ctrl_defaults(&c);
    c.start = BLUEWIRE_START_LCD;
    c.cmd = BLUEWIRE_CMD_START;
    c.ist_temp = 21; c.soll_temp = 22;
    c.min_pump_dHz = 11; c.max_pump_dHz = 54;   // 1,1 .. 5,4 Hz
    c.min_fan_rpm = 1500; c.max_fan_rpm = 4300;
    uint8_t f[BLUEWIRE_FRAME_LEN];
    bluewire_build_ctrl(&c, f);
    check(bluewire_looks_like_frame(f), "gebauter Ctrl-Frame hat Startbyte+Mark");
    check(bluewire_crc_ok(f),           "gebauter Ctrl-Frame: CRC gueltig");
    check(bluewire_ctrl_pruefen(&c) == NULL, "gebauter Ctrl-Frame ist plausibel");

    // Und die Pruefung muss anschlagen, wenn ein Pflichtbyte fehlt.
    bluewire_ctrl_t kaputt = c;
    kaputt.voltage_dV = 0;
    check(bluewire_ctrl_pruefen(&kaputt) != NULL,
          "Pruefung erkennt Betriebsspannung 0");
    kaputt = c; kaputt.mode = 0;
    check(bluewire_ctrl_pruefen(&kaputt) != NULL,
          "Pruefung erkennt fehlende Betriebsart");

    bluewire_ctrl_t d;
    bluewire_decode_ctrl(f, &d);
    check(d.cmd == 0xA0 && d.ist_temp == 21 && d.soll_temp == 22,
          "Ctrl roundtrip: cmd/ist/soll");
    check(d.min_pump_dHz == 11 && d.max_pump_dHz == 54 &&
          d.min_fan_rpm == 1500 && d.max_fan_rpm == 4300,
          "Ctrl roundtrip: Pumpen-/Luefter-Limits (16-bit)");

    // 2) CRC muss auf Bit-Fehler reagieren (Resync-Robustheit)
    uint8_t bad[BLUEWIRE_FRAME_LEN];
    for (int i = 0; i < BLUEWIRE_FRAME_LEN; i++) bad[i] = f[i];
    bad[4] ^= 0x01;
    check(!bluewire_crc_ok(bad), "verfaelschter Frame: CRC schlaegt fehl");

    // 3) Antwort-Frame der Heizung: "goldenes" Beispiel von Hand,
    //    CRC setzen, validieren und alle 16-bit-Werte zurueckgewinnen.
    uint8_t r[BLUEWIRE_FRAME_LEN] = {
        0x76, 0x16,
        BLUEWIRE_RS_RUN,       // [2] RunState = Laeuft
        0x01,                  // [3] on
        0x00, 0x7B,            // [4/5]  123 -> 12,3 V
        0x0B, 0xB8,            // [6/7]  3000 rpm
        0x00, 0x7B,            // [8/9]  123 -> 12,3 V Luefter
        0x00, 0x50,            // [10/11] 80 °C Waermetauscher
        0x00, 0x00,            // [12/13] Gluehkerze V
        0x00, 0x00,            // [14/15] Gluehkerze I
        0x1E,                  // [16] Pumpe 30 -> 3,0 Hz
        0x00,                  // [17] kein Fehler
        0x00,                  // [18]
        0x1E,                  // [19] Fixmodus-Anzeige
        0x64,                  // [20]
        0x00,                  // [21]
        0x00, 0x00,            // [22/23] CRC (gleich gesetzt)
    };
    bluewire_set_crc(r);
    check(bluewire_crc_ok(r), "Antwort-Frame: CRC gueltig nach set_crc");

    bluewire_resp_t rr;
    bluewire_decode_resp(r, &rr);
    check(rr.run_state == BLUEWIRE_RS_RUN && rr.on, "Resp: RunState/On");
    check(rr.voltage_dV == 123 && rr.fan_rpm == 3000 && rr.fan_voltage_dV == 123,
          "Resp: Spannung/Luefter (16-bit BE)");
    check(rr.hx_temp_C == 80 && rr.pump_dHz == 30 && rr.error == 0,
          "Resp: Waermetauscher/Pumpe/Fehler");

    // 4) Fehlercode aus Byte 17. Der Emulator sendet dort immer 0, deshalb
    //    kann nur dieser Test die Verschiebung um 1 absichern — sie faellt
    //    sonst erst an der echten Heizung auf, und zwar als Dauer-Alarm.
    check(bluewire_fehler_code(0) == 0 && bluewire_fehler_code(1) == 0,
          "Fehler: 0 und 1 sind beide kein Fehler");
    check(bluewire_fehler_text(1)[0] == '\0',
          "Fehler: laufende Heizung meldet keinen Fehlertext");
    // Beide Beispiele stehen so in der Protokolldoku: Byte 5 zeigt E-04,
    // und E-07 ist der Verbindungsverlust, den das Original-Display bringt.
    check(bluewire_fehler_code(5) == 4, "Fehler: Byte 5 ergibt E-04");
    check(bluewire_fehler_code(8) == 7, "Fehler: Byte 8 ergibt E-07");
    check(bluewire_fehler_text(8)[0] != '\0', "Fehler: E-07 hat einen Klartext");
    check(bluewire_fehler_code(200) != 0 && bluewire_fehler_text(200)[0] != '\0',
          "Fehler: unbekannter Code wird nicht verschluckt");

    // Byte 3 folgt im Fehlerfall dem Fehlercode — dann darf die Heizung
    // nicht als eingeschaltet gelten (stehende Heizung mit E-04).
    uint8_t rf[BLUEWIRE_FRAME_LEN];
    for (int i = 0; i < BLUEWIRE_FRAME_LEN; i++) rf[i] = r[i];
    rf[2] = BLUEWIRE_RS_OFF;
    rf[3] = 0x05;
    rf[17] = 0x05;
    bluewire_set_crc(rf);
    bluewire_resp_t rs2;
    bluewire_decode_resp(rf, &rs2);
    check(!rs2.on && bluewire_fehler_code(rs2.error) == 4,
          "Resp: stehende Heizung mit Fehler gilt nicht als eingeschaltet");

    // Umgekehrt: laeuft sie mit einem gespeicherten Fehler weiter (E-07 nach
    // einem Neustart des Controllers), muss "an" trotzdem an bleiben.
    rf[2] = BLUEWIRE_RS_RUN;
    rf[3] = 0x08;
    rf[17] = 0x08;
    bluewire_set_crc(rf);
    bluewire_decode_resp(rf, &rs2);
    check(rs2.on && bluewire_fehler_code(rs2.error) == 7,
          "Resp: laufende Heizung mit E-07 gilt weiter als eingeschaltet");

    ESP_LOGI(TAG, "=== Selbsttest: %d OK, %d FAIL ===", g_pass, g_fail);
    return g_fail;
}
