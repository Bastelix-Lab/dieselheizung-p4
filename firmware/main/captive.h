// Captive Portal fuer den Hotspot-Betrieb.
//
// Beantwortet im eigenen WLAN jede DNS-Anfrage mit der eigenen Adresse.
// Zusammen mit dem 404-Umleiter im Webserver sorgt das dafuer, dass Handy
// und Notebook die Einrichtungsseite von selbst oeffnen ("WLAN-Anmeldung
// erforderlich"), statt dass der Nutzer 192.168.4.1 eintippen muss.
//
// Mehrfachaufruf ist unschaedlich: der Dienst startet nur einmal.
#pragma once

void captive_start(void);
void captive_stop(void);
