# Home Assistant und MQTT

Das Bedienteil (P4) kann sich per MQTT mit Home Assistant verbinden. MQTT ist optional: Ohne Broker bleiben Display, Weboberfläche, direkt angebundene Fühler, Zeitpläne und die lokale Heizautomatik voll nutzbar.

## Einrichtung

1. Öffne die Weboberfläche des P4 und dort Einstellungen → **Verbindung** → **MQTT / Home Assistant**.
2. Trage die Adresse deines Brokers ein, zum Beispiel `mqtt://192.168.1.20:1883`, und falls nötig Benutzer und Passwort. Das Feld für das Raumtemperatur-Topic ist optional.
3. Wähle **MQTT speichern**.

Die Zugangsdaten werden im Gerät gespeichert; das Passwort wird nie wieder angezeigt oder ausgegeben. Ein leeres Passwortfeld lässt ein gespeichertes Passwort unverändert. Leerst du das Broker-Feld und speicherst, ist MQTT abgeschaltet. Ohne Broker-Adresse baut das P4 keine MQTT-Verbindung auf.

Ist in Home Assistant die MQTT-Integration aktiv, erscheinen die Entitäten von selbst über Discovery. Sie hängen am Gerät **Dieselheizung** mit dem Hersteller **Bastelix-Lab**; denselben Namen trägt die Discovery-Herkunft (`origin.name`).

Die übrige Einrichtung des Geräts steht in [NACHBAU.md](NACHBAU.md), die Bedienung in [BEDIENUNG.md](BEDIENUNG.md).

## Entitäten

| Entität | Art | Inhalt |
|---|---|---|
| Heizung | climate | Betriebsarten `heat` und `off`, Solltemperatur 8 bis 35 °C in ganzen Grad, aktuelle Raumtemperatur, Aktion |
| Betriebsart | select | `Thermostat` oder `Fest-Hz` |
| Pumpe Sollfrequenz | number | Pumpenfrequenz für den Fest-Hz-Betrieb in 0,1-Hz-Schritten innerhalb der eingestellten Pumpengrenzen |
| Heizungs-Bus | binary_sensor | Verbindung zur Heizung (Diagnose) |
| Zustand | sensor | Betriebszustand als Text |
| Wärmetauscher | sensor | Temperatur in °C |
| Pumpe | sensor | Pumpenfrequenz in Hz |
| Lüfter | sensor | Drehzahl in U/min |
| Spannung | sensor | Versorgungsspannung in V (Diagnose) |
| Fehlercode, Fehler | sensor | Fehlercode wie am Originaldisplay und Klartext |
| Dieselverbrauch geschätzt | sensor | Momentaner Verbrauch in L/h |
| Diesel seit Heizungsstart geschätzt | sensor | Menge des aktuellen oder letzten Heizzyklus in L |
| Tankinhalt geschätzt, Tankfüllstand geschätzt | sensor | Vorrat in L und in % |
| Interner SHT Temperatur, Interner SHT Luftfeuchte | sensor | Sensor im Gerät, siehe unten |

Der Raumfühler erscheint als eigenes, mit der Heizung verknüpftes Gerät **Raumfühler Dieselheizung** mit **Temperatur** und **Quelle**. **Luftfeuchte** kommt hinzu, sobald ein Fühler erstmals eine Feuchte gemeldet hat. **Akku** (Spannung in V) und **Akku schwach** (unter 3,0 V) kommen hinzu, sobald der regelnde Bluetooth-Fühler am Akku seine Spannung gemeldet hat. Damit lässt sich in Home Assistant eine eigene Warnung bauen. Am USB-Kabel oder bei einem WLAN-Fühler gibt es diese Werte nicht.

Die Klima-Entität ist nur verfügbar, wenn das P4 online ist **und** die Heizung auf dem Bus antwortet. Die Raum- und SHT-Sensoren haben ihre eigene Verfügbarkeit und bleiben auch bei stillem Bus nutzbar.

Tank- und Verbrauchswerte sind Schätzungen aus der Pumpenfrequenz und ersetzen keine direkte Füllstandsmessung. „Diesel seit Heizungsstart geschätzt“ ist bewusst kein Langzeitzähler: Der Wert beginnt mit jedem bestätigten Heizungsstart neu. Der zugehörige Discovery-Schlüssel lautet `diesel_seit_start`.

## Starten, Stoppen und Sollwert aus Automationen

Start, Stopp und Solltemperatur sind Teil der Firmware. Wähle in einer Automation die Klima-Entität des P4 und verwende die Aktion `climate.set_hvac_mode` mit `hvac_mode: heat` zum Starten und `hvac_mode: off` für einen geordneten Stopp. `climate.set_temperature` überträgt die Solltemperatur. Die tatsächliche Entitäts-ID vergibt Home Assistant, und sie kann dort umbenannt sein; errate sie nicht aus dem Gerätenamen. Die [Klima-Dokumentation von Home Assistant](https://www.home-assistant.io/integrations/climate/) beschreibt die Aktionen, die [Dokumentation zu MQTT-Klimageräten](https://www.home-assistant.io/integrations/climate.mqtt/) die zugrunde liegenden Topics.

Die Automation legt fest, **wann** geheizt wird, zum Beispiel nach Zeit, Anwesenheit oder Raumtemperatur mit getrennten Ein- und Ausschaltschwellen. Währenddessen regelt das P4 die Leistung weiter nach seiner eingestellten Betriebsart und führt Start und Nachlauf aus. Schalte niemals das Netzteil ab, um die Heizung zu stoppen. Wenn ausschließlich Home Assistant die Zeiten bestimmen soll, lass die Zeitpläne des P4 deaktiviert. Die lokale Bedienung bleibt immer verfügbar.

Startbefehle laufen durch dieselben Freigaben wie am Display und in der Weboberfläche: aktueller Buszustand, zulässiger Betriebszustand und bekannter Tankvorrat einschließlich der 5-%-Startsperre. Ein Befehl aus Home Assistant umgeht diese Sperren nicht. Ein abgelehnter Befehl wird über MQTT nicht eigens gemeldet; du erkennst ihn daran, dass sich der Zustand nicht ändert.

Ist die [lokale Heizautomatik](AUTOMATIK.md) des P4 aktiv, werden Start, Sollwert und Pumpenfrequenz aus Home Assistant abgelehnt. Ein Stopp bleibt möglich und schaltet die lokale Automatik aus. Deaktiviere deshalb eine eigene Temperaturautomation in Home Assistant, wenn das P4 lokal regeln soll.

Ein Ausfall von Home Assistant oder MQTT löst allein weder Start noch Stopp aus; die lokale Regelung und die eingestellten Ersatzwerte bleiben zuständig. Eine ausgeschaltete Heizung wird bei ausgefallenem Home Assistant von dessen Automation nicht gestartet. Soll auch dann ein Frostschutz anlaufen, brauchst du dafür eine lokale Regel, zum Beispiel die lokale Heizautomatik; sie wird nicht stillschweigend aktiviert.

## MQTT-Topics

Die Basis lautet `dieselheizung/<Kennung>`. Die Kennung besteht aus sechs Hexziffern der Geräteadresse, sodass mehrere Geräte denselben Broker nutzen können. Im Folgenden steht `<Basis>` dafür.

| Topic | Richtung | Inhalt |
|---|---|---|
| `<Basis>/status` | P4 sendet | `online` oder `offline`, retain; `offline` auch als Last Will |
| `<Basis>/state` | P4 sendet | Zustands-JSON, etwa alle drei Sekunden, ohne retain |
| `<Basis>/cmd/mode` | P4 empfängt | `heat` startet, `off` stoppt |
| `<Basis>/cmd/soll` | P4 empfängt | Solltemperatur in ganzen °C, 8 bis 35 |
| `<Basis>/cmd/hz` | P4 empfängt | Pumpenfrequenz für den Fest-Hz-Betrieb in Hz, zum Beispiel `2.5` |
| `<Basis>/cmd/heiz_modus` | P4 empfängt | `Fest-Hz` oder `Thermostat` |
| `<Basis>/tank/gewicht_kg` | P4 empfängt | Bruttogewicht des Tanks in kg, siehe Tankwaage |
| frei wählbares Topic | P4 empfängt | Raumtemperatur als nackte Zahl oder JSON mit `temperature`; einzutragen im Feld für das Raumtemperatur-Topic |
| `homeassistant/…/config` | P4 sendet | Discovery, retain |

Sende eigene Befehle immer mit `retain: false`, damit kein alter Startbefehl beim Wiederverbinden erneut zugestellt wird.

Das Zustands-JSON enthält `mode`, `action`, `modus`, `run_text`, `ist`, `soll`, `temp_ok`, `temp_quelle`, `feuchte` (sobald gemeldet), `raum_akku_v` und `raum_akku_schwach` (Akku des regelnden Bluetooth-Fühlers, sobald gemeldet), `soll_hz`, `regel_hz`, `pump_hz`, `fest_hz`, `sanft`, `notbetrieb`, `hx_temp`, `fan_rpm`, `voltage`, `error`, `fehler_text`, `verbrauch_l_h`, `verbrauch_liter`, `verbrauch_teilweise`, `pumpenmenge_ml_1000`, `tank_liter`, `tank_prozent`, `tank_kapazitaet_l`, `tank_start_ok`, `start_ok`, `bus_ok`, `intern_temp`, `intern_feuchte` und `rssi`.

Antwortet die Heizung nicht auf dem Bus (`bus_ok: false`), sind `mode`, `action`, `pump_hz`, `hx_temp`, `fan_rpm`, `voltage`, `error` und `fehler_text` `null`, und `run_text` lautet „Status unbekannt“. Bei unbekanntem Tankvorrat sind `tank_liter` und `tank_prozent` `null`.

Die HTTP-Schnittstelle des P4 beschreibt [API.md](API.md).

## Tankwaage über Home Assistant

Hast du bereits eine Waage in Home Assistant, kann eine Automation ihr Gewicht an das P4 weiterreichen. Eine vorhandene Waage mit anderer Firmware kann ihr Gewicht auf diesem Weg per MQTT melden. Die [Beispielautomation](../home-assistant/tankwaage-zum-p4.yaml) sendet das **Bruttogewicht in kg**, einschließlich Behälter und Aufbauten. Das P4 zieht das eingestellte Leergewicht selbst ab.

So passt du sie an:

1. Ersetze `sensor.deine_tankwaage_gewicht` an allen Stellen durch deine eigene Waagen-Entität. Der Name im Beispiel ist nur ein Platzhalter.
2. Ersetze `dieselheizung/DEINE_GERAETE_ID/tank/gewicht_kg` durch das Topic deines Geräts. Du findest es im Feld `tank.topic` von `/api/state`; die Weboberfläche zeigt es bei gewählter MQTT-Quelle im Tankstatus an.
3. Stelle sicher, dass die Entität kg meldet. Die Beispielautomation sendet sonst bewusst `unavailable`. Ziehe das Leergewicht nicht zusätzlich in Home Assistant ab.
4. Wähle am P4 unter Einstellungen → **Tank & Verbrauch** → **Tank und Waage** die **Vorratsquelle** „Home Assistant / MQTT“, trage das **Leergewicht des Behälters (kg)** ein und wähle **Tankkonfiguration speichern**. Wiege dafür deinen leeren Behälter samt allem, was mitgewogen wird. Eine Vorgabe gibt es nicht, ohne Leergewicht bleibt Start gesperrt.

Die Beispielautomation sendet bei jeder Änderung, einmal je Minute und beim Start von Home Assistant. `retain: false` muss gesetzt bleiben: Vom Broker zurückgespielte Retain-Werte akzeptiert das P4 nicht als frische Messung. Zulässig sind 0 bis 200 kg; alles andere, auch `unavailable`, gilt als Sensorausfall.

Für den Betrieb wichtig:

- Nach drei Minuten ohne neue Messung zeigt das P4 eine Warnung und schätzt den Vorrat aus dem letzten gültigen Stand und der Pumpenfrequenz weiter. Eine bereits bestehende Reservesperre wird durch einen Sensorausfall nicht aufgehoben.
- Nach einem Neustart des P4 braucht der Waagenbetrieb zuerst einen frischen, plausiblen Wert. Ohne gültiges Leergewicht gibt ein Waagenwert keinen Start frei.
- Auch nach einer Änderung von Leergewicht oder Dieseldichte muss eine frische Messung eintreffen, die zur neuen Einstellung passt. Ein unter der alten Einstellung ermittelter Stand gibt keinen Start frei.
- Unter **5 % der Tankgröße** und bei unbekanntem Vorrat sind neue Starts und Priming gesperrt, auch über MQTT. Ein laufender Heizbetrieb wird deswegen nicht gestoppt.

Tankgröße (1 bis 100 l, Vorgabe 20 l), manuelle Nachfüllung, Verbrauchszähler und Restlaufzeit sind in [BEDIENUNG.md](BEDIENUNG.md) beschrieben.

### Eigenständige Waage mit eigenem MQTT

Die [ESP8266-/HX711-Waage](../tankwaage/README.md) dieses Projekts braucht keine Weiterleitung durch Home Assistant: Sie sendet direkt per HTTP an das ausgewählte P4 (Vorratsquelle „Direktwaage“). Zusätzlich kann sie selbst MQTT und Home Assistant bedienen.

- Broker und Anmeldung sind auf der Waage optional einstellbar; ohne diese Einstellung baut sie keine MQTT-Verbindung auf. Ihre Discovery-Entitäten tragen ebenfalls Hersteller und Herkunft **Bastelix-Lab**.
- Die eigene Übertragung an Home Assistant hängt nicht davon ab, ob die Waage am P4 ausgewählt ist. Das Gewicht bleibt brutto in kg; den Behälter zieht das P4 ab.
- Für beide Wege zugleich verbindest du die Waage mit deinem WLAN und stellst die Adresse des P4 im lokalen Netz ein. Das eingestellte WLAN hat Vorrang: Ist das P4 ausgeschaltet, liefert die Waage ihre Daten weiter an MQTT. Ist das ausgewählte P4 erreichbar, sendet sie parallel direkt dorthin.
- Ohne eigenes WLAN oder nach einem begrenzten erfolglosen Verbindungsversuch versucht die Waage den Hotspot des P4 und verwendet dessen Gateway als direktes Ziel. Später versucht sie wieder das eigene WLAN. Der Hotspot des P4 bietet keine Route zu einem Broker in deinem Netz; MQTT kann dort ausfallen, während die direkte Übertragung läuft.
- Die Kennung des P4 und die ausdrückliche Auswahl der Waage werden auch nach einem Netzwechsel geprüft.

Für eine am P4 ausgewählte Direktwaage brauchst du die Weiterleitungsautomation oben nicht.

## Interner SHT-Sensor unabhängig vom Regelfühler

Das P4 veröffentlicht zusätzlich `intern_temp` (°C, einschließlich der lokalen Temperaturkorrektur) und `intern_feuchte` (%). Über Discovery entstehen daraus **Interner SHT Temperatur** und **Interner SHT Luftfeuchte** am Gerät der Heizung. Sie zeigen den internen Sensor auch dann, wenn ein externer Raumfühler regelt oder der Heizungsbus still ist. Die Wahl des Regelfühlers ändert sich dadurch nicht.

Fehlende oder mehr als 60 Sekunden alte lokale Messungen werden als `null` veröffentlicht. Die jeweilige Entität meldet sich dann über eine eigene Verfügbarkeitsvorlage als nicht verfügbar. Die [Dokumentation zu MQTT-Sensoren](https://www.home-assistant.io/integrations/sensor.mqtt/) beschreibt diese Kombination aus Gerätestatus und Verfügbarkeit des Messwerts. In der Weboberfläche steht der Sensor unter Einstellungen → **Heizung** → **Sensor im Gerät (SHT)**. Die Modultemperatur des Uhrenmoduls ist ein anderer Wert.

## English

MQTT is optional. Without a broker, the display, web UI, directly connected sensors, schedules and local automatic heating keep working. Topic names, JSON field names and command payloads such as `Fest-Hz` are German.

**Setup.** In the web UI open Settings → Connection → MQTT / Home Assistant, enter your broker address (for example `mqtt://192.168.1.20:1883`) and optional credentials, then save. Clearing the broker field disables MQTT. With the MQTT integration enabled, Home Assistant discovers the device **Dieselheizung** (manufacturer **Bastelix-Lab**) automatically.

**Entities.** A climate entity (modes `heat` and `off`, target 8 to 35 °C in whole degrees), a select for the operating mode (`Thermostat` or `Fest-Hz`), a number for the fixed pump frequency, a bus connectivity sensor, and sensors for state, heat exchanger temperature, pump frequency, fan speed, voltage, fault code and text, estimated fuel rate, estimated fuel since heater start, estimated tank volume and level, and the internal SHT temperature and humidity. The room sensor appears as a separate linked device. Once the controlling Bluetooth sensor reports its battery, that device also gets **Akku** (voltage) and **Akku schwach** (below 3.0 V); the state JSON then carries `raum_akku_v` and `raum_akku_schwach`. The climate entity is only available while the P4 is online and the heater answers on the bus.

**Control.** Use `climate.set_hvac_mode` with `heat` or `off` and `climate.set_temperature`. Start commands pass the same interlocks as local operation: current bus state, permitted run state and known fuel stock above the 5 % start lock. Rejected commands are not reported separately. While local automatic heating is active, start, target and Hz commands are rejected; stop always works and switches local automation off, so disable competing temperature automations. Never cut the heater power supply to stop it. A Home Assistant or MQTT outage alone neither starts nor stops the heater.

**Topics.** Base `dieselheizung/<six hex digits>`. The P4 publishes `<base>/status` (`online`/`offline`, retained, Last Will) and `<base>/state` (JSON about every three seconds, not retained). It subscribes to `<base>/cmd/mode` (`heat`, `off`), `<base>/cmd/soll` (whole °C, 8 to 35), `<base>/cmd/hz` (pump frequency in Hz), `<base>/cmd/heiz_modus` (`Fest-Hz` or `Thermostat`), `<base>/tank/gewicht_kg` and an optional freely chosen room temperature topic (bare number or JSON with `temperature`). Always publish commands with `retain: false`. Without a bus connection the heater fields in the state JSON are `null`.

**Tank scale via Home Assistant.** Adapt the [example automation](../home-assistant/tankwaage-zum-p4.yaml): replace the example entity `sensor.deine_tankwaage_gewicht` with your own scale entity and the topic with your device's topic (field `tank.topic` in `/api/state`). Send **gross weight in kg**, including tank and fittings, with `retain: false`; retained values are not accepted as fresh readings. On the P4 choose the fuel level source "Home Assistant / MQTT" under Settings → Tank & consumption and enter the empty weight of your own container including everything weighed with it. There is no default; without it, starting stays blocked. After three minutes without a reading the P4 warns and continues with a pump-based estimate. A fresh reading is required after a reboot and after changing tare or density. Below 5 % of capacity or with unknown stock, new starts and priming are blocked while a running heater continues. Capacity (1 to 100 l, default 20 l), manual refills and the fuel counter are covered in [BEDIENUNG.md](BEDIENUNG.md).

**Standalone scale.** The project's own [ESP8266/HX711 scale](../tankwaage/README.md) sends directly to the P4 over HTTP and can optionally publish to MQTT itself, independent of whether it is selected on the P4. The forwarding automation is not needed for it.

**Internal SHT sensor.** `intern_temp` and `intern_feuchte` are published independently of the controlling room sensor and remain available when the heater bus is silent. Readings that are missing or older than 60 seconds are published as `null` and the entity becomes unavailable.

See [API.md](API.md) for the HTTP interface and [AUTOMATIK.md](AUTOMATIK.md) for local automatic heating.
