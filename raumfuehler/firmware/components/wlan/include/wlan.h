// =====================================================================
// WLAN-Anbindung des Raumfuehlers.
//
// Der Fuehler sucht sich seinen Weg zur Heizung in dieser Reihenfolge:
//
//   1. Hotspot der Heizung — ohne jede Einrichtung. Ihr Name und ihr
//      Passwort stehen fest im Geraet, weil sie Geraetewissen sind und
//      kein Nutzergeheimnis: Beides steht in der Heizungs-Firmware und
//      wird auf ihrem Display angezeigt. Am Akku zuerst ueber den im
//      RTC-Speicher gemerkten Kanal (Schnellanmeldung).
//   2. Gespeichertes Heimnetz — nur, wenn eines eingetragen wurde.
//   3. Serielle Konsole — der Notweg, nur am USB-Kabel.
//
// Weg 1 ist der eigentlich gemeinte: Der Fuehler braucht das Heimnetz
// gar nicht. Er kennt ausschliesslich die Heizung, und die ist selbst
// das Gateway zu Home Assistant. Damit wandert auch nie ein
// Heimnetz-Passwort durch die Gegend — der Fuehler kennt es nicht.
//
// Die Heizung laesst ihren Hotspot dafuer dauerhaft neben dem Heimnetz
// laufen (APSTA, im Heimnetz-Betrieb mit versteckter SSID).
// =====================================================================
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

// Laengen nach IEEE 802.11 bzw. WPA2, jeweils inklusive Nullbyte.
#define WLAN_SSID_MAX   33
#define WLAN_PASS_MAX   65

// Die eigene MAC als Text: 12 Hex-Zeichen klein, ohne Trennzeichen.
#define WLAN_ID_MAX     13

// Hotspot der Heizung. Kein Geheimnis — steht in ihrer Firmware und auf
// ihrem Display. Ueberschreibbar, falls jemand seine Heizung umbenennt.
#ifndef WLAN_HEIZUNG_SSID
#define WLAN_HEIZUNG_SSID   "Dieselheizung"
#endif
#ifndef WLAN_HEIZUNG_PASS
#define WLAN_HEIZUNG_PASS   "heizung12"
#endif

// Wo der Fuehler gelandet ist. Fuers Log, fuers spaetere Display — und
// fuer die Adresssuche: Am Hotspot ist die Heizung immer das Gateway,
// da braucht es keine Namensaufloesung.
typedef enum {
    WLAN_LAGE_AUS = 0,
    WLAN_LAGE_HEIMNETZ,
    WLAN_LAGE_HEIZUNGS_AP,
} wlan_lage_t;

// Verbindung aufbauen: Heizungs-Hotspot, sonst eingetragenes Heimnetz,
// sonst der Notweg ueber die serielle Konsole.
//
// am_kabel sagt, unter welchen Bedingungen der Fuehler laeuft, und daran
// haengen drei Entscheidungen — alle mit demselben Grund: Am USB darf es
// langsam und gespraechig zugehen, weil jemand zusieht und der Strom
// nicht gezaehlt wird. Am Akku zaehlt jede Sekunde als Ladung.
//
//   am_kabel = true                     am_kabel = false
//   -------------------------------     ------------------------------
//   Konsolen-Notweg: wartet             gibt nach den beiden Netzwegen
//   unbegrenzt und bietet die           auf und liefert
//   Handeingabe an                      ESP_ERR_NOT_FOUND
//
//   Scan als Diagnose ins Log           kein Scan (spart 2,9 s)
//
//   20 s Frist je Versuch               10 s Frist je Versuch
//
// Der Notweg ist der wichtigste Punkt davon: Er setzt einen Menschen am
// Terminal voraus. Ohne diese Unterscheidung bliebe der Fuehler bei
// ausgeschalteter Heizung wach, bis die Zelle leer ist — und zeigte
// dabei weiter das alte Bild.
esp_err_t wlan_start(bool am_kabel);

bool wlan_verbunden(void);
bool wlan_warten(uint32_t frist_ms);

// Funk ganz abschalten. Am Akku nach der letzten Abfrage an die Heizung:
// Der Bildaufbau des E-Papers dauert bis zu 2 s, und so lange braucht
// niemand ein eingeschaltetes Funkteil. Danach ist wlan_verbunden()
// false; ein erneutes Verbinden in derselben Wachphase ist nicht
// vorgesehen.
void wlan_stoppen(void);
wlan_lage_t wlan_lage(void);

// Eigene IP als Text ("0.0.0.0", solange keine steht).
const char *wlan_ip(void);

// Adresse des Gateways. Am Heizungs-Hotspot ist das die Heizung selbst.
const char *wlan_gateway(void);

// Der bestaendige Schluessel des Geraets gegenueber der Heizung: die
// eigene MAC-Adresse, klein und ohne Trennzeichen. Nicht der Geraetename
// — der darf sich aendern, diese ID nie.
const char *wlan_id(void);

// Ist ein Heimnetz gespeichert? Solange nicht, lebt der Fuehler
// ausschliesslich am Hotspot der Heizung.
bool wlan_heimnetz_bekannt(void);

// Zum Hotspot der Heizung wechseln. Auch dann zu gebrauchen, wenn der
// Fuehler im Heimnetz sitzt und die Heizung dort nicht mehr findet —
// ein Routerwechsel soll kein Flashen kosten.
bool wlan_zum_heizungs_ap(void);

// Nur Diagnose: Ist der Hotspot in einer Scanliste zu sehen? Eine
// versteckte SSID ist es NICHT, obwohl man sich verbinden kann — dieser
// Rueckgabewert darf deshalb nie ueber einen Verbindungsversuch
// entscheiden.
bool wlan_heizungs_ap_da(void);

// Ein von aussen uebergebenes Heimnetz uebernehmen (Kopplung). Verbindet
// zuerst und speichert erst bei Erfolg — eine falsche Angabe soll den
// bisher funktionierenden Zugang nicht ueberschreiben.
esp_err_t wlan_heimnetz_uebernehmen(const char *ssid, const char *pass);

// Gespeichertes Heimnetz verwerfen.
esp_err_t wlan_zugang_loeschen(void);
