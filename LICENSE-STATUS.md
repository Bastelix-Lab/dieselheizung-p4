# Lizenzstatus / License status

Der eigene Projektcode steht seit dem 16.12.2026 unter der [PolyForm Noncommercial License 1.0.0](LICENSE.md): private, nicht-kommerzielle Nutzung, Änderung und Weitergabe sind erlaubt, kommerzielle Nutzung nicht. Ein Verkauf der Firmware ist nicht vorgesehen. Das ist keine Open-Source-Lizenz im Sinne der OSI. Ohne Gewähr, Nachbau auf eigenes Risiko.

Required Notice: Copyright (c) 2026 Mike Sobczinski (https://bastelix-lab.com)

Since 16 Dec 2026 the original project code is licensed under the [PolyForm Noncommercial License 1.0.0](LICENSE.md): private, noncommercial use, modification and sharing are allowed, commercial use is not. The firmware is not for sale. This is not an OSI open-source license. No warranty, build at your own risk.

Die Lizenzen fremder Bestandteile bleiben bestehen. Die [Herkunftsübersicht](docs/THIRD_PARTY.md) und die vollständigen Schriftlizenzen unter `docs/licenses/` gehören zum Projektstand. Logo und Startanimation sind Projektmedien von Bastelix-Lab; für sie gilt dieselbe nicht-kommerzielle Lizenz, eine weitergehende freie Medienlizenz wird nicht erteilt.

Die [technische Lizenzprüfung des P4-Test7-Builds einschließlich Bootloader](docs/FIRMWARE-LIZENZPRUEFUNG.md) hat keine Pflicht gefunden, den eigenen Anwendungscode offenzulegen. Die dokumentierten Bedingungen und der genaue Geltungsbereich bleiben maßgeblich; separate C6-/C3-Abbilder und die Flutter-App waren nicht Teil der Prüfung. Die vollständigen [Drittanbieterhinweise](docs/THIRD_PARTY_NOTICES.txt) gehören zu jeder Kopie der fertigen Firmware.

Die Lizenz gilt für den eigenen Code und die eigene Dokumentation, nicht für die fremden Bestandteile: Die behalten ihre jeweiligen Lizenzen. Die Bibliotheksprüfung bleibt als Herkunftsnachweis im Projekt und ist keine rechtliche Freigabe für eine kommerzielle Nutzung.

The recorded P4 test7 build and bootloader were reviewed for the license obligations of their third-party components. No requirement to disclose the original application source was identified, subject to the audit's scope and conditions. The audit stays in the project as a record of origin. Complete third-party notices must accompany firmware copies.

## Eigenständige ESP8266-Tankwaage

Die Tankwaage ist ein eigenes ESP8266-Projekt und wird von der Lizenzprüfung der P4-Firmware nicht abgedeckt. Ihre Firmware verwendet das ESP8266_RTOS_SDK samt MQTT-Komponente und Bootloader. Eigener HX711-/HTTP-Code wurde separat geschrieben; aus Tasmota werden numerische Kalibrierungsdaten übernommen. MQTT enthält neben Apache-2.0 auch einen BSD-3-Clause-Nachweis. Abweichende Tensilica-/Herstellerhinweise im ESP8266-SDK sind nicht abschließend geklärt. Fertige Abbilder gibt es deshalb hier nicht.
