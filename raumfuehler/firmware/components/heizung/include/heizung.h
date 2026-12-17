// =====================================================================
// Die Gegenstelle: die Dieselheizung.
//
// Der Fuehler kennt genau ein Geraet im Netz und spricht mit ihm ueber
// zwei Aufrufe — melden und (spaeter, fuer die Anzeige) Zustand lesen.
// Kein MQTT, keine Cloud: Die Heizung ist selbst das Gateway zu Home
// Assistant, der Fuehler bleibt damit ohne jede Einrichtung.
//
// Gefunden wird sie ueber mDNS als "dieselheizung.local". Die aufgeloeste
// Adresse bleibt gemerkt, weil eine mDNS-Abfrage bei jedem Aufwachen
// Funkzeit kostet — und Funkzeit ist beim Akkubetrieb das Teuerste, was
// es gibt. Erst wenn eine Meldung scheitert, wird neu gesucht.
// =====================================================================
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define HEIZUNG_HOSTNAME    "dieselheizung.local"
#define HEIZUNG_NAME_MAX    24      // wie RAUMTEMP_NAME_MAX der Heizung

// Was die Heizung auf eine Meldung antwortet. Wichtig ist der
// Unterschied zwischen den ersten beiden Feldern:
//
//   angenommen — unser Wert war plausibel und ist eingetragen.
//   regelt_uns — die Heizung regelt auch tatsaechlich nach ihm.
//
// Beides ist nicht dasselbe. Meldet ein zweiter Fuehler und ist er als
// Regelfuehler eingestellt, wird unser Wert weiter angenommen und
// angezeigt, geht aber nicht in die Regelung ein. Das gehoert spaeter
// aufs Display, sonst steht man vor einem Geraet, das eine Temperatur
// zeigt, auf die die Heizung gar nicht hoert.
typedef struct {
    bool angenommen;
    bool regelt_uns;
    char quelle[HEIZUNG_NAME_MAX];   // wessen Wert gerade gilt
    int  grad;                       // was die Heizung als Ist fuehrt

    // Empfaengt die Heizung unsere BLE-Pakete? Fehlt das Feld
    // (aeltere Heizung), ist ble_bekannt false und der Fuehler meldet per
    // WLAN. wlan_takt_s ist ihre Vorgabe fuer den WLAN-Abstand im
    // BLE-Betrieb, 0 = keine.
    bool     ble_bekannt;
    bool     ble_empfang;
    uint32_t wlan_takt_s;
} heizung_antwort_t;

// BLE-Adresse (12 Hexziffern) und Schluessel (32 Hexziffern), die
// mit jeder folgenden Meldung als &ble=..&key=.. an die Heizung gehen. Damit
// meldet sich der Fuehler fuer den BLE-Empfang an. NULL setzt zurueck.
void heizung_ble_anmeldung(const char *adresse_hex, const char *schluessel_hex);

// Adresse per mDNS aufloesen und merken. Ohne Verbindung sinnlos —
// vorher wlan_start() abwarten.
esp_err_t heizung_suchen(void);

// Zuletzt gefundene Adresse als Text, "" wenn noch keine bekannt ist.
const char *heizung_adresse(void);

// Gemerkte Adresse verwerfen; die naechste Meldung sucht neu.
void heizung_adresse_vergessen(void);

// Messwert melden. feuchte darf NAN sein, dann wird sie weggelassen.
// Werte ausserhalb -40..60 Grad werden gar nicht erst gesendet: Ein
// Sensorfehler ist kein Messwert, und die Heizung faellt lieber in ihren
// Notbetrieb zurueck, als mit einer Fantasiezahl zu regeln.
//
// antwort darf NULL sein. Ist die Adresse noch unbekannt oder eine
// Meldung fehlgeschlagen, sucht die Funktion selbst neu.
esp_err_t heizung_melden(float grad_c, float feuchte_prozent,
                         heizung_antwort_t *antwort);

// --- Zustand fuer die Anzeige -----------------------------------------
//
// Was auf dem Display steht, kommt aus /api/state — nie aus einer
// eigenen Annahme. Der Unterschied ist nicht theoretisch: Die Heizung
// rundet den gemeldeten Wert auf ganze Grad, und im Fest-Hz-Betrieb
// regelt sie ueberhaupt nicht nach Temperatur. Wer stattdessen den
// selbst gemessenen Wert als "Ist der Heizung" hinschriebe, zeigte eine
// Zahl an, die drueben so nirgends steht.
//
// Die eigene Messung gehoert trotzdem aufs Bild — als das, was sie ist:
// der eigene Messwert mit Nachkommastelle, gross und oben.
typedef struct {
    bool  gueltig;                       // false = nichts davon stimmt
    float ist;                           // was die Heizung als Ist fuehrt
    float soll;
    bool  an;                            // laeuft sie gerade?
    bool  fest_hz;                       // Fest-Hz statt Thermostat
    bool  bus_ok;
    int   fehler;                        // 0 = keiner, sonst "E-XX"
    char  lauftext[24];                  // run_text, Klartext der Heizung
    char  temp_quelle[HEIZUNG_NAME_MAX]; // wessen Wert gerade gilt
} heizung_zustand_t;

// Zustand holen. Schlaegt fehl, wenn die Heizung nicht erreichbar ist —
// dann bleibt *zustand auf gueltig=false, und die Anzeige zeigt statt
// erfundener Werte, dass die Verbindung fehlt.
esp_err_t heizung_zustand_lesen(heizung_zustand_t *zustand);

// --- Die zwei Namen ---------------------------------------------------
//
// Der Fuehler fuehrt bewusst ZWEI Namen, und die Unterscheidung ist kein
// Selbstzweck:
//
//   heizung_geraetename() — der GEMELDETE Name. Ab Werk aus der eigenen
//       MAC gebildet ("Raumfuehler a1b0"). Er wird bei jeder Meldung
//       mitgeschickt und aendert sich nie von selbst.
//
//   heizung_anzeigename() — der ANZUZEIGENDE Name. Hat jemand an der
//       Heizung einen Namen zur eigenen ID hinterlegt ("Wohnzimmer"),
//       gibt sie ihn in der Antwort zurueck; der gehoert dann aufs
//       Display. Sonst ist er mit dem gemeldeten identisch.
//
// Warum nicht einfach den zurueckgegebenen Namen kuenftig melden? Weil
// "zuruecksetzen" dann nicht mehr zurueckfuehrte: Leert jemand das
// Namensfeld an der Heizung, faellt sie auf den GEMELDETEN Namen zurueck
// — und der waere dann der uebernommene "Wohnzimmer" statt des
// Werksnamens. Das Feld liesse sich nie wieder leeren.
const char *heizung_geraetename(void);
esp_err_t   heizung_geraetename_setzen(const char *name);
const char *heizung_anzeigename(void);

// Regelt die Heizung nach uns? Sie regelt immer nur nach EINER Quelle;
// welche das ist, steht in /api/settings unter "regelfuehler" — als ID,
// nicht als Name. Der Name taugt dafuer nicht: Zwei fabrikneue Fuehler
// heissen gleich.
//
// Die Auskunft kostet einen eigenen Aufruf, deshalb wird sie gemerkt und
// nur alle REGELFUEHLER_FRIST_S aufgefrischt. Sie aendert sich ohnehin
// nur, wenn ein Mensch an Heizung oder App etwas umstellt.
#define HEIZUNG_REGELFUEHLER_FRIST_S   600

bool heizung_regelt_uns(void);
