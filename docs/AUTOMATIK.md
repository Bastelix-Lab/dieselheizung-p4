# Lokale Heizautomatik / Local automatic heating

Die lokale Heizautomatik schaltet die Heizung nach zwei Temperaturgrenzen selbst ein und aus. Sie läuft vollständig im Bedienteil (P4) und braucht weder Home Assistant noch eine Internetverbindung.

## Bedienung

Auf dem Display liegt die Seite **Heizautomatik** vor den Zeitplänen. In der Weboberfläche steht sie unter Einstellungen → **Heizung** → **Automatisches Heizen**. Änderungen sind zunächst ein Entwurf. Auf dem Display übernimmt sie **Sichern**, und **Verwerfen** lädt wieder den aktuellen Stand; in der Weboberfläche speichert **Automatik speichern**. Beide Oberflächen gibt es auf Deutsch und Englisch.

- Vorgabe: Automatik **aus**, Einschalten bei oder unter **12 °C**, Ausschalten bei oder über **15 °C**.
- Beide Grenzen sind in ganzen Grad zwischen **8 und 35 °C** einstellbar. Die Einschaltgrenze muss mindestens 1 °C unter der Ausschaltgrenze liegen.
- Wähle zuerst die Betriebsart Thermostat. Fest-Hz und lokale Automatik können nicht gleichzeitig aktiv sein.
- Während die lokale Automatik führt, ist die Ausschaltgrenze zugleich der Sollwert der Temperatur- und Leistungsregelung. Die sanfte Regelung bleibt wählbar. Die Hauptseite zeigt die Automatikgrenzen; ihre Sollwerttasten und Start sind dann gesperrt.
- Unterhalb der Einschaltgrenze startet die Automatik erst nach Ablauf der Pause und mit allen Startfreigaben. Im Bereich zwischen den Grenzen bleibt die Heizung im jeweiligen Zustand.
- Die Mindestlaufzeit beträgt **zehn Minuten ab erstmals bestätigtem „Läuft“**. Ein temperaturbedingter Stopp erfolgt bei erreichter Ausschaltgrenze erst danach. Die Start- und Zündphase wird von der Temperaturautomatik nicht abgebrochen. Die Temperatur kann deshalb über die Ausschaltgrenze steigen.
- Nach dem Stopp läuft die Heizung vollständig nach. Anschließend müssen **zehn Minuten ab bestätigtem Aus/Standby** verstreichen. Auch nach einem Neustart des P4 oder nach erneutem Aktivieren beginnt im Stillstand diese Pause.

**Stopp** auf dem Display, in der Weboberfläche, in einer App oder aus Home Assistant beendet den Betrieb kontrolliert und deaktiviert die lokale Automatik dauerhaft. Lässt sich die Deaktivierung nicht speichern, bleibt eine Startsperre gesetzt, das Speichern wird nach 30 Sekunden erneut versucht und der Fehler steht im Log. Eine bewusste neue Aktivierung wird dadurch nicht überschrieben.

Nur die **Heizungssteuerung** auf „Manuell / Home Assistant“ umzustellen deaktiviert die Automatik, sendet aber keinen Stoppbefehl. Um einen laufenden Heizbetrieb zu beenden, benutze **Stopp**.

## Startfreigaben, Fehler und Stromausfall

Die aktivierte Automatik wird gespeichert und darf nach einem Stromausfall wieder übernehmen. Sie benötigt frische, gültige Daten zu Raumtemperatur, Heizungsbus und Tankvorrat. Eine laufende Heizung wird über ihren gemeldeten Zustand übernommen; im Nachlauf wartet das P4 auf den vollständigen Stillstand.

Neue Starts bleiben bei unbekanntem Vorrat oder bei **weniger als 5 %** gesperrt. Eine Tankwarnung allein stoppt den laufenden Heizbetrieb nicht. Ohne gültige Raumtemperatur erfolgt kein neuer Start; eine bereits laufende Heizung arbeitet mit der eingestellten Ersatzfrequenz weiter. Auch Wartung, ein laufendes Update und Priming sperren neue Starts.

Ein nicht bestätigter Start (20 Sekunden), ein Heizungsfehler oder das unerwartete Ende eines beobachteten Heizzyklus sperren weitere automatische Starts. Geht der Bus während eines Startversuchs verloren, folgen ebenfalls keine blinden neuen Startversuche. Prüfe die Ursache und schalte die Automatik danach bewusst aus und wieder ein. Diese Fehlersperre wird nicht dauerhaft gespeichert: Nach einem Neustart des P4 gelten wieder die aktuellen Freigaben und die zehnminütige Pause. Zündwiederholungen, die die Heizung selbst ausführt, sind keine neuen Startbefehle des P4.

Die Zeitmessung verwendet die Laufzeit des P4, nicht die Uhrzeit. Die Automatik braucht deshalb weder Home Assistant noch einen Zeitserver. Für den Betrieb ohne Home Assistant muss der Regelfühler eingebaut sein oder direkt an das P4 melden; eine Raumtemperatur, die ausschließlich über Home Assistant kommt, bleibt von Home Assistant abhängig. Der Tankvorrat kann manuell oder von einer Waage geführt werden.

## Zusammenarbeit mit Home Assistant und Zeitplänen

Es gibt genau eine führende Steuerung:

- **Automatik aus:** Manuelle Bedienung, App, Zeitpläne des P4 und optional Home Assistant/MQTT stehen zur Verfügung.
- **Lokale Automatik ein:** Das P4 entscheidet über Start und Stopp nach Temperatur. Start-, Sollwert-, Hz- und Priming-Befehle anderer Bedienwege werden abgelehnt. Die Zeitpläne des P4 pausieren, und noch offene Abschaltzeiten werden verworfen. Nach dem Deaktivieren wird kein bereits verstrichener Planstart nachgeholt.
- Ein externer oder manueller **Stopp bleibt immer möglich** und deaktiviert die lokale Automatik. Zum normalen Stoppen wird niemals das Netzteil der Heizung abgeschaltet.

Deaktiviere eine vorhandene Temperaturautomation in Home Assistant, wenn das P4 lokal regelt: Ihr Stoppbefehl würde die lokale Automatik ausschalten. MQTT muss für die lokale Regelung nicht eingerichtet sein. Die Einrichtung von Home Assistant steht in [HOME_ASSISTANT.md](HOME_ASSISTANT.md).

## Schnittstelle

`GET /api/settings` liefert `automatik_aktiv`, `automatik_ein_c` und `automatik_aus_c`. Änderungen benötigen einen eigenen Request, zum Beispiel:

```text
/api/settings?automatik_aktiv=1&automatik_ein_c=12&automatik_aus_c=15
```

Nur diese drei Parameter dürfen darin vorkommen, keine Duplikate und keine anderen Einstellungen. Teiländerungen sind möglich. `automatik_aktiv` ist `0` oder `1`, die Grenzen sind ganze Zahlen ohne Vorzeichen.

| Status | Grund |
|---|---|
| 200 | Gespeichert, oder die Werte waren bereits so eingestellt |
| 400 | Ungültige Werte, fremde oder doppelte Parameter |
| 409 | Unpassende Betriebsart (Fest-Hz), oder die Konfiguration wird gerade an anderer Stelle geändert |
| 500 | Speicherfehler |

Die Einstellung wird erst wirksam, wenn sie erfolgreich gespeichert ist. Bei einem Fehler bleibt der bisherige Stand vollständig erhalten.

Der Zustand in `/api/state` und `/ws` enthält `automatik_aktiv`, `automatik_status` und `automatik_rest_s`, die Restzeit der Mindestlaufzeit oder der Mindestpause in Sekunden.

| `automatik_status` | Bedeutung |
|---|---|
| 0 | Aus |
| 1 | Daten fehlen (Temperatur oder Heizungsbus) |
| 2 | Bereit, Start an der Einschaltgrenze |
| 3 | Heizt oder startet |
| 4 | Mindestlaufzeit |
| 5 | Nachlauf |
| 6 | Mindestpause |
| 7 | Start wegen Tankvorrat gesperrt |
| 8 | Fehlersperre |
| 9 | Wartung oder Priming |

Über MQTT gibt es keine eigene Entität und kein eigenes Topic für die lokale Automatik. Die übrige Schnittstelle beschreibt [API.md](API.md), die allgemeine Bedienung [BEDIENUNG.md](BEDIENUNG.md). Auf jeder Seite öffnet **?** eine Hilfe zur aktuellen Ansicht.

## English

Local automatic heating switches the heater on and off between two temperature thresholds. It runs entirely on the controller (P4) and needs neither Home Assistant nor the internet. JSON field names and parameters are German.

**Operation.** The **Automatic heating** display page comes before the schedules. In the web UI it is under Settings → Heater → Automatic heating. Default: disabled, start at or below 12 °C, stop at or above 15 °C. Both thresholds support whole degrees from 8 to 35 °C, with at least 1 °C between them. Changes are a draft until saved. Thermostat mode is required; fixed-Hz operation and local automation cannot be active together.

**Behaviour.** The upper threshold also becomes the target of the temperature and output control. A temperature stop waits ten minutes from confirmed Running, and ignition is never interrupted by the temperature decision, so the temperature may exceed the upper threshold. After a complete cooldown, ten minutes of confirmed standby must pass before the next start. Booting or re-enabling in standby also starts this pause. Between the thresholds the heater keeps its current state.

**Start conditions and power loss.** The enabled configuration survives power loss. Fresh room temperature, bus and fuel data are required. Below 5 % fuel or with unknown stock, new starts are blocked; low stock alone does not stop an existing run. Without a valid room temperature an idle heater does not start and a running heater continues at the configured fallback frequency. Maintenance, updates and priming block new starts as well. Timing uses elapsed device time, so no valid wall clock is needed.

**Faults.** An unconfirmed start (20 seconds), a heater fault or an unexpected end of an observed heating cycle latches out further automatic starts. Check the cause, then deliberately switch automation off and on again. The latch is not stored permanently; after a reboot the normal checks and the standby pause apply.

**Stop and other controls.** Stop from the display, web UI, an app or Home Assistant always works, shuts down in a controlled way and disables local automation. Merely switching the control mode back to manual disables automation without stopping a running heater. While local automation is active, other start, target, Hz and priming commands are rejected and the P4 schedules pause; missed schedule starts are not replayed afterwards. Disable competing Home Assistant temperature automations, because their stop command would switch local automation off.

**API.** `GET /api/settings` returns `automatik_aktiv`, `automatik_ein_c` and `automatik_aus_c`. Change them in a request of their own, for example `/api/settings?automatik_aktiv=1&automatik_ein_c=12&automatik_aus_c=15`; no other or duplicate parameters are allowed. Invalid values return HTTP 400, an unsuitable mode or a concurrent configuration change 409, a storage failure 500. Nothing changes unless saving succeeds. `/api/state` and `/ws` carry `automatik_aktiv`, `automatik_status` and `automatik_rest_s`. Status: 0 off, 1 data missing, 2 ready, 3 heating or starting, 4 minimum run time, 5 cooldown, 6 minimum pause, 7 blocked by fuel stock, 8 fault latch, 9 maintenance or priming. There is no dedicated MQTT entity for local automation.

The **?** button on every page opens help for the current view.
