// MQTT-Anbindung mit Home-Assistant-Discovery.
//
// Der Zugang (Broker-URI, Anmeldung, Raumtemperatur-Topic) liegt im NVS
// (settings_get_mqtt) und wird ueber das Web-Modal gepflegt — nichts ist
// einkompiliert, eine leere URI heisst "MQTT aus". Discovery folgt dem
// Intex-QZ1100-Muster (Device-Block + retained config), aber mit
// Verfuegbarkeits-Topic (LWT) und einem einzigen State-JSON-Topic, aus dem
// sich die Entitaeten per value_template bedienen.
#pragma once

#include <stdbool.h>

// Startet den Client, sobald das Heimnetz steht (Aufruf aus wifi.c bei
// GOT_IP). Ohne gespeicherte Broker-URI passiert nichts. Idempotent.
void mqtt_start(void);

// Nach geaenderten Zugangsdaten: Client sauber trennen und mit dem neuen
// Stand aus dem NVS wieder verbinden (kein Neustart des Geraets noetig).
void mqtt_neustart(void);

// true, solange eine Verbindung zum Broker besteht (fuer /api/mqtt).
bool mqtt_verbunden(void);

// Discovery erneut publizieren (retained) — noetig, wenn sich Werte
// aendern, die in den Config-Payloads stehen (z.B. Pumpengrenzen der
// number-Entitaet). Ohne Verbindung ein Leerlauf.
void mqtt_discovery_neu(void);

// Der Raumfuehler hat erstmals Luftfeuchte gemeldet — die Feuchte-Entitaet
// wird angekuendigt (Discovery-Neuaufbau beim naechsten Takt).
void mqtt_raumsensor_gesehen(void);

// Empfang von Netto-Tankgewicht in kg (nackte Zahl, nicht retained).
const char *mqtt_tank_topic(void);
