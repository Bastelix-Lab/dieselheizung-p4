# Änderungsverlauf

Das Projekt hat noch keine Versionsnummern nach festem Schema. Die Firmware zeigt eine Kennung aus Datum und Entwicklungszusatz. Die Liste nennt die für Nutzer wichtigen Änderungen, die neuesten zuerst.

## Dezember 2026

- Bluetooth-Empfang: Das P4 hört jetzt 120 statt 40 von 160 ms auf Raumfühler. Vom nRF-Fühler kam im Gartenhaus trotz starkem Signal nur etwa jede vierte Meldung an, in der Woche danach waren es rund 60 %. Woran der Rest liegt, ist noch offen. Zum Regeln reicht es: Fehlen Meldungen länger als zehn Minuten, übernimmt der Sensor im Gerät, bis der Fühler wieder ankommt.
- Bluetooth-Fühler entfernen wirkt sofort: Er verschwindet aus der Liste und aus der Auswahl des Regelfühlers. Die Abmeldung beim Fühler läuft im Hintergrund bei seiner nächsten Meldung, das P4 versucht es eine halbe Stunde lang, auch über einen Neustart. Bisher gab es nach drei Minuten auf, auch wenn nur eine Verbindung danebenging.
- nRF-Fühler: „Heizung antwortet nicht“ lief in der großen Zeile über den Rand. Jetzt steht dort „keine Antwort“, die Fußzeile sagt „Heizung antwortet nicht“ statt „verbunden per Bluetooth“.
- Akkuspannung des Bluetooth-Fühlers in Home Assistant: Am Gerät „Raumfühler Dieselheizung“ erscheinen **Akku** (V) und **Akku schwach**, sobald der regelnde Fühler am Akku seine Spannung gemeldet hat. Der nRF-Fühler zeigt am Akku ein Akkusymbol neben der Kennung.
- Nach einem Neustart des nRF-Fühlers (Akku gewechselt, neue Firmware) zeigte er bis zu zehn Minuten „keine Verbindung“ und seinen Werksnamen. Jetzt springt sein Zähler beim Start, die Heizung erkennt das am nächsten Paket und schickt Name und Zustand sofort.
- Koppeln von Bluetooth-Fühlern scheiterte am echten P4 jedes Mal, obwohl Fühler und Display denselben Code zeigten. Ursache ist ein Fehler in ESP-IDF 5.5.5: Auf dem ESP32-P4 rechnet TinyCrypt den gemeinsamen Schlüssel (DHKey) falsch, der Fühler lehnt deshalb die Prüfsumme ab. Die Firmware rechnet die Schlüssel jetzt mit mbedTLS. Wer schon eine lokale `sdkconfig` hat, muss sie einmal löschen, sonst bleibt TinyCrypt eingestellt (siehe [BUILD.md](docs/BUILD.md)). Beim Koppeln steht die Adresse von P4 und Fühler im Log.
- nRF-Raumfühler am Aufbau in Betrieb: Display und SHT40 laufen. CS und DIN des Displays liegen jetzt auf P0.06 und P0.08, weil zwei Pads am ersten Board keine Verbindung zum Chip hatten. Ungekoppelt zeigt der Fühler seine Messwerte, unten steht „Heizung: Fühler koppeln“. Die Warnung „Akku schwach“ kommt erst unter 3,0 V, damit eine LiFePO4-Zelle nicht dauernd als schwach gilt.
- Bluetooth-Raumfühler lassen sich am Display und auf der Webseite koppeln. Fühler und Heizung zeigen denselben Code, der an einer der beiden Stellen bestätigt wird. Entfernen geht auf der Webseite. Der nRF-Fühler ist seit dem 23.12. an der Heizung gekoppelt und regelt sie.
- Neuer Raumfühler mit nRF52840 ohne WLAN ([Anleitung](raumfuehler-nrf52840/README.md)). Er meldet Temperatur, Feuchte und Akkuspannung und bekommt den Zustand der Heizung per Bluetooth zurück.
- Die Webseite warnt bei schwachem Akku eines Bluetooth-Fühlers.
- Tankdialog am Display: Der Knopf „Tankkonfiguration speichern“ war unsichtbar schmal, Beschriftungen waren dunkel auf dunklem Grund.
- WLAN-Verbindung: Die Empfangspuffer für den WLAN-Chip liegen jetzt im großen externen Speicher. Damit soll ein bekannter Fehler in ESP-Hosted 2.12.11 nicht mehr auftreten, bei dem WLAN und Bluetooth nach Tagen stehen bleiben können. Läuft an einem Gerät, der Langzeittest steht noch aus.
- WLAN und Bluetooth fallen nicht mehr aus, wenn der Bytezähler des WLAN-Chips genau 0xFFFFF erreicht. ESP-Hosted 2.12.11 hielt diesen gültigen Wert für einen Busfehler, der Chip blieb danach stumm und die Steuerung startete neu. Der Build übernimmt dafür die Prüfung aus ESP-Hosted 2.12.12. Auf einem Testgerät nachgestellt: ohne Korrektur fällt es unter Dauerlast aus, mit Korrektur läuft es weiter.
- Die letzten Logzeilen vor einem Neustart oder Absturz bleiben erhalten (`/api/log?was=vorher`, auch im Diagnose-ZIP).
- Kein vorgegebenes Leergewicht mehr: Wer eine Tankwaage nutzt, muss das Leergewicht des eigenen Behälters eintragen, vorher bleibt Start gesperrt. Gespeicherte Werte bleiben beim Update erhalten.
- Tankwaage: Das Kennwort des Geräte-Hotspots ist beim Bauen einstellbar (`TW_HEATER_AP_PASSWORD`).
- Nachbau-Anleitung: Adern werden per Durchgangsprüfung zugeordnet. Spannungsteiler im Kopf von `esphome/sniffer-diagnose.yaml` richtig gezeichnet.
- Solltemperatur als fester Wert per HTTP setzbar (`/api/cmd?c=soll&v=21`), für Haussteuerungen ohne MQTT. Am PC und am Gerät geprüft, im laufenden Heizbetrieb noch nicht.
- Der Funk-Raumfühler meldet verschlüsselt per Bluetooth (BTHome v2), jede Minute. Die Steuerung regelt nach diesen Paketen. WLAN nutzt der Fühler nur noch selten, das schont den Akku.
- Lizenz festgelegt: PolyForm Noncommercial 1.0.0.
- `sdkconfig.defaults` legt die Chip-Revision fest (ESP32-P4 unter v3).

## November 2026

- Lokale Heizautomatik mit Ein- und Ausschaltgrenze, Mindestlaufzeit und Mindestpause.
- Hilfe zur aktuellen Seite auf Display und Weboberfläche.
- Deutsch und Englisch umschaltbar.
- Überwachung des WLAN-Chips (C6): Bleibt er stumm, startet die Steuerung im Heizungsstillstand neu.
- Getrenntes, PIN-geschütztes Update des WLAN-Chips über die Weboberfläche.
- Tankwaage als eigenes Gerät mit direkter Übertragung an die Steuerung und optionalem MQTT.
- Tankvorrat mit einstellbarer Tankgröße, Startsperre unter 5 % und Verbrauchszähler je Heizungszyklus.
- Sensor im Gerät zusätzlich auf Weboberfläche und MQTT, unabhängig vom gewählten Regelfühler.
- Die Bildausgabe läuft beim Speichern und bei Updates weiter, damit das Display dabei nicht flackert. Am Gerät ist kein Flackern mehr zu sehen.

## Oktober 2026

- Erster Betrieb an der echten Heizung.
- Sanfte Regelung, Verbrauchsschätzung, Diagnose-ZIP mit Protokoll und Busmitschnitt.
- Verriegelungen für Start, Stopp, Priming und Updates.

## Bis September 2026

- Protokollkern für den Blue-Wire-Bus, Touch-Oberfläche, Weboberfläche, MQTT mit Home Assistant Discovery.
- Zeitschaltuhr mit vier Wochenplänen und Echtzeituhr.
- Firmware-Update über WLAN mit Rückfall auf die vorige Fassung.
- Funk-Raumfühler mit E-Paper-Anzeige.
