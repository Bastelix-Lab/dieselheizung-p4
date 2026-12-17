# Änderungsverlauf

Das Projekt hat noch keine Versionsnummern nach festem Schema. Die Firmware zeigt eine Kennung aus Datum und Entwicklungszusatz. Die Liste nennt die für Nutzer wichtigen Änderungen, die neuesten zuerst.

## Dezember 2026

- WLAN-Verbindung: Die Empfangspuffer für den WLAN-Chip liegen jetzt im großen externen Speicher. Damit soll ein bekannter Fehler in ESP-Hosted 2.12.11 nicht mehr auftreten, bei dem WLAN und Bluetooth nach Tagen stehen bleiben können. Läuft an einem Gerät, der Langzeittest steht noch aus.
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
- Die Bildausgabe läuft beim Speichern und bei Updates weiter, damit das Display dabei nicht flackert. Läuft auf dem Gerät, gezielt beobachtet wurde es noch nicht.

## Oktober 2026

- Erster Betrieb an der echten Heizung.
- Sanfte Regelung, Verbrauchsschätzung, Diagnose-ZIP mit Protokoll und Busmitschnitt.
- Verriegelungen für Start, Stopp, Priming und Updates.

## Bis September 2026

- Protokollkern für den Blue-Wire-Bus, Touch-Oberfläche, Weboberfläche, MQTT mit Home Assistant Discovery.
- Zeitschaltuhr mit vier Wochenplänen und Echtzeituhr.
- Firmware-Update über WLAN mit Rückfall auf die vorige Fassung.
- Funk-Raumfühler mit E-Paper-Anzeige.
