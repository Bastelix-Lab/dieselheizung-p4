// Bluetooth-Seite des Raumfuehlers, siehe funk.h.
#include "funk.h"

#include <errno.h>
#include <string.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/crypto.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/hci.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/printk.h>
#include "hardware.h"

// Nur im Diagnoseabbild: Kopplungsfehler sind sonst am Aufbau nicht zu sehen.
#define MELDEN(...) do { if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) printk(__VA_ARGS__); } while (0)

#define SPEICHER        "raum/sender1"
#define RESERVE         1000U
#define SENDEN_MS       500             // rund 20 Pakete je Meldung
#define VERBINDUNG_MS   8000            // laenger braucht ein Zustand nie
#define KOPPELN_MS      60000           // Zahlenvergleich: SMP gibt selbst nach 30 s auf
#define OFFEN_TAKT_MS   60000           // ungekoppelt: Messbild so oft neu
#define STATUS_GILT_MS  (25 * 60 * 1000) // das P4 frischt alle 10 min auf

static struct {
    uint8_t  schluessel[16];
    uint32_t grenze;                    // exklusiv; gespeichert, bevor Zaehler daraus benutzt werden
} s_sender;
static uint32_t s_zaehler;
static uint8_t  s_mac[6];               // Anzeige-Reihenfolge, wie im BTHome-Decoder des P4
static char     s_kennung[13];

static K_MUTEX_DEFINE(s_sperre);
static K_SEM_DEFINE(s_ereignis, 0, 1);
static struct bt_conn *s_frage;         // wartet auf den Code am Display
static uint32_t s_code;
static ff_status_t s_status;
static int64_t s_status_ms;
static atomic_t s_offen, s_verbunden, s_gebunden, s_status_in_verbindung;
static atomic_t s_wirbt, s_war_verbunden;   // nur waehrend der Kopplung

// --- Schluessel und Zaehler --------------------------------------------------
static int sender_neu(void) {
    if (bt_rand(s_sender.schluessel, sizeof(s_sender.schluessel))) return -EIO;
    s_sender.grenze = 0;
    s_zaehler = 0;
    return settings_save_one(SPEICHER, &s_sender, sizeof(s_sender));
}

static int sender_laden(void) {
    const ssize_t n = settings_load_one(SPEICHER, &s_sender, sizeof(s_sender));
    // Ungekoppelt kennt den alten Schluessel niemand mehr: immer ein frischer.
    if (!atomic_get(&s_gebunden)) return sender_neu();
    if (n != sizeof(s_sender)) return -EIO;
    // Nach einem Neustart springt der Zaehler um BTHOME_SPRUNG_AB. Daran erkennt
    // das P4 den Neustart und schickt gleich Namen und Zustand, die hier im RAM
    // verloren sind. Ohne den Sprung kaeme er erst beim Auffrischen (10 min).
    s_zaehler = s_sender.grenze;
    if (UINT32_MAX - s_zaehler >= BTHOME_SPRUNG_AB) s_zaehler += BTHOME_SPRUNG_AB;
    return 0;
}

// Vor jedem Zaehler ab der gespeicherten Grenze erst eine neue Grenze speichern.
static int zaehler_reservieren(void) {
    if (s_zaehler < s_sender.grenze) return 0;
    if (UINT32_MAX - s_zaehler < RESERVE) return -ERANGE;
    const uint32_t alt = s_sender.grenze;
    s_sender.grenze = s_zaehler + RESERVE;
    const int err = settings_save_one(SPEICHER, &s_sender, sizeof(s_sender));
    if (err) s_sender.grenze = alt;
    return err;
}

// --- GATT ----------------------------------------------------------------------
static bool vertraut(struct bt_conn *c) {
    return bt_conn_get_security(c) == BT_SECURITY_L4 &&
           bt_le_bond_exists(BT_ID_DEFAULT, bt_conn_get_dst(c));
}

static ssize_t schluessel_lesen(struct bt_conn *c, const struct bt_gatt_attr *a,
                                void *buf, uint16_t len, uint16_t offset) {
    if (!vertraut(c)) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    return bt_gatt_attr_read(c, a, buf, len, offset, s_sender.schluessel, sizeof(s_sender.schluessel));
}

static ssize_t status_schreiben(struct bt_conn *c, const struct bt_gatt_attr *a,
                                const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
    ARG_UNUSED(a);
    ARG_UNUSED(flags);
    if (!vertraut(c)) return BT_GATT_ERR(BT_ATT_ERR_AUTHORIZATION);
    if (offset) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
    ff_status_t neu;
    if (!ff_status_lesen(buf, len, &neu)) return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
    k_mutex_lock(&s_sperre, K_FOREVER);
    s_status = neu;
    s_status_ms = k_uptime_get();
    k_mutex_unlock(&s_sperre);
    atomic_set(&s_status_in_verbindung, 1);
    return len;
}

BT_GATT_SERVICE_DEFINE(raumdienst,
    BT_GATT_PRIMARY_SERVICE(BT_UUID_DECLARE_128(FF_UUID(FF_UUID_DIENST))),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(FF_UUID(FF_UUID_SCHLUESSEL)), BT_GATT_CHRC_READ,
                           BT_GATT_PERM_READ_AUTHEN, schluessel_lesen, NULL, NULL),
    BT_GATT_CHARACTERISTIC(BT_UUID_DECLARE_128(FF_UUID(FF_UUID_STATUS)), BT_GATT_CHRC_WRITE,
                           BT_GATT_PERM_WRITE_AUTHEN, NULL, status_schreiben, NULL));

// --- Kopplung und Verbindung ---------------------------------------------------
static void frage_verwerfen(struct bt_conn *c) {
    k_mutex_lock(&s_sperre, K_FOREVER);
    if (s_frage && (!c || s_frage == c)) {
        bt_conn_unref(s_frage);
        s_frage = NULL;
    }
    k_mutex_unlock(&s_sperre);
    k_sem_give(&s_ereignis);
}

static void frage_abgebrochen(struct bt_conn *c) { frage_verwerfen(c); }

static enum bt_security_err kopplung_erlaubt(struct bt_conn *c,
                                             const struct bt_conn_pairing_feat *const f) {
    ARG_UNUSED(c);
    // IO-Faehigkeit 1 = DisplayYesNo, 4 = KeyboardDisplay: nur damit kommt ein
    // Zahlenvergleich zustande. Bonding muss verlangt sein.
    const bool ok = atomic_get(&s_offen) && !atomic_get(&s_gebunden) && (f->auth_req & 1) &&
                    (f->io_capability == 1 || f->io_capability == 4);
    return ok ? BT_SECURITY_ERR_SUCCESS : BT_SECURITY_ERR_PAIR_NOT_ALLOWED;
}

static void code_vergleichen(struct bt_conn *c, unsigned int code) {
    k_mutex_lock(&s_sperre, K_FOREVER);
    if (s_frage) bt_conn_unref(s_frage);
    s_frage = bt_conn_ref(c);
    s_code = code;
    k_mutex_unlock(&s_sperre);
    k_sem_give(&s_ereignis);
}

// Muss angemeldet sein, damit der Fuehler als DisplayYesNo auftritt. Eine reine
// Codeanzeige (Passkey Entry) wird nicht angeboten.
static void nur_anzeige(struct bt_conn *c, unsigned int code) {
    ARG_UNUSED(code);
    bt_conn_auth_cancel(c);
}

static struct bt_conn_auth_cb s_auth = {
    .pairing_accept = kopplung_erlaubt, .passkey_display = nur_anzeige,
    .passkey_confirm = code_vergleichen, .cancel = frage_abgebrochen,
};

static void gekoppelt_cb(struct bt_conn *c, bool gespeichert) {
    MELDEN("Kopplung fertig, gespeichert %d\n", gespeichert);
    if (gespeichert) atomic_set(&s_gebunden, 1);
    frage_verwerfen(c);
}

static void gescheitert_cb(struct bt_conn *c, enum bt_security_err grund) {
    MELDEN("Kopplung gescheitert: %d (%s)\n", grund, bt_security_err_to_str(grund));
    frage_verwerfen(c);
    bt_conn_disconnect(c, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

static struct bt_conn_auth_info_cb s_auth_info = {
    .pairing_complete = gekoppelt_cb, .pairing_failed = gescheitert_cb,
};

static void verbunden_cb(struct bt_conn *c, uint8_t err) {
    ARG_UNUSED(c);
    MELDEN("Verbunden: Fehler 0x%02x\n", err);
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE) && !err) {
        // Die Adressen gehen in die Schluessel der Kopplung ein. Rechnet das P4
        // mit einer anderen eigenen Adresse, scheitert der DHKey-Check.
        struct bt_conn_info i;
        char gegen[BT_ADDR_LE_STR_LEN], kennung[BT_ADDR_LE_STR_LEN], selbst[BT_ADDR_LE_STR_LEN];
        if (!bt_conn_get_info(c, &i)) {
            bt_addr_le_to_str(i.le.remote, gegen, sizeof(gegen));
            bt_addr_le_to_str(i.le.dst, kennung, sizeof(kennung));
            bt_addr_le_to_str(i.le.local, selbst, sizeof(selbst));
            printk("Adressen: P4 sendet als %s, Kennung %s, Fuehler %s\n", gegen, kennung, selbst);
        }
    }
    if (!err) {
        atomic_clear(&s_status_in_verbindung);
        atomic_set(&s_verbunden, 1);
        atomic_clear(&s_wirbt);         // eine Verbindung beendet das Advertising
        atomic_set(&s_war_verbunden, 1);
    }
    k_sem_give(&s_ereignis);
}

static void getrennt_cb(struct bt_conn *c, uint8_t grund) {
    MELDEN("Getrennt: Grund 0x%02x (%s)\n", grund, bt_hci_err_to_str(grund));
    atomic_clear(&s_verbunden);
    frage_verwerfen(c);
}

// Das Verbindungsobjekt ist erst hier wieder frei; vorher scheitert ein neues
// verbindbares Advertising mit -ENOMEM.
static void frei_cb(void) { k_sem_give(&s_ereignis); }

BT_CONN_CB_DEFINE(s_verbindungen) = {
    .connected = verbunden_cb, .disconnected = getrennt_cb, .recycled = frei_cb,
};

static void trennen(struct bt_conn *c, void *u) {
    ARG_UNUSED(u);
    bt_conn_disconnect(c, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
}

// Laufende Verbindung zu Ende bringen, notfalls kappen.
static void verbindung_abwarten(int frist_ms) {
    const int64_t bis = k_uptime_get() + frist_ms;
    bool gekappt = false;
    while (atomic_get(&s_verbunden)) {
        if (k_uptime_get() > bis) {
            if (gekappt) return;        // auch das Kappen kam nicht an: Supervision raeumt auf
            bt_conn_foreach(BT_CONN_TYPE_LE, trennen, NULL);
            gekappt = true;
            k_msleep(1000);
            continue;
        }
        k_sem_take(&s_ereignis, K_MSEC(100));
    }
}

static int filter_setzen(void);

int funk_entkoppeln(void) {
    const int err = bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
    atomic_clear(&s_gebunden);
    (void)bt_le_filter_accept_list_clear();
    k_mutex_lock(&s_sperre, K_FOREVER);
    s_status_ms = 0;
    k_mutex_unlock(&s_sperre);
    const int err2 = sender_neu();
    return err ? err : err2;
}

// Advertising waehrend der Kopplung: an der Dienst-UUID erkennt das P4 den Fuehler.
static const struct bt_data s_werbung[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
    BT_DATA_BYTES(BT_DATA_UUID128_ALL, FF_UUID(FF_UUID_DIENST)),
};
static const struct bt_data s_werbename[] = {
    BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};

void funk_koppeln(int (*code_zeigen)(uint32_t), void (*offen_zeigen)(void)) {
    bool hinweis = false;
    int64_t verbunden_seit = 0;         // 0 = gerade keine Verbindung
    int64_t gezeigt = 0;

    atomic_clear(&s_wirbt);
    atomic_clear(&s_war_verbunden);
    atomic_set(&s_offen, 1);
    for (;;) {
        hw_lebt();
        if (atomic_get(&s_verbunden)) {
            if (!verbunden_seit) verbunden_seit = k_uptime_get();
            if (k_uptime_get() - verbunden_seit > KOPPELN_MS) verbindung_abwarten(0);
        } else if (atomic_cas(&s_war_verbunden, 1, 0)) {
            verbunden_seit = 0;
            if (atomic_get(&s_gebunden)) {
                // Fertig ist die Kopplung erst, wenn das P4 den ersten Zustand
                // geschrieben hat. Sonst haette es den Schluessel womoeglich nie
                // gelesen, und der Fuehler saesse auf einer toten Bindung.
                if (atomic_get(&s_status_in_verbindung)) break;
                (void)funk_entkoppeln();
            }
            hinweis = false;
        }
        if (!atomic_get(&s_verbunden)) {
            if (!hinweis || k_uptime_get() - gezeigt >= OFFEN_TAKT_MS) {
                offen_zeigen();
                hinweis = true;
                gezeigt = k_uptime_get();
            }
            // Erst merken, dann starten: Eine sofortige Verbindung loescht es wieder.
            if (atomic_cas(&s_wirbt, 0, 1) &&
                bt_le_adv_start(BT_LE_ADV_PARAM(BT_LE_ADV_OPT_CONN | BT_LE_ADV_OPT_USE_IDENTITY,
                                                0xA0, 0xF0, NULL),
                                s_werbung, ARRAY_SIZE(s_werbung),
                                s_werbename, ARRAY_SIZE(s_werbename)))
                atomic_clear(&s_wirbt);
        }

        k_mutex_lock(&s_sperre, K_FOREVER);
        struct bt_conn *c = s_frage;    // Referenz geht auf uns ueber
        s_frage = NULL;
        const uint32_t code = s_code;
        k_mutex_unlock(&s_sperre);
        if (c) {
            // Der Fuehler stimmt zu, sobald der Code lesbar dasteht. Verglichen
            // und entschieden wird am P4.
            const int angezeigt = code_zeigen(code);
            const int antwort = angezeigt ? bt_conn_auth_cancel(c) : bt_conn_auth_passkey_confirm(c);
            MELDEN("Code angezeigt: %d, Antwort an SMP: %d\n", angezeigt, antwort);
            bt_conn_unref(c);
        }
        k_sem_take(&s_ereignis, K_MSEC(500));
    }
    atomic_clear(&s_offen);
    bt_le_adv_stop();
    (void)filter_setzen();
}

// --- Betrieb -------------------------------------------------------------------
static void bindung_merken(const struct bt_bond_info *i, void *ziel) {
    bt_addr_le_copy(ziel, &i->addr);
    atomic_set(&s_gebunden, 1);
}

// Nur das gekoppelte P4 darf sich verbinden.
static int filter_setzen(void) {
    bt_addr_le_t p4;
    atomic_clear(&s_gebunden);
    bt_foreach_bond(BT_ID_DEFAULT, bindung_merken, &p4);
    const int err = bt_le_filter_accept_list_clear();
    if (err || !atomic_get(&s_gebunden)) return err;
    return bt_le_filter_accept_list_add(&p4);
}

int funk_senden(const bthome_werte_t *w) {
    int err = zaehler_reservieren();
    if (err) return err;
    uint8_t roh[BTHOME_ADV_MAX];
    const size_t n = bthome_adv_bauen(roh, sizeof(roh), s_mac, s_sender.schluessel, s_zaehler, w);
    if (!n) return -EINVAL;
    s_zaehler++;

    // Der Codec liefert Flags (3 Byte) und danach die Service Data.
    const struct bt_data daten[] = {
        BT_DATA(roh[1], roh + 2, roh[0] - 1), BT_DATA(roh[4], roh + 5, n - 5),
    };
    k_sem_reset(&s_ereignis);
    err = bt_le_adv_start(BT_LE_ADV_PARAM(BT_LE_ADV_OPT_CONN | BT_LE_ADV_OPT_USE_IDENTITY |
                                          BT_LE_ADV_OPT_FILTER_CONN, 32, 32, NULL),
                          daten, ARRAY_SIZE(daten), NULL, 0);
    if (err) return err;
    const int64_t bis = k_uptime_get() + SENDEN_MS;
    while (!atomic_get(&s_verbunden) && k_uptime_get() < bis)
        k_sem_take(&s_ereignis, K_MSEC(MAX(bis - k_uptime_get(), 1)));
    err = bt_le_adv_stop();
    verbindung_abwarten(VERBINDUNG_MS);

    k_mutex_lock(&s_sperre, K_FOREVER);
    const bool entkoppeln = s_status_ms && s_status.entkoppeln;
    k_mutex_unlock(&s_sperre);
    if (entkoppeln) (void)funk_entkoppeln();
    return err;
}

bool funk_status(ff_status_t *s) {
    k_mutex_lock(&s_sperre, K_FOREVER);
    const bool gilt = s_status_ms && k_uptime_get() - s_status_ms < STATUS_GILT_MS;
    if (gilt) *s = s_status;
    k_mutex_unlock(&s_sperre);
    return gilt;
}

bool funk_gekoppelt(void) { return atomic_get(&s_gebunden); }
const char *funk_kennung(void) { return s_kennung; }

int funk_start(void) {
    int err = bt_conn_auth_cb_register(&s_auth);
    if (!err) err = bt_conn_auth_info_cb_register(&s_auth_info);
    if (!err) err = bt_enable(NULL);
    if (!err) err = settings_load();
    if (!err) err = filter_setzen();
    if (!err) err = sender_laden();
    if (err) return err;

    bt_addr_le_t eigene;
    size_t anzahl = 1;
    bt_id_get(&eigene, &anzahl);
    if (anzahl != 1) return -ENODEV;
    for (size_t i = 0; i < sizeof(s_mac); i++) s_mac[i] = eigene.a.val[5 - i];
    bthome_hex_schreiben(s_mac, sizeof(s_mac), s_kennung, sizeof(s_kennung));
    return 0;
}
