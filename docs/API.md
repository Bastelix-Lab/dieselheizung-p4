# HTTP- und WebSocket-Schnittstelle

Das Bedienteil (im Folgenden P4) stellt im lokalen Netz einen Webserver auf Port 80 bereit. Er liefert die eingebettete Weboberfläche und eine JSON-Schnittstelle. Dieselbe Schnittstelle wird auch von einer separaten, nicht veröffentlichten App genutzt.

Basisadresse: die IP-Adresse des P4 oder `http://dieselheizung.local`, sofern mDNS in deinem Netz funktioniert. Im Hotspot-Betrieb ist das Gerät unter `http://192.168.4.1` erreichbar.

**Die HTTP-Schnittstelle hat keine Anmeldung.** Wer im selben Netz ist, kann den Zustand lesen und Befehle senden, also auch die Heizung starten und stoppen. Nur wenige Funktionen verlangen zusätzlich die vierstellige Geräte-PIN: Gemisch- und Heizungsparameter, die Übernahme in die Heizung und beide Firmware-Updates. Betreibe das Gerät deshalb nur in einem Netz, dem du vertraust, und gib Port 80 nicht ins Internet frei.

JSON-Feldnamen, Parameter und Befehle sind deutsch und bleiben es unabhängig von der gewählten Oberflächensprache.

## Übersicht

| Schnittstelle | Zweck |
|---|---|
| `GET /` | Eingebettete Weboberfläche |
| `GET /api/state` | Livezustand mit Verbrauch und Tankdaten |
| `/ws` | Dasselbe Zustands-JSON per WebSocket, etwa alle 500 ms |
| `GET /api/cmd?c=…` | Befehle: `start`, `stop`, `soll_up`, `soll_down`, `soll&v=…`, `prime_on`, `prime_off`, `uebernehmen`, `reboot` |
| `GET /api/settings` | Konfiguration und Firmware-Version lesen, mit Parametern ändern |
| `POST /api/language` | Sprache der Oberflächen wählen; Body exakt `de` oder `en` |
| `GET /api/zeitplan` | Wochenpläne lesen, mit Parametern ändern |
| `GET /api/zeit?t=…` | Uhr stellen (Unix-Sekunden UTC) |
| `POST /api/tank?aktion=…&liter=…&revision=…` | Manuellen Tankstand setzen oder Nachfüllmenge addieren; leerer Body |
| `GET /api/tankwaage` | Angemeldete Direktwaagen auflisten oder Identität einer Waage melden |
| `POST /api/tankwaage` | Bruttogewicht oder ausdrücklicher Sensorausfall einer Direktwaage |
| `GET /api/raumtemp?t=…` | Raumtemperatur von außen melden, optional mit BLE-Anmeldung |
| `GET /api/ble` | Diagnose des BLE-Empfangs der Raumfühler, Stand der Kopplung |
| `POST /api/ble` | Bluetooth-Fühler koppeln und entfernen; ein Befehl als `text/plain` |
| `GET /api/wifi` | WLAN-Status und Hotspot-Zugang |
| `GET /api/wifi/scan` | Sichtbare WLAN-Netze suchen |
| `POST /api/wifi/save` | WLAN-Zugangsdaten speichern; das Gerät startet neu |
| `GET /api/mqtt` | MQTT-Zugang anzeigen (ohne Passwort) |
| `POST /api/mqtt/save` | MQTT-Zugang speichern |
| `GET /api/pin?pin=…` | Geräte-PIN prüfen |
| `POST /api/pin` | Geräte-PIN ändern |
| `POST /api/ota?pin=…` | Firmware des P4 aktualisieren; Binärbody |
| `GET /api/c6` | Status des WLAN-Moduls C6: Version, Zielabbild, letzter Updateversuch |
| `POST /api/c6/ota?pin=…` | Firmware des WLAN-Moduls C6 aktualisieren; Binärbody |
| `GET /api/log` | Gepufferte Logzeilen |
| `GET /api/log?was=frames` | Busmitschnitt |
| `GET /api/log?was=vorher` | Letzte Logzeilen vor dem Neustart |

Lesender Verbindungstest:

```sh
curl http://dieselheizung.local/api/state
```

Die [eingebettete Weboberfläche](../firmware/main/web/index.html) nutzt genau diese Schnittstelle und zeigt die Aufrufe im Zusammenhang. Sende zum Ausprobieren keine echten Heizbefehle, wenn die Heizung nicht betriebsbereit und beaufsichtigt ist. Verdrahtung und Einrichtung stehen in [NACHBAU.md](NACHBAU.md), die Bedienung in [BEDIENUNG.md](BEDIENUNG.md).

Antworten sind JSON mit `Cache-Control: no-store`. Unbekannte Adressen liefern 404; im Hotspot-Betrieb werden sie stattdessen auf `http://192.168.4.1/` umgeleitet.

## Zustand: `/api/state` und `/ws`

`GET /api/state` liefert den aktuellen Zustand als ein JSON-Objekt. `/ws` schickt genau dieselbe Fassung unaufgefordert etwa alle 500 ms an jeden verbundenen WebSocket-Client. Eingehende WebSocket-Nachrichten werden nicht ausgewertet; Befehle laufen über `/api/cmd`. Es sind höchstens zehn Verbindungen gleichzeitig offen, bei Bedarf wird die älteste geschlossen.

### Gültigkeit bei `bus_ok`

Heizungswerte aus dem letzten Busframe sind nur bei `bus_ok: true` aktuell. Die numerischen Felder bleiben auch ohne Bus im JSON stehen. Ein Client muss bei `bus_ok: false` die Heizungs-Telemetrie und den Heizungszustand als unbekannt darstellen. Echte Nullwerte bei vorhandenem Bus sind gültige Messungen. Raumfühler, interner SHT und Sollwerte haben eine davon unabhängige Gültigkeit.

### Felder

| Feld | Bedeutung |
|---|---|
| `bus_ok` | Heizung antwortet aktuell auf dem Bus |
| `run_state`, `run_text` | Betriebszustand der Heizung als Zahl und als deutscher Text |
| `on` | Heizung ist eingeschaltet |
| `error`, `error_text`, `error_raw` | Fehlercode wie am Originaldisplay, deutscher Klartext, Rohwert vom Bus |
| `ist`, `soll` | Raumtemperatur und Solltemperatur in ganzen °C |
| `ist_genau` | Raumtemperatur mit einer Nachkommastelle, `null` ohne gültige Messung |
| `temp_ok`, `temp_quelle`, `temp_alter`, `temp_source` | Gültigkeit, Name und Alter (s) der regelnden Temperaturquelle; `temp_source` 0 keine, 1 extern, 2 Sensor im Gerät |
| `intern_temp`, `intern_feuchte`, `intern_alter_s` | Interner SHT, siehe unten |
| `voltage`, `fan_rpm`, `fan_v`, `hx_temp`, `glow_v`, `glow_i`, `pump_hz` | Versorgungsspannung (V), Lüfter (U/min, V), Wärmetauscher (°C), Glühstift (V, A), Pumpenfrequenz (Hz) |
| `fest_hz`, `sanft`, `notbetrieb` | Fest-Hz-Betrieb aktiv, sanfte Regelung aktiv, Thermostatbetrieb ohne gültige Raumtemperatur (Ersatzfrequenz) |
| `soll_hz`, `regel_hz`, `ist_hz` | Vom P4 angeforderte Pumpenfrequenz (beide Felder gleich) und der von der Heizung zurückgemeldete Frequenz-Sollwert (Hz) |
| `start_ok` | Ein Start wäre jetzt möglich, siehe Tank |
| `priming`, `wartung` | Priming läuft, Wartung (Update) aktiv |
| `automatik_aktiv`, `automatik_status`, `automatik_rest_s` | Lokale Heizautomatik, siehe [AUTOMATIK.md](AUTOMATIK.md) |
| `verbrauch` | Objekt, siehe Tank und Verbrauch |
| `tank` | Objekt, siehe Tank und Verbrauch |
| `zeit`, `zeit_ok`, `zeit_quelle`, `rtc`, `rtc_temp` | Lokale Uhrzeit als Text, Gültigkeit, Quelle, Uhrenmodul vorhanden, dessen Modultemperatur oder `null` |
| `link`, `rssi` | WLAN verbunden, Signalstärke |
| `uptime` | Laufzeit des P4 in Sekunden seit dem Start |
| `language`, `language_rev` | Gewählte Sprache (`de` oder `en`) und ihr Änderungszähler |

`intern_temp` und `intern_feuchte` stammen ausschließlich vom internen SHT, unabhängig von `temp_source`. Bei fehlenden oder veralteten Werten sind sie `null`; `intern_alter_s` beschreibt das Alter der lokalen Temperatur. Die eingestellte lokale Temperaturkorrektur ist bereits enthalten. Die Modultemperatur `rtc_temp` ist ein anderer Wert.

`run_text` und `error_text` sind immer deutsch. Clients sollten die Status- und Fehlercodes auswerten und selbst übersetzen. Fühlernamen sind Benutzerdaten und werden nicht übersetzt.

## Befehle: `/api/cmd`

```text
GET /api/cmd?c=<Befehl>
```

Die Antwort ist bei allen Befehlen `{"ok":true}` oder `{"ok":false}` mit HTTP 200. `ok:true` heißt angenommen und eingereiht, nicht ausgeführt. Den wirksamen Zustand liest du kurz darauf aus `/api/state`.

| `c` | Wirkung |
|---|---|
| `start` | Geordneter Start. Nur mit allen Startfreigaben: aktueller Bus, bestätigter Stillstand, bekannter Tankvorrat über der 5-%-Sperre, keine Wartung |
| `stop` | Geordneter Stopp mit Nachlauf. Immer möglich; deaktiviert eine aktive lokale Automatik |
| `soll_up`, `soll_down` | Sollwert um 1 °C ändern, im Fest-Hz-Betrieb stattdessen die Pumpenfrequenz |
| `soll&v=…` | Solltemperatur auf einen festen Wert setzen, siehe unten |
| `prime_on` | Priming einschalten: Die Pumpe fördert Diesel ohne Zündung. Nur im bestätigten Stillstand und mit freigegebenem Tank; endet spätestens nach 30 Sekunden von selbst |
| `prime_off` | Priming beenden. Immer möglich |
| `uebernehmen&pin=…` | Die eingestellten Betriebsparameter in die Heizung schreiben. Verlangt die Geräte-PIN |
| `reboot` | P4 neu starten, etwa 0,3 Sekunden nach der Antwort. Während eines C6-Updates abgelehnt. Ein Neustart ersetzt keinen Heizungsstopp |

Solange die lokale Automatik aktiv ist, werden `start`, `soll_up`, `soll_down`, `soll` und `prime_on` abgelehnt. Während einer Wartung (laufendes Update) werden alle Heizungsbefehle außer `stop` und `prime_off` abgelehnt.

### Fester Sollwert

`GET /api/cmd?c=soll&v=21` setzt die Solltemperatur auf einen festen Wert. Das ist für Haussteuerungen gedacht, die einfache GET-Aufrufe mit einem Wert in der Adresse senden. Es ist derselbe Weg wie MQTT `<Basis>/cmd/soll`.

- `v` ist eine ganze Zahl von 8 bis 35 (°C). `21.0` und `21,0` werden angenommen. Halbe Grade, Vorzeichen, Leerzeichen und Text werden abgelehnt; es wird nicht gerundet.
- Bei aktiver lokaler Automatik wird der Befehl abgelehnt, wie `start` und `soll_up`/`soll_down`.
- Der Wert gilt für den Thermostatbetrieb. Im Fest-Hz-Betrieb wird er gespeichert, die Pumpenfrequenz ändert sich dadurch nicht.
- Der Befehl startet die Heizung nicht.

Der wirksame Wert steht kurz darauf in `/api/state` unter `soll`. Der Befehl ist mit Hosttests und am Gerät geprüft, im laufenden Heizbetrieb noch nicht.

## Einstellungen: `/api/settings`

`GET /api/settings` ohne Parameter liefert die Konfiguration. Mit Parametern werden Einstellungen geändert; die Antwort enthält immer den Stand nach der Änderung und `ok`. Bei den allgemeinen Parametern bleibt der HTTP-Status 200, ein Fehler zeigt sich nur an `"ok":false`.

| Parameter | Bedeutung |
|---|---|
| `net_mode` | Verbindungsart: 0 Heim-WLAN, 1 Hotspot, 2 Funk aus. Wirkt nach einem Neustart |
| `heiz_modus` | 0 Thermostat, 1 Fest-Hz |
| `regel_sanft` | Sanfte Regelung, `0` oder `1` |
| `not_hz` | Ersatzfrequenz bei Fühlerausfall in 0,1 Hz, innerhalb der eingestellten Pumpengrenzen |
| `pumpe_ml1000_dml` | Pumpenfördermenge in 0,1 ml je 1000 Hübe, Ganzzahl 50 bis 1000 |
| `tank_dichte_g_l` | Dieseldichte in g/l, Ganzzahl 800 bis 900 |
| `tank_quelle`, `tank_waage_id`, `tank_waage`, `tank_tara_g`, `tank_kapazitaet_ml` | Tankkonfiguration, siehe Tank und Verbrauch |
| `regelfuehler` | ID des externen Fühlers, der regeln darf (aus der Liste `fuehler`). Leerer Wert setzt die Wahl zurück |
| `offset` | Korrektur des Sensors im Gerät in 0,1 K |
| `korr_id` und `korr` | Korrektur eines externen Fühlers in 0,1 K, höchstens ±10,0 K; nur zusammen |
| `name_id` und `name` | Eigener Name für einen Fühler; leerer Name stellt den gemeldeten wieder her; nur zusammen |
| `pump_min` und `pump_max` | Pumpengrenzen in 0,1 Hz; nur zusammen, mit `pin` |
| `fan_min` und `fan_max` | Lüftergrenzen in U/min; nur zusammen, mit `pin` |
| `voltage`, `fan_sensor`, `glow_power` | Heizungsparameter aus dem geschützten Menü; nur zusammen, mit `pin` |
| `automatik_aktiv`, `automatik_ein_c`, `automatik_aus_c` | Lokale Heizautomatik; eigener Request ohne andere Parameter, siehe [AUTOMATIK.md](AUTOMATIK.md) |

Die Gemisch- und Heizungswerte stehen hinter der Geräte-PIN. Die Prüfung sitzt in der Firmware, nicht in der Weboberfläche. Fehlt die PIN oder ist sie falsch, wird keiner dieser Werte geändert; die Antwort enthält `pin_ok: false` und in `pin_sperre` die verbleibende Sperrzeit in Sekunden.

Die Antwort enthält unter anderem: `version`, `gebaut`, `partition`, `language`, `language_rev`, `net_mode`, `net_mode_name`, `heiz_modus`, `heiz_modus_name`, `regel_sanft`, `pump_min`, `pump_max`, `not_hz` (jeweils in Hz), die zulässigen Bereiche `pump_grenze_min`, `pump_grenze_max`, `fan_grenze_min`, `fan_grenze_max`, außerdem `fan_min`, `fan_max`, `voltage`, `fan_sensor`, `glow_power`, `pumpe_ml1000`, `tank_dichte_kg_l`, die Tankfelder, die Automatikfelder, `priming`, `priming_max_s`, `uebernahme`, `zeit_quelle`, `rtc`, `regelfuehler`, `offset`, `lokal`, `korr_grenze`, `pin_ok`, `pin_sperre` und die Liste `fuehler` mit `id`, `name`, `t`, `alter`, `regelt` und `korr` je Fühler.

### Sprache: `/api/language`

```sh
curl -X POST -H 'Content-Type: text/plain' --data en http://dieselheizung.local/api/language
```

Der Body ist exakt `de` oder `en`, also genau zwei Zeichen. Die Antwort enthält `ok`, `language` und `language_rev`. Ein ungültiger Body liefert HTTP 400, ein Speicherfehler HTTP 500. Die Wahl gilt gemeinsam für Display und Weboberfläche. `language` und `language_rev` stehen auch in `/api/state` und `/api/settings`, damit Clients einen Wechsel bemerken. Der Sprachwechsel löst keinen Heizungsbefehl aus.

### Geräte-PIN: `/api/pin`

`GET /api/pin?pin=1234` prüft die PIN und antwortet mit `ok`, `ergebnis` (`ok`, `falsch` oder `gesperrt`) und `sperre_s`. Jeder falsche Versuch zählt; nach fünf falschen Versuchen ist die Prüfung 60 Sekunden gesperrt. Die Werks-PIN ist `1688`, wie am Originalbedienteil.

`POST /api/pin` mit dem JSON-Body `{"alt":"1688","neu":"4711"}` ändert die PIN. Die alte PIN muss stimmen, die neue aus genau vier Ziffern bestehen. Die Antwort enthält `ok` und bei Ablehnung `fehler`.

### WLAN: `/api/wifi`

- `GET /api/wifi` liefert `hotspot`, `verbunden`, `ssid` (das gespeicherte Netz), `rssi` sowie `ap_ssid` und `ap_pass`, die Zugangsdaten des Geräte-Hotspots. Diese Antwort enthält also ein Passwort im Klartext.
- `GET /api/wifi/scan` sucht einige Sekunden lang nach Netzen und liefert `netze` mit `ssid`, `rssi` und `offen`. Versteckte Netze fehlen in der Liste.
- `POST /api/wifi/save` mit dem JSON-Body `{"ssid":"…","pass":"…"}` (unter 256 Byte) speichert die Zugangsdaten. Bei Erfolg antwortet das Gerät mit `"ok":true,"neustart":true` und startet etwa 1,2 Sekunden später neu. Während eines C6-Updates kommt HTTP 409.

### MQTT: `/api/mqtt`

- `GET /api/mqtt` liefert `aktiv`, `verbunden`, `uri`, `user` und `rt_topic`. Das Passwort wird nie zurückgegeben.
- `POST /api/mqtt/save` mit dem JSON-Body `{"uri":"mqtt://192.168.1.20:1883","user":"…","pass":"…","rt_topic":"…"}` (unter 384 Byte) speichert den Zugang und verbindet neu. Eine leere `uri` schaltet MQTT ab. Ein leeres `pass` lässt ein bereits gespeichertes Passwort unverändert. `rt_topic` ist ein optionales Topic, von dem das P4 eine Raumtemperatur liest.

Topics und Entitäten beschreibt [HOME_ASSISTANT.md](HOME_ASSISTANT.md).

## Zeitpläne: `/api/zeitplan` und `/api/zeit`

`GET /api/zeitplan` liefert `ok`, `naechster` (nächster Schaltpunkt als Text) und `slots`, eine Liste mit vier Einträgen aus `aktiv`, `tage`, `tage_text`, `ein`, `aus` und `soll`.

Ein Eintrag wird mit Parametern geändert:

```text
/api/zeitplan?i=0&aktiv=1&tage=62&ein=360&aus=450&soll=22
```

- `i` ist der Eintrag, 0 bis 3. Nicht angegebene Werte bleiben erhalten.
- `ein` und `aus` sind Minuten seit Mitternacht (360 ist 06:00 Uhr).
- `tage` ist eine Bitmaske mit Bit 0 für Sonntag bis Bit 6 für Samstag; 62 bedeutet Montag bis Freitag.
- `soll` ist die Solltemperatur von 8 bis 35 °C.

Unplausible Werte werden nicht gespeichert und mit `"ok":false` beantwortet. Liegt die Ausschaltzeit vor der Einschaltzeit, läuft das Zeitfenster über Mitternacht. Ohne gültige Uhrzeit schaltet kein Zeitplan, und während der lokalen Automatik pausieren die Zeitpläne.

`GET /api/zeit?t=<Unix-Sekunden UTC>` stellt die Uhr des P4 und, falls vorhanden, das Uhrenmodul. Das ist für den Hotspot-Betrieb gedacht, in dem kein Zeitserver erreichbar ist; die Weboberfläche ruft es selbst auf. Die Antwort ist `{"ok":true}` oder bei einem unplausiblen Zeitpunkt `{"ok":false}`.

## Tank und Verbrauch

### Objekt `tank` im Zustand

Das Objekt `tank` enthält `gueltig`, `waage`, `quelle`, `waage_frisch`, `start_ok`, `sperre`, `revision`, `brutto_kg`, `kapazitaet_l`, `dichte_kg_l`, `alter_s`, `topic` (das MQTT-Topic für Waagenwerte) und bei bekanntem Vorrat `liter`, `prozent` und das um das Leergewicht korrigierte `netto_kg`.

`gueltig` bezeichnet einen bekannten Vorrat; bei einem veralteten Waagenwert kann er als Verbrauchsschätzung weitergeführt werden. `waage_frisch` bezeichnet eine aktuelle brauchbare Waagenmessung. Nach dem Einschalten braucht der Waagenbetrieb zuerst einen frischen Messwert. `kapazitaet_l` und `prozent` folgen der eingestellten Tankgröße.

| `tank.sperre` | Bedeutung |
|---|---|
| 0 | Keine Tanksperre |
| 1 | Aktuellen Vorrat eintragen |
| 2 | Unter 5 % der eingestellten Tankkapazität |
| 3 | Leergewicht fehlt |
| 4 | Auf erste frische Waagenmessung warten |

`start_ok` auf oberster Ebene berücksichtigt außerdem Bus, Betriebszustand und die Wartungs- und Startverriegelungen. Ein bekannter Tank allein ist keine Startfreigabe. Ein laufender Heizbetrieb wird durch niedrigen Tankstand nicht automatisch gestoppt.

### Objekt `verbrauch` im Zustand

`verbrauch` enthält `l_h` (momentane Rate, `null` ohne Bus), `liter`, `huebe`, `ml_1000` (eingestellte Fördermenge je 1000 Hübe), `luecken_s`, `geschaetzt`, `heizstart_erfasst` und `teilweise`.

`liter` zählt ab dem bestätigten Heizungsstart; `heizstart_erfasst`, `teilweise` und `luecken_s` beschreiben den Erfassungsstand. Die Laufzeit `uptime` ist kein Startzeitpunkt dieses Zählers. Der dauerhafte Tankvorrat und der Zähler des Heizzyklus werden getrennt geführt. Alle Mengen sind Schätzungen aus der gemeldeten Pumpenfrequenz, kein Durchflussmesser.

### Manueller Tankstand: `POST /api/tank`

Lies zuerst die aktuelle `tank.revision` aus `/api/state`. Sende anschließend einen POST mit leerem Body, zum Beispiel:

```text
POST /api/tank?aktion=nachfuellen&liter=10&revision=AKTUELLE_REVISION
```

- `aktion=setzen` ersetzt den aktuellen Tankinhalt. Zulässig sind 0 bis zur eingestellten Kapazität.
- `aktion=nachfuellen` addiert zur bekannten Restmenge. Bei unbekanntem Rest beginnt die Rechnung bei null. Zulässig sind mehr als 0 bis zur Kapazität, ohne dass der Gesamtinhalt die Kapazität überschreitet.

Die Antwort enthält `ok` und die danach gültige `revision`. Erfolgreiche Änderungen erhöhen die dauerhaft gespeicherte Revision. Ein wiederholter oder veralteter Request liefert HTTP 409 und fügt nichts hinzu; so zählt eine doppelt gesendete Nachfüllung nur einmal. Ungültige Werte, Überfüllung, ein nicht leerer Body oder eine aktive Waage als Vorratsquelle liefern HTTP 400. Ein Speicherfehler liefert HTTP 500 und meldet keinen Erfolg.

### Vorratsquelle, Leergewicht und Tankgröße

Die Tankkonfiguration läuft über `/api/settings`:

```text
/api/settings?tank_quelle=0&tank_kapazitaet_ml=5000
/api/settings?tank_quelle=1&tank_tara_g=1300&tank_kapazitaet_ml=20000
/api/settings?tank_quelle=2&tank_waage_id=aabbccddeeff
```

- `tank_quelle` ist 0 für Manuell, 1 für Home Assistant / MQTT und 2 für Direktwaage.
- `tank_waage_id` ist die zwölfstellige MAC-Adresse der gewählten Direktwaage ohne Trennzeichen.
- `tank_tara_g` ist das Leergewicht des Behälters samt allem, was mitgewogen wird, in Gramm, 0 bis 30000. Die Waage liefert brutto, das P4 zieht diesen Wert ab. Es gibt keine Vorgabe: Bis zum ersten Eintrag ist `tank_tara_gueltig` `false`, und mit einer Waage als Quelle bleibt Start gesperrt.
- `tank_kapazitaet_ml` ist die Tankgröße in **ml als Ganzzahl**, 1000 bis 100000. Vorgabe ist 20000 ml.
- `tank_waage` (`0` oder `1`) ist die vereinfachte Form: `0` wählt Manuell, `1` eine Waage. Zusammen mit `tank_quelle` angegeben, müssen beide zueinander passen. Ist bereits eine Direktwaage gewählt, bleibt sie bei `tank_waage=1` erhalten.

Nur angegebene Werte ändern sich; Quelle, Waage, Leergewicht und Tankgröße werden gemeinsam gespeichert. Die Antwort enthält `tank_waage`, `tank_quelle`, `tank_waage_id`, `tank_tara_g`, `tank_tara_gueltig` und `tank_kapazitaet_ml`.

Nach einem Wechsel der Quelle oder der Waage muss ein neuer, dazu passender Messwert eintreffen, bevor der Vorrat wieder als frisch gilt. MQTT-Werte können eine Direktmessung nicht entwerten.

Das Ändern der Tankgröße setzt den Literstand nicht auf voll. Ein plausibler bekannter Literstand bleibt bestehen; ist er größer als die neue Kapazität, muss ein neuer Stand eingetragen werden.

## Direkte Tankwaage: `/api/tankwaage`

Eine Waage kann ihr Gewicht ohne Home Assistant direkt per HTTP an das P4 melden. Die dazu passende [Waagenfirmware](../tankwaage/README.md) ist ein eigenes ESP8266-Projekt; die Schnittstelle kann aber jeder Client bedienen.

### Identität melden und Liste lesen

`GET /api/tankwaage?id=aabbccddeeff&name=Tankwaage` meldet nur die Identität. Die ID ist die zwölfstellige MAC-Adresse ohne Trennzeichen. Der Name umfasst höchstens 23 UTF-8-Bytes. Die Antwort enthält beispielsweise:

```json
{"ok":true,"p4_id":"123abc","ausgewaehlt":true,"uebernommen":false,"intervall_s":10}
```

`p4_id` ist die sechsstellige Gerätekennung des P4, dieselbe wie im MQTT-Topic. `ausgewaehlt` sagt, ob diese Waage am P4 als Vorratsquelle gewählt ist. `intervall_s` ist 10 für die ausgewählte Waage und sonst 30.

Der Client prüft vor jeder Messwertsendung die bei ihm ausdrücklich eingestellte P4-ID und die Auswahl. Ohne Auswahl sendet er nur Identitätsmeldungen im 30-Sekunden-Takt. Ist er ausgewählt, meldet er alle zehn Sekunden einen Messwert oder einen Sensorausfall.

`GET /api/tankwaage` ohne Parameter liefert zusätzlich `waagen`, eine Liste von bis zu vier bekannten Waagen mit `id`, `name`, `alter_s` und `ausgewaehlt`. Diese Liste steht bewusst nicht in `/api/state`.

### Messwert senden

`POST /api/tankwaage`, Content-Type `application/json`, verarbeitet höchstens 256 Byte und ausschließlich ein flaches Objekt mit den Feldern `id`, `name` (optional), `gewicht_kg` und `gueltig`. Andere oder doppelte Felder und verschachtelte Objekte werden abgelehnt.

```json
{"id":"aabbccddeeff","name":"Tankwaage","gewicht_kg":8.671,"gueltig":true}
```

Die Einheit ist **kg brutto**, einschließlich Behälter, im Bereich 0 bis 200. Einen Sensorausfall meldest du ausdrücklich als `"gewicht_kg":null,"gueltig":false`. Ein akzeptierter Ausfall der ausgewählten Waage erhält `ok`, `ausgewaehlt` und `uebernommen` jeweils `true`: Die Meldung wurde verarbeitet, ohne 0 kg zu erfinden. Nicht ausgewählte Waagen erhalten `ausgewaehlt:false,uebernommen:false`; ihr Wert ändert weder Vorrat noch Messalter.

Fehlerhafte Anfragen liefern HTTP 400. Ist die Tankverwaltung gerade belegt, kommt HTTP 503; der Client sendet dann einfach im nächsten Takt wieder.

Eine eigene MQTT-Verbindung der Waage ist von der Auswahl am P4 unabhängig und ersetzt die direkte HTTP-Verbindung nicht.

## Raumfühler: `/api/raumtemp` und `/api/ble`

### Temperatur melden

```text
GET /api/raumtemp?t=21.4&name=Wohnzimmer&id=aabbccddeeff&feuchte=55
```

Der Endpunkt ist bewusst schlicht gehalten. Eine Haussteuerung, ein Skript oder ein eigener Fühler können ihn gleichermaßen bedienen.

- `t` ist die Temperatur in °C, zulässig von -40 bis 60. Ohne gültiges `t` enthält die Antwort `"ok":false` und einen Text in `fehler`.
- `name` ist frei wählbar (höchstens 23 Bytes) und erscheint in der Oberfläche als Quelle.
- `id` ist die beständige Kennung des Melders (höchstens 19 Zeichen), empfohlen ist seine MAC-Adresse. Fehlt sie, dient der Name als Kennung.
- `feuchte` ist optional und rein informativ; sie regelt nichts.

Die Antwort enthält `ok`, `name` (der Name, unter dem das P4 diesen Melder führt, auch wenn er in der Oberfläche umbenannt wurde), `regelt_uns` (dieser Melder ist der eingestellte Regelfühler), `gueltig`, `quelle` und bei gültiger Raumtemperatur `grad` und `alter_s` der aktuell regelnden Quelle. Welcher Melder regelt, entscheidet der eingestellte Regelfühler. Das P4 merkt sich bis zu vier Melder. Ein externer Wert gilt höchstens zehn Minuten.

Es gilt dieselbe Vertrauensgrenze wie für die ganze Schnittstelle: Wer im Netz der Heizung ist, darf Temperaturen melden.

### BLE-Anmeldung

Ein eigener Raumfühler kann bei seiner WLAN-Meldung zusätzlich `&ble=<12 Hexziffern>&key=<32 Hexziffern>` anhängen: seine BLE-Adresse und den AES-Schlüssel seiner verschlüsselten BTHome-v2-Pakete. Die Anmeldung gilt nur zusammen mit einer gültigen Messung und einer `id`. Die Antwort enthält dann `"ble": true` oder `false`. Der Schlüssel wird im Gerät gespeichert und nie zurückgegeben. Es gibt höchstens vier Anmeldungen.

Nach der Anmeldung regeln die BLE-Pakete. Jedes gültige neue Paket (angemeldete Adresse, MIC stimmt, Zähler höher als der letzte) geht wie eine WLAN-Meldung mit der `id` des Fühlers in die Raumtemperatur ein, mit Hundertstelgrad und Feuchte. Ob es regelt, entscheidet auch hier der eingestellte Regelfühler. Kopien, ältere Zähler, falsche Schlüssel und fremde Adressen regeln nie. Der Name aus der WLAN-Anmeldung wird mitgespeichert.

Die Antwort von `/api/raumtemp` enthält für jeden Melder mit `id` zusätzlich:

- `ble_empfang`: `true`, wenn in den letzten 150 Sekunden ein gültiges BLE-Paket dieses Fühlers ankam.
- `wlan_takt_s` (900): wie oft der Fühler im BLE-Betrieb noch per WLAN vorbeischauen soll, für Anzeige und Anmeldung.

Ein Fühler sollte erst nach `"ble_empfang": true` auf BLE umschalten und bei `false` zur WLAN-Meldung zurückkehren.

### Diagnose: `GET /api/ble`

`GET /api/ble` liefert `zustand` (`aus`, `startet`, `bereit`, `scannt`, `fehler`), `fehler`, `regelt` (`true`), `frisch_s` (150), `scan` mit `intervall_ms` und `fenster_ms`, `ereignisse` (alle empfangenen Advertisings angemeldeter Adressen), `fremde` und die Liste `fuehler`. Je Fühler stehen dort `id`, `name`, `ble`, `empfangen`, `meldungen` (neue Zählerstände), `kopien`, `verpasst`, `spruenge` (Zählersprung nach einem Kaltstart des Fühlers), `veraltet`, `mic_fehler`, `format_fehler`, `weitergegeben` (in die Raumtemperatur übernommene Meldungen), `frisch`, `rssi`, `rssi_min`, `rssi_max` und nach dem ersten gültigen Paket `letzte_s`, `zaehler`, `grad`, `feuchte`, `spannung_v` und `akku_schwach` (unter 3,0 V).

Per Bluetooth gekoppelte Fühler haben `gekoppelt: true`. Für sie gelten zusätzlich `status_vor_s` (Sekunden seit der letzten Rückmeldung an den Fühler), `status_fehler` (Fehlversuche in Folge) und `wird_entfernt` (entfernt, die Abmeldung beim Fühler steht noch aus; die Webseite blendet ihn dann aus).

`kopplung` enthält `phase` (`aus`, `sucht`, `verbindet`, `code`, `prueft`, `fertig`, `fehler`) und `rest_s`, in der Phase `code` zusätzlich `code` als Text mit sechs Ziffern, bei `fehler` `text` (deutsch) und bei `fertig` `name`.

Gescannt wird passiv und nur nach angemeldeten Adressen, 120 ms von 160 ms. Nur während der Suche nach einem neuen Fühler ist der Scan offen, höchstens eine Minute. Die Abfrage selbst löst nichts aus.

### Koppeln und entfernen: `POST /api/ble`

Der Rumpf ist genau ein Befehl:

| Rumpf | Wirkung |
|---|---|
| `start` | Suche nach einem Fühler beginnen, der unten „Heizung: Fühler koppeln“ zeigt |
| `ja 123456` | Der angezeigte Code stimmt mit dem des Fühlers überein |
| `nein 123456` | Er stimmt nicht überein |
| `ende` | Kopplung abbrechen oder Ergebnis wegräumen |
| `entfernen <id>` | Fühler sofort aus Regelung und Auswahl nehmen. Ein gekoppelter wird bei seiner nächsten Meldung abgemeldet und dann gelöscht, längstens nach 30 Minuten auch ohne Abmeldung |

Die Antwort ist der Stand wie bei `GET /api/ble` mit `ok`. HTTP 409 heißt, dass dieser Code nicht mehr ansteht oder die `id` unbekannt ist, HTTP 400, dass der Befehl unvollständig oder unbekannt ist. Ob die Suche möglich war, steht in `kopplung`. Der Code gehört zur Antwort, damit eine veraltete Seite keinen neuen bestätigt. Er muss mit der Anzeige des Fühlers verglichen werden; ein Skript, das ihn ungesehen bestätigt, hebelt die Prüfung aus.

Eine PIN verlangt der Endpunkt nicht. Es gilt dieselbe Vertrauensgrenze wie beim Melden von Temperaturen.

## Firmware-Update des P4: `POST /api/ota`

```sh
curl -X POST --data-binary @dieselheizung-fw.bin "http://dieselheizung.local/api/ota?pin=1688"
```

Der Body ist das rohe Firmware-Abbild. Geschrieben wird in die gerade nicht laufende App-Partition; erst nach vollständigem Empfang und bestandener Prüfung wird umgeschaltet. Ein Abbruch mitten im Upload lässt die laufende Firmware unangetastet. Bei Erfolg antwortet das Gerät mit `{"ok":true,"neustart":true}` und startet knapp eine Sekunde später neu. Während des Schreibens ist die Displaybeleuchtung aus.

| Status | Grund |
|---|---|
| 403 | PIN falsch oder gesperrt |
| 400 | Abbild leer, zu groß, ungültig oder Upload abgebrochen |
| 409 | Kein frisch bestätigter Stillstand, Priming aktiv oder Befehle ausstehend |
| 503 | WLAN verbindet sich gerade neu; erneut versuchen |
| 500 | Keine zweite App-Partition, Speicher- oder Schreibfehler |

Diese Fehlerantworten sind Klartext, kein JSON.

## WLAN-Modul C6: `/api/c6` und `/api/c6/ota`

Das WLAN-Modul C6 hat eine eigene Firmware, die getrennt vom P4 aktualisiert wird. Welche Datei dafür freigegeben ist und wie sie entsteht, steht in [c6-wlan](../c6-wlan/README.md).

### Status: `GET /api/c6`

Die Antwort enthält `running`, `target`, `file`, `size`, `sha256`, `supported`, `matched`, `busy`, `phase`, `bytes`, `error` und `result`. `phase` ist `idle`, `upload`, `check`, `begin`, `write`, `end`, `activate`, `restart` oder `failed`. `result` ist `none`, `pending`, `confirmed` oder `failed` für den letzten vermerkten Versuch. `matched` allein bestätigt keinen von diesem P4 durchgeführten Updateversuch. Die Statusabfrage installiert niemals Firmware; einen vorherigen Versuch kann sie anhand der nach dem Neustart tatsächlich gemeldeten Version abschließen.

Zusätzlich enthält die Antwort das Objekt `link` der C6-Überwachung:

- `heartbeat`: Das C6 sendet seit dem Start Lebenszeichen.
- `fault`: Ein Ausfall wurde erkannt. Das P4 startet beim nächsten bestätigten Heizungsstillstand neu.
- `fault_reason`: Grund des Ausfalls, sonst `-`.
- `silent_s`: Sekunden seit dem letzten Lebenszeichen.
- `p4_restarts`: P4-Neustarts in Folge wegen des C6, höchstens 3.
- `last_reason`: Grund des letzten dieser Neustarts, sonst `-`.

Das Objekt `memory` nennt den internen DMA-Speicher des P4 in Byte: `dma_free` (frei), `dma_block` (größtes Stück am Stück) und `dma_min` (Tiefststand seit dem Start).

### Update: `POST /api/c6/ota?pin=…`

Der POST verlangt die Geräte-PIN, eine nach ihrem eigenen Update bereits bestätigte P4-Firmware, einen frisch bestätigten Heizungsstillstand und als Binärbody exakt die freigegebene Datei aus [c6-wlan](../c6-wlan/README.md). Das P4 empfängt die gesamte Datei und prüft Größe und SHA-256, bevor irgendetwas am C6 geschieht. Erst nach der HTTP-Antwort **202** mit `{"ok":true,"reboot":true}` beginnt die Übertragung zum C6. 202 ist eine Annahme, keine Erfolgsmeldung.

Abweisungen liefern JSON `{"ok":false,"error":"…"}`:

| `error` | Status | Grund |
|---|---|---|
| `pin` | 403 | PIN falsch oder gesperrt |
| `standstill` | 409 | Kein frisch bestätigter Heizungsstillstand |
| `p4_probe` | 409 | Die P4-Firmware ist nach ihrem eigenen Update noch nicht bestätigt |
| `busy` | 503 | WLAN oder ein anderes Update ist gerade beschäftigt |
| `memory` | 503 | Zu wenig Speicher |
| `image` | 400 | Falsche Größe oder falsche Prüfsumme |
| `upload` | 400 | Upload abgebrochen oder zu langsam (Grenze 180 Sekunden) |
| `version` | 400 | Die laufende C6-Version ist unbekannt oder wird als Ausgangsstand nicht unterstützt |

Nach begonnener Übertragung zum C6 folgt immer ein Neustart des P4, auch bei einem Fehler. Bis dahin bleiben neue Heizungsstarts gesperrt, und WLAN sowie direkt verbundene Fühler sind kurz getrennt. Ein Netzwerkabbruch ist deshalb kein Beleg für Erfolg oder für unveränderte Firmware. Wiederhole den Upload nicht automatisch: Prüfe nach der Wiederverbindung `result` und die tatsächliche Version in `running`. Bootloader und Partitionstabelle des C6 werden nie hochgeladen. Startet das C6 nach einem fehlgeschlagenen Update nicht mehr, kann ein Kabelzugriff am Gerät nötig sein.

## Diagnose: `/api/log`

- `GET /api/log` liefert die letzten Logzeilen: `{"stand":…,"ab":…,"zeilen":["…"]}`. Gepuffert werden bis zu 400 Zeilen.
- `GET /api/log?was=frames` liefert den Busmitschnitt: `frames` ist eine Liste aus `t` (Zeitstempel), `tx` (`true` für gesendete Frames) und `b` (Bytes als Hex-Text). Gepuffert werden bis zu 1200 Frames.
- `GET /api/log?was=vorher` liefert die letzten Logzeilen **vor** dem letzten Neustart, bis zu 64 auf je höchstens 119 Byte gekürzt, im selben Format wie `/api/log`. Das klappt nach einem Neustart durch die Software, einen Watchdog oder einen Absturz, nicht nach einem Stromausfall. Dann ist die Liste in der Regel leer. Hat die C6-Überwachung einen Ausfall erkannt, endet die Aufzeichnung dort, damit Folgemeldungen die Ursache nicht verdrängen.
- `seit=<Nummer>` liefert nur Einträge ab dieser fortlaufenden Nummer. Übergib dafür den Wert `stand` der letzten Antwort. `ab` nennt die Nummer des ersten gelieferten Eintrags; ist sie größer als das angefragte `seit`, sind dazwischen Einträge aus dem Puffer gefallen.

Die Puffer von `/api/log` und `was=frames` liegen im Arbeitsspeicher und sind nach einem Neustart leer. Auf jeder Seite der Weboberfläche öffnet **?** eine Hilfe zur aktuellen Ansicht.

## English

The controller (P4) runs a web server on port 80 that serves the embedded web UI and a JSON API. The same API is used by a separate, unpublished companion app. Base address: the device IP, `http://dieselheizung.local` if mDNS works, or `http://192.168.4.1` in hotspot mode.

**The HTTP API has no authentication.** Anyone on the same network can read the state and send commands, including starting and stopping the heater. Only a few functions additionally require the four-digit device PIN (factory default `1688`): mixture and heater parameters, writing parameters to the heater, and both firmware updates. Use a trusted network and never expose port 80 to the internet.

JSON field names, query parameters and commands are German and stay German regardless of the selected UI language. `run_text` and `error_text` are always German; clients should localize the numeric state and error codes themselves and keep user-defined sensor names unchanged.

| Interface | Purpose |
|---|---|
| `GET /` | Embedded web UI |
| `GET /api/state` | Live state including consumption and tank data |
| `/ws` | The same state JSON pushed over WebSocket about every 500 ms |
| `GET /api/cmd?c=…` | Commands: `start`, `stop`, `soll_up`, `soll_down`, `soll&v=…`, `prime_on`, `prime_off`, `uebernehmen&pin=…`, `reboot` |
| `GET /api/settings` | Read configuration and firmware version; change settings with query parameters |
| `POST /api/language` | Select UI language; body exactly `de` or `en`, `text/plain` |
| `GET /api/zeitplan` | Read the four weekly schedules; change one with `i`, `aktiv`, `tage`, `ein`, `aus`, `soll` |
| `GET /api/zeit?t=…` | Set the clock (Unix seconds, UTC) |
| `POST /api/tank?aktion=…&liter=…&revision=…` | Set the manual tank level (`setzen`) or add a refill (`nachfuellen`); empty body |
| `GET /api/tankwaage` | List known direct scales, or announce a scale identity with `id` and `name` |
| `POST /api/tankwaage` | Gross weight or explicit sensor failure from a direct scale, flat JSON, max. 256 bytes |
| `GET /api/raumtemp?t=…` | Report a room temperature (`name`, `id`, `feuchte` optional; `ble` and `key` register a BLE sensor) |
| `GET /api/ble` | Diagnostics of BLE reception from room sensors, pairing state |
| `POST /api/ble` | Pair and remove Bluetooth sensors; body is one command as `text/plain` |
| `GET /api/wifi`, `GET /api/wifi/scan`, `POST /api/wifi/save` | Wi-Fi status, scan, save credentials (device reboots) |
| `GET /api/mqtt`, `POST /api/mqtt/save` | Show and save MQTT access; the password is never returned |
| `GET /api/pin?pin=…`, `POST /api/pin` | Check and change the device PIN; five wrong attempts lock it for 60 s |
| `POST /api/ota?pin=…` | Update the P4 firmware; raw binary body |
| `GET /api/c6` | Wi-Fi module (C6) status: running version, target image, last update attempt, link watchdog, free internal DMA memory of the P4 |
| `POST /api/c6/ota?pin=…` | Update the C6 firmware with exactly the approved image; raw binary body |
| `GET /api/log`, `GET /api/log?was=frames` | Buffered log lines and bus capture; `seit=<n>` returns only newer entries. `was=vorher` returns the last log lines from before the last restart (not after a power loss) |

Key rules:

- Heater values in `/api/state` are only current while `bus_ok` is `true`. With `bus_ok: false`, treat heater telemetry and heater state as unknown even though the numeric fields are still present. Room sensors, the internal SHT (`intern_temp`, `intern_feuchte`, `null` when stale) and targets have independent validity.
- `/api/cmd` always answers `{"ok":true}` or `{"ok":false}` with HTTP 200. `ok:true` means accepted and queued, not executed; read the effective state from `/api/state`. `stop` is always possible and disables local automatic heating. While local automatic heating is active, `start`, `soll_up`, `soll_down`, `soll` and `prime_on` are rejected.
- `GET /api/cmd?c=soll&v=21` sets a fixed target temperature. `v` is a whole number from 8 to 35; `21.0` and `21,0` are accepted, half degrees, signs, spaces and text are rejected without rounding. It does not start the heater and does not change the pump frequency in fixed-Hz mode. This command is verified by host tests and on the device, not yet while the heater is running.
- Priming (`prime_on`) pumps fuel without ignition, only in confirmed standby, and stops by itself after 30 seconds at the latest.
- Automatic-heating settings (`automatik_aktiv`, `automatik_ein_c`, `automatik_aus_c`) need a request of their own and return 400, 409 or 500 on failure, see [AUTOMATIK.md](AUTOMATIK.md). Other settings keep HTTP 200 and report failure only as `"ok":false`.
- Tank: `tank.sperre` is 0 none, 1 enter current stock, 2 below 5 % of capacity, 3 tare missing, 4 waiting for first fresh scale reading. Top-level `start_ok` also covers bus, run state and maintenance interlocks. Low fuel never stops a running heater. Manual changes need the current `tank.revision`; a repeated or outdated request returns 409 and adds nothing, invalid values or an active scale source return 400.
- Tank source via `/api/settings`: `tank_quelle` 0 manual, 1 Home Assistant / MQTT, 2 direct scale (`tank_waage_id` is its 12-digit MAC). `tank_tara_g` is the empty weight in grams (0 to 30000), `tank_kapazitaet_ml` the capacity in ml (1000 to 100000, default 20000). Scales always report gross weight in kg; the P4 subtracts the tare.
- Direct scale: report a sensor failure explicitly as `"gewicht_kg":null,"gueltig":false`. Bad requests return 400, a temporarily busy tank manager 503.
- BLE room sensors register their address and AES key through `/api/raumtemp` (max. four). Valid new BTHome v2 packets then feed the room temperature; a sensor should switch to BLE only after the reply reports `"ble_empfang": true`.
- Pairing a Bluetooth sensor via `POST /api/ble`: `start`, then poll `GET /api/ble` until `kopplung.phase` is `code`, compare `kopplung.code` with the sensor's display and answer `ja <code>` or `nein <code>`. `ende` cancels, `entfernen <id>` removes a sensor. 409 means the code is no longer pending or the id is unknown, 400 an invalid command.
- C6 update: HTTP 202 means accepted, not successful. Rejections carry `error`: `pin` (403), `standstill` or `p4_probe` (409), `busy` or `memory` (503), `image`, `upload` or `version` (400). Once the transfer to the C6 has begun, the P4 always reboots. Do not retry automatically after a network drop; check `result` and `running` first. See [c6-wlan](../c6-wlan/README.md).

Wiring and setup are described in [NACHBAU.md](NACHBAU.md), operation in [BEDIENUNG.md](BEDIENUNG.md), MQTT in [HOME_ASSISTANT.md](HOME_ASSISTANT.md).
