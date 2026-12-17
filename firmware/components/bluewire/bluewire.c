#include "bluewire.h"

// CRC-16/MODBUS — unveraendert aus dem Emulator (dort live bewiesen).
uint16_t bluewire_crc16(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1) ? (crc >> 1) ^ 0xA001 : crc >> 1;
    }
    return crc;
}

bool bluewire_crc_ok(const uint8_t frame[BLUEWIRE_FRAME_LEN]) {
    uint16_t crc = bluewire_crc16(frame, 22);
    return frame[22] == (uint8_t)(crc >> 8) && frame[23] == (uint8_t)(crc & 0xFF);
}

void bluewire_set_crc(uint8_t frame[BLUEWIRE_FRAME_LEN]) {
    uint16_t crc = bluewire_crc16(frame, 22);
    frame[22] = (uint8_t)(crc >> 8);
    frame[23] = (uint8_t)(crc & 0xFF);
}

bool bluewire_looks_like_frame(const uint8_t *buf) {
    return (buf[0] == BLUEWIRE_START_LCD || buf[0] == BLUEWIRE_START_ROTARY)
        && buf[1] == BLUEWIRE_MARK;
}

static inline uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8) | p[1]; }
static inline void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

void bluewire_ctrl_defaults(bluewire_ctrl_t *o) {
    o->start        = BLUEWIRE_START_LCD;
    o->cmd          = BLUEWIRE_CMD_IDLE;
    o->ist_temp     = 20;
    o->soll_temp    = 22;
    o->min_pump_dHz = 16;                       // 1,6 Hz — 5-kW-Referenzwerte
    o->max_pump_dHz = 55;                       // 5,5 Hz   aus der Protokolldoku
    o->min_fan_rpm  = 1680;
    o->max_fan_rpm  = 4500;
    o->voltage_dV   = 120;                      // 12,0 V
    o->fan_sensor   = 1;                        // SN-1
    o->mode         = BLUEWIRE_MODE_THERMOSTAT;
    o->temp_min_C   = BLUEWIRE_TEMP_MIN_C;
    o->temp_max_C   = BLUEWIRE_TEMP_MAX_C;
    o->glow_power   = 5;                        // PF-5
    o->priming      = false;
    o->unbekannt    = BLUEWIRE_UNKNOWN_18_19;
    o->altitude_m   = BLUEWIRE_ALTITUDE_DEFAULT;
}

void bluewire_decode_ctrl(const uint8_t f[BLUEWIRE_FRAME_LEN], bluewire_ctrl_t *o) {
    o->start        = f[0];
    o->cmd          = f[2];
    o->ist_temp     = f[3];
    o->soll_temp    = f[4];
    o->min_pump_dHz = f[5];
    o->max_pump_dHz = f[6];
    o->min_fan_rpm  = be16(&f[7]);
    o->max_fan_rpm  = be16(&f[9]);
    o->voltage_dV   = f[11];
    o->fan_sensor   = f[12];
    o->mode         = f[13];
    o->temp_min_C   = f[14];
    o->temp_max_C   = f[15];
    o->glow_power   = f[16];
    o->priming      = (f[17] == BLUEWIRE_PRIME_FLAG);
    o->unbekannt    = be16(&f[18]);
    o->altitude_m   = be16(&f[20]);
}

void bluewire_build_ctrl(const bluewire_ctrl_t *in, uint8_t f[BLUEWIRE_FRAME_LEN]) {
    for (int i = 0; i < BLUEWIRE_FRAME_LEN; i++) f[i] = 0;
    f[0]  = in->start ? in->start : BLUEWIRE_START_LCD;
    f[1]  = BLUEWIRE_MARK;
    f[2]  = in->cmd;
    // Im Fest-Hz-Betrieb sendet ein Original-Bedienteil die GEMESSENE
    // Temperatur als 0 ("no temperature feedback"), waehrend Byte 4 den
    // Sollwert weiter fuehrt — dort waehlt es dann die Pumpenfrequenz ueber
    // dieselbe 8..35-Skala. Die Protokolldoku nennt an dieser Stelle
    // "Tx Byte 4", zaehlt dabei aber ab 1; die mitgeschnittenen Frames im
    // Selbsttest zeigen eindeutig Byte 3 = 0 bei Modus 0xCD.
    f[3]  = (in->mode == BLUEWIRE_MODE_FIXED_HZ) ? 0 : in->ist_temp;
    f[4]  = in->soll_temp;
    f[5]  = in->min_pump_dHz;
    f[6]  = in->max_pump_dHz;
    wr16(&f[7], in->min_fan_rpm);
    wr16(&f[9], in->max_fan_rpm);
    f[11] = in->voltage_dV;
    f[12] = in->fan_sensor;
    f[13] = in->mode;
    f[14] = in->temp_min_C;
    f[15] = in->temp_max_C;
    f[16] = in->glow_power;
    f[17] = in->priming ? BLUEWIRE_PRIME_FLAG : 0x00;
    wr16(&f[18], in->unbekannt);
    wr16(&f[20], in->altitude_m);
    bluewire_set_crc(f);
}

// Prueft, ob ein zu sendender Frame plausibel ist. Absicht: kein Frame auf
// den Bus lassen, den so nie ein Original-Bedienteil geschickt haette —
// bei Startbyte 0x76 wandern Teile davon ins EEPROM der Heizung.
// Liefert NULL, wenn alles stimmt, sonst den Grund im Klartext.
const char *bluewire_ctrl_pruefen(const bluewire_ctrl_t *c) {
    if (c->start != BLUEWIRE_START_LCD && c->start != BLUEWIRE_START_ROTARY)
        return "Startbyte weder 0x76 noch 0x78";
    if (c->voltage_dV != 120 && c->voltage_dV != 240)
        return "Betriebsspannung ist weder 12,0 V noch 24,0 V";
    if (c->fan_sensor != 1 && c->fan_sensor != 2)
        return "Luefter-Drehzahlsensor ist weder SN-1 noch SN-2";
    if (c->mode != BLUEWIRE_MODE_THERMOSTAT && c->mode != BLUEWIRE_MODE_FIXED_HZ)
        return "Betriebsart ist weder Thermostat (0x32) noch Fest-Hz (0xCD)";
    if (c->temp_min_C != BLUEWIRE_TEMP_MIN_C || c->temp_max_C != BLUEWIRE_TEMP_MAX_C)
        return "Temperaturgrenzen weichen von 8/35 °C ab";
    if (c->glow_power < 1 || c->glow_power > 6)
        return "Gluehkerzenleistung liegt ausserhalb PF-1..PF-6";
    if (c->min_pump_dHz == 0 || c->max_pump_dHz <= c->min_pump_dHz)
        return "Pumpengrenzen unplausibel";
    if (c->min_fan_rpm == 0 || c->max_fan_rpm <= c->min_fan_rpm)
        return "Lueftergrenzen unplausibel";
    if (c->altitude_m > 9000)
        return "Hoehenwert unplausibel";
    return NULL;
}

void bluewire_decode_resp(const uint8_t f[BLUEWIRE_FRAME_LEN], bluewire_resp_t *o) {
    o->run_state       = f[2];
    // Byte 3 ist KEIN sauberes Ein/Aus: 0 heisst "steht", 1 "laeuft normal",
    // ab 2 folgt es dem Fehlercode aus Byte 17 (Protokolldoku, Rx Byte[3]).
    // Mit "!= 0" galt eine stehende Heizung mit gespeichertem Fehler als an.
    // Der Emulator leitet das Byte selbst aus dem RunState ab und erzeugt
    // die Werte ab 2 nie — deshalb faellt es erst an der echten Heizung auf.
    //
    // Der RunState zaehlt mit, sonst kippt die Anzeige in die andere Richtung:
    // Laeuft die Heizung mit einem gespeicherten Fehler weiter — nach einem
    // Neustart des Controllers etwa mit E-07 "Verbindung verloren" —, traegt
    // Byte 3 den Fehlerwert, und ohne den RunState staende "ausgeschaltet"
    // an einer heizenden Heizung.
    o->on              = (f[3] == 1) ||
                         (f[2] >= BLUEWIRE_RS_START && f[2] <= BLUEWIRE_RS_RUN);
    o->voltage_dV      = be16(&f[4]);
    o->fan_rpm         = be16(&f[6]);
    o->fan_voltage_dV  = be16(&f[8]);
    o->hx_temp_C       = be16(&f[10]);
    o->glow_voltage_dV = be16(&f[12]);
    o->glow_current_cA = be16(&f[14]);
    o->pump_dHz        = f[16];
    o->error           = f[17];
    o->fixed_dHz       = f[19];
}

// Der Sollwert des Fest-Hz-Betriebs reist auf der Temperaturskala: Byte 4
// laeuft von 8 bis 35, die Heizung bildet das linear auf Pmin..Pmax ab
// (belegt durch die Frames "Min temp" = 0x08 und "Max temp" = 0x23 in der
// Protokolldoku). Angezeigt wird spaeter der Rueckmeldewert aus Rx-Byte 19 —
// diese Umrechnung dient der Bedienung, nicht der Anzeige.
uint8_t bluewire_hz_zu_sollbyte(uint8_t dHz, uint8_t min_dHz, uint8_t max_dHz) {
    if (max_dHz <= min_dHz) return BLUEWIRE_TEMP_MIN_C;
    if (dHz <= min_dHz)     return BLUEWIRE_TEMP_MIN_C;
    if (dHz >= max_dHz)     return BLUEWIRE_TEMP_MAX_C;
    const int spanne = BLUEWIRE_TEMP_MAX_C - BLUEWIRE_TEMP_MIN_C;
    // +/- halbe Schrittweite, damit das Hin- und Herrechnen nicht driftet
    int b = BLUEWIRE_TEMP_MIN_C +
            ((dHz - min_dHz) * spanne + (max_dHz - min_dHz) / 2) / (max_dHz - min_dHz);
    if (b < BLUEWIRE_TEMP_MIN_C) b = BLUEWIRE_TEMP_MIN_C;
    if (b > BLUEWIRE_TEMP_MAX_C) b = BLUEWIRE_TEMP_MAX_C;
    return (uint8_t)b;
}

uint8_t bluewire_sollbyte_zu_hz(uint8_t sollbyte, uint8_t min_dHz, uint8_t max_dHz) {
    if (max_dHz <= min_dHz)                 return min_dHz;
    if (sollbyte <= BLUEWIRE_TEMP_MIN_C)    return min_dHz;
    if (sollbyte >= BLUEWIRE_TEMP_MAX_C)    return max_dHz;
    const int spanne = BLUEWIRE_TEMP_MAX_C - BLUEWIRE_TEMP_MIN_C;
    return (uint8_t)(min_dHz +
        ((sollbyte - BLUEWIRE_TEMP_MIN_C) * (max_dHz - min_dHz) + spanne / 2) / spanne);
}

// Fehlercode und Klartext aus Rx-Byte 17. Die Zuordnung stammt aus Ray
// Jones' Protokolldokument (Abschnitt "Rx Byte[17]"); dass die Zaehlung
// stimmt, belegt E-07: Das Original-Display zeigt genau das, wenn die
// Heizung nicht antwortet — im Byte steht dann 8.
//
// Eine Unstimmigkeit im Dokument, damit sie nicht zweimal untersucht wird:
// Im Fliesstext stehen bei "Glow plug not connected" und "Glow plug shorted"
// die Anzeige E-03 UND der Wert 05h — beides zusammen kann nicht stimmen,
// 05h ist nach derselben Quelle die Pumpe (E-04). Die Tabelle ist in sich
// schluessig (4 = Zuendkerze = E-03, 5 = Pumpe = E-04) und deckt sich mit
// dem Beispiel E-01 = 02h, der Fliesstext wiederholt an beiden Stellen
// wortgleich den Satz aus dem Pumpen-Absatz darueber. Hier gilt die Tabelle.
// Wenn an der echten Heizung je ein Gluehkerzenfehler auftritt: Byte und
// Anzeige am Original-Bedienteil vergleichen, dann ist es entschieden.
uint8_t bluewire_fehler_code(uint8_t byte17) {
    return (byte17 <= 1) ? 0 : (uint8_t)(byte17 - 1);
}

const char *bluewire_fehler_text(uint8_t byte17) {
    switch (byte17) {
        case 0: case 1: return "";
        case 2:  return "Unterspannung";
        case 3:  return "Überspannung";
        case 4:  return "Glühkerze ohne Stromfluss";
        case 5:  return "Kraftstoffpumpe: Überstrom";
        case 6:  return "Überhitzung";
        case 7:  return "Lüftermotor gestört";
        case 8:  return "Keine Verbindung zum Bedienteil";
        case 9:  return "Flamme erloschen";
        case 10: return "Temperaturfühler gestört";
        // Die Doku endet bei 10. Neuere Heizungen kennen weitere Codes —
        // dann lieber die Nummer zeigen als den Fehler verschweigen.
        default: return "Unbekannter Fehler";
    }
}

const char *bluewire_runstate_name(uint8_t rs) {
    switch (rs) {
        case BLUEWIRE_RS_OFF:       return "Aus/Standby";
        case BLUEWIRE_RS_START:     return "Start quittiert";
        // UTF-8: die LVGL-Schriften in main/fonts/ decken Latin-1 (160..255) ab,
        // Umlaute werden also auch auf dem Display sauber gezeichnet.
        case BLUEWIRE_RS_GLOW:      return "Vorglühen";
        // 3 und 6 hat der Emulator nie erzeugt; an einer echten Heizung
        // treten sie auf — 3 ist der Zustand, den jemand mit Startproblemen
        // am dringendsten lesen koennen muss.
        case BLUEWIRE_RS_RETRY:     return "Zündung fehlgeschlagen";
        case BLUEWIRE_RS_STOPACK:   return "Stopp quittiert";
        case BLUEWIRE_RS_IGNITE:    return "Zündung/Aufheizen";
        case BLUEWIRE_RS_RUN:       return "Läuft";
        case BLUEWIRE_RS_AFTERGLOW: return "Nachlauf-Glühen";
        case BLUEWIRE_RS_COOLDOWN:  return "Abkühlen";
        default:                    return "?";
    }
}
