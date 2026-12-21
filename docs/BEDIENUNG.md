# Bedienung

Diese Seite beschreibt die tägliche Bedienung am Display und im Browser.
Aufbau und Einrichtung stehen in der [Nachbau-Anleitung](NACHBAU.md).

Alle Bilder zeigen Demodaten, keine echten Messwerte oder Zugangsdaten. Die
Display-Bilder sind auf dem PC aus dem Programmcode der Oberfläche erzeugt und
können in Schärfe und Farbe leicht vom echten Display abweichen. Auch die
angezeigte Versionskennung kann von deinem Build abweichen.

## Das Wichtigste in Kürze

- **Start** und **Stopp** gibt es am Display, im Browser und per MQTT. Alle
  Wege sind gleichwertig.
- **Stopp** schaltet die Heizung mit Nachlauf ab. Der Nachlauf dauert je
  nach Heizung einige Minuten. Bis **Aus/Standby** erscheint, weder die
  Heizung noch das Display vom Strom trennen.
- **Soll −** und **Soll +** ändern die Raumtemperatur, die die Heizung halten
  soll.
- Die **Heizautomatik** schaltet selbst nach Temperatur ein und aus, zum
  Beispiel als Frostschutz. Die **Zeitschaltuhr** schaltet nach Wochenplan.
  Beide zusammen gehen nicht, siehe Kasten unten.
- Ohne bekannten Tankinhalt und unter 5 % Tankinhalt sind neue Starts
  gesperrt (Teil 3).
- Ein **?** oben rechts öffnet auf jeder Seite eine Hilfe.

![Display, Hilfe zur Seite Betrieb](images/bedienung/display-hilfe-betrieb.png)

> **Automatik, Zeitschaltuhr und Stopp**
>
> - Solange die Heizautomatik aktiv ist, ruht die Zeitschaltuhr. Start und
>   Solltasten sind gesperrt.
> - **Stopp** schaltet eine aktive Heizautomatik aus. Die Automatik bleibt
>   aus, bis du sie wieder einschaltest. Wer die Automatik als Frostschutz
>   nutzt, muss sie nach einem Stopp also selbst wieder einschalten.
> - Nach einer Störung startet die Automatik ebenfalls nicht mehr von selbst.
>   Ursache prüfen, dann die Automatik aus- und wieder einschalten.
> - Ein Stopp während eines Zeitplans gilt bis zum nächsten Schaltpunkt.

## Teil 1: Am Display

Das Display hat sechs Seiten. Du wechselst sie durch Wischen nach links oder
rechts. Nach der letzten Seite kommt wieder die erste.

| Seite | Wofür |
|---|---|
| 1 Betrieb (Überschrift „Dieselheizung“) | Start, Stopp, Solltemperatur, Messwerte |
| 2 Heizautomatik | Heizen nach Temperaturgrenzen |
| 3 Zeitschaltuhr | Heizen nach Wochenplan |
| 4 Einstellungen | Betriebsart, Regelfühler, WLAN-Art, Tank, Neustart |
| 5 Service | Pumpen- und Gebläsegrenzen (PIN), Priming |
| 6 Übersicht (Überschrift „Bastelix-Lab“) | Version, Netzadresse, Zugangsdaten des Hotspots, Uhr |

Der Knopf **DE / EN** wechselt die Sprache.

### 1.1 Betrieb

![Display, Seite Betrieb](images/bedienung/display-betrieb.png)

So sieht die Seite bei laufender Heizung aus. Start ist dann grau. Steht die
Heizung und ist bereit, ist Start grün:

![Display, Heizung bereit zum Start](images/bedienung/display-betrieb-bereit.png)

- **Große Zahl:** die Raumtemperatur, nach der geregelt wird. Darunter steht,
  von welchem Fühler sie kommt.
- **Soll:** die gewünschte Raumtemperatur. Mit **Soll −** und **Soll +** in
  ganzen Grad von 8 bis 35 °C ändern. Ist die sanfte Regelung aktiv, steht
  „sanft“ dahinter.
- **Start** und **Stopp.**
- **Kacheln:** Spannung, Lüfterdrehzahl, Wärmetauscher, Pumpenfrequenz,
  Glühkerze. Ohne Antwort der Heizung stehen dort Striche.
- **Zustand:** oben neben der Uhrzeit, zum Beispiel Aus/Standby, Vorglühen,
  Zündung/Aufheizen, Läuft, Nachlauf-Glühen, Abkühlen.
- **Fußzeile:** WLAN verbunden oder getrennt, **Bus OK** oder **Bus still**,
  Laufzeit des Displays seit dem letzten Neustart.

Im Betrieb **Fest-Hz** (Seite Einstellungen) zeigt die große Zahl die
Pumpenfrequenz, und die Tasten wählen die Pumpenfrequenz statt der
Temperatur. Mehr Hertz heißt mehr Diesel und mehr Wärme.

Ist die Heizautomatik aktiv, steht statt „Soll“ zum Beispiel
„Automatik 19-21 °C“. Start und Solltasten sind dann gesperrt, **Stopp**
geht immer. Ein Stopp schaltet dabei auch die Automatik aus.

![Display, Betrieb mit aktiver Heizautomatik](images/bedienung/display-betrieb-automatik.png)

Antwortet die Heizung nicht, steht oben **Keine Antwort**, in den Kacheln
stehen Striche und die Fußzeile meldet **Bus still**. Start ist dann
gesperrt. „Bus“ meint die Datenleitung zur Heizung. Prüfe:

1. Hat die Heizung Strom? Sicherung und Hauptschalter der Heizung prüfen.
2. Sitzt der Stecker zwischen Steuerung und Heizung?
3. Seite Einstellungen, **Neu starten**.

Hilft das nicht, liegt es meist an der Verkabelung, siehe
[Nachbau-Anleitung](NACHBAU.md).

![Display, Heizung antwortet nicht](images/bedienung/display-betrieb-bus-still.png)

Bei einer Störung der Heizung erscheint eine rote Fehlerzeile mit Code und
Klartext, hier als Beispiel E-07. Die Fehlercodes stehen in der
[Nachbau-Anleitung](NACHBAU.md). Was zu tun ist, steht unten in Teil 4. In
derselben Zeile erscheint auch ein Hinweis, wenn der Tank einen Start sperrt.

![Display, Fehlermeldung E-07](images/bedienung/display-betrieb-fehler-e07.png)

### 1.2 Heizautomatik

![Display, Seite Heizautomatik](images/bedienung/display-heizautomatik-aktiv.png)

Die lokale Heizautomatik startet die Heizung, wenn die Raumtemperatur auf oder
unter **Start bei / unter** fällt, und stoppt sie, wenn sie
**Stopp bei / über** erreicht. Dazwischen ändert sie nichts.

1. Grenzen mit **−** und **+** einstellen, jeweils 8 bis 35 °C. Zwischen
   beiden muss mindestens 1 °C liegen. Vorgabe ist 12 und 15 °C. Als
   Frostschutz eignen sich zum Beispiel 8 und 10 °C.
2. Den oberen Knopf antippen, bis er **Lokale Automatik: ein** zeigt.
3. **Sichern**. Erst dann gilt die Einstellung. **Verwerfen** stellt den
   gespeicherten Stand wieder her.

Gut zu wissen:

- Die Heizung läuft nach dem Start mindestens 10 Minuten, auch wenn die obere
  Grenze schon früher erreicht ist. Nach dem Nachlauf wartet die Automatik
  10 Minuten, bevor sie wieder startet. Das schont die Heizung.
- Die Automatik braucht die Betriebsart **Thermostat** und eine gültige
  Raumtemperatur.
- Nach einer Störung, einem Flammabriss oder einem misslungenen Start startet
  die Automatik nicht von selbst neu. Ursache prüfen, dann die Automatik aus-
  und wieder einschalten.
- **Stopp** schaltet die Automatik aus (Kasten oben).
- Nach einem Stromausfall übernimmt eine gespeicherte Automatik wieder, sobald
  Temperatur, Tankstand und Heizung bereit sind.
- Solange die Automatik aktiv ist, ruhen Zeitschaltuhr sowie Start- und
  Sollbefehle von außen (Browser, MQTT).

Alle Einzelheiten zu Startfreigaben, Sperren und zum Zusammenspiel mit Home
Assistant stehen in [AUTOMATIK.md](AUTOMATIK.md).

### 1.3 Zeitschaltuhr

![Display, Seite Zeitschaltuhr](images/bedienung/display-zeitschaltuhr.png)

Es gibt vier Einträge. Jeder hat Wochentage, Einschaltzeit, Ausschaltzeit und
eine Solltemperatur.

1. Bei einem Eintrag **Ändern** antippen.
2. Wochentage antippen. Bei Ein- und Ausschaltzeit ändert das erste Paar
   **−**/**+** die Stunde, das zweite die Minuten in Fünferschritten.
   Solltemperatur wählen, Eintrag oben aktiv schalten.
3. **Sichern**. **Verwerfen** verlässt den Eintrag ohne Speichern.

![Display, Zeitplan bearbeiten](images/bedienung/display-zeitschaltuhr-bearbeiten.png)

- Liegt die Ausschaltzeit vor der Einschaltzeit, läuft der Eintrag über
  Mitternacht.
- Die Zeitschaltuhr schaltet zu den eingestellten Zeitpunkten. Stoppst du
  zwischendurch von Hand, bleibt die Heizung aus bis zum nächsten
  Schaltpunkt.
- Ohne gültige Uhrzeit schaltet die Zeitschaltuhr nicht. Die Uhrzeit steht auf
  der Seite Übersicht.
- Solange die Heizautomatik aktiv ist, ruht die Zeitschaltuhr.
- Die Heizung startet damit ohne Aufsicht. Abgas, Luftzufuhr und Tank müssen
  dafür in Ordnung sein.

### 1.4 Einstellungen

![Display, Seite Einstellungen](images/bedienung/display-einstellungen.png)

- **Betriebsart der Heizung:** **Thermostat** regelt auf die Solltemperatur.
  **Fest-Hz** fährt eine feste Pumpenfrequenz ohne Temperaturregelung, wie am
  Original-Bedienteil.
- **Regelfühler:** Melden mehrere Fühler, wählt ein Antippen reihum den Fühler,
  nach dem geregelt wird.
- **Fühler koppeln:** nimmt einen neuen Bluetooth-Raumfühler auf. Ungekoppelt
  zeigt er seine Messwerte, unten steht „Heizung: Fühler koppeln“. Lege ihn
  neben das Display. Danach zeigen beide
  denselben sechsstelligen Code. Vergleiche ihn und tippe innerhalb von
  28 Sekunden auf **Code stimmt** oder **Code stimmt nicht**. Das geht auch
  auf der Webseite.
- **Verbindung:** **Heim-WLAN**, **Hotspot** oder **Aus**. Wirkt nach einem
  Neustart. Bei **Aus** ist die Weboberfläche nicht mehr erreichbar, bis du
  hier wieder umschaltest.
- **Tank / Nachfüllen:** Menge in Litern einstellen, dann **Nachfüllen**
  (addiert) oder **Stand setzen** (ersetzt den Inhalt). Darunter lassen sich
  Vorratsquelle und Tankgröße einstellen. Bequemer geht das im Browser. Alles
  zum Tank steht in Teil 3.
- **Neu starten:** startet nur das Display neu. Eine laufende Heizung läuft
  weiter.

### 1.5 Service

![Display, Service mit PIN-Abfrage](images/bedienung/display-service-pin.png)

Geschützt mit der PIN (Werks-PIN 1688). Nach fünf falschen Eingaben ist die
Eingabe eine Minute gesperrt.

![Display, Seite Service](images/bedienung/display-service.png)

- **Pumpe (Hz)** und **Gebläse (U/min)**, jeweils Min und Max: die Grenzen
  aus dem Original-Menü deiner Heizung.
- **Spannung** (U-12 / U-24), **Drehzahlsensor** (SN-1 / SN-2),
  **Glühkerze** (PF-1 bis PF-6): ebenfalls Werte aus dem Original-Menü.

Diese Werte bestimmen das Kraftstoff-Luft-Gemisch, und die Heizung speichert
geänderte Werte dauerhaft. Nur ändern, wenn du die richtigen Werte deiner
Heizung kennst, siehe [Nachbau-Anleitung](NACHBAU.md).

![Display, Service nach unten gescrollt](images/bedienung/display-service-2.png)

- **Kraftstoffleitung vorfüllen (Priming):** nach unten scrollen, Taste
  **Pumpen (halten)** gedrückt halten. Die Pumpe fördert nur, solange du
  drückst, höchstens 30 Sekunden. Nur bei stehender Heizung.

### 1.6 Übersicht

![Display, Seite Übersicht](images/bedienung/display-uebersicht.png)

Firmware-Version, Netzadresse, freier Speicher, Uhrzeit mit Quelle. Die
Zeile „Direkt“ nennt Name und Kennwort des Geräte-WLANs (Hotspot), über das
du dich ohne Heimnetz mit der Steuerung verbindest.

## Teil 2: Im Browser

Die Weboberfläche erreichst du im Heimnetz unter
`http://dieselheizung.local` oder der IP-Adresse von der Seite Übersicht, im
Hotspot unter `http://192.168.4.1`. Die Darstellung passt sich an Handy und
PC an.

### 2.1 Hauptseite

![Weboberfläche, Hauptseite](images/bedienung/web-hauptseite.png)

Wie am Display: Zustand oben links, **Bus OK** oben rechts, darunter Ist- und
Solltemperatur mit **−** und **+**, **Start** und **Stopp**, die Messwerte und
der geschätzte Dieselverbrauch.

Auf dem Handy stehen dieselben Elemente untereinander, hier der obere Teil:

![Weboberfläche auf dem Handy, oberer Teil](images/bedienung/web-hauptseite-handy-oben.png)

Oben rechts, von links nach rechts:

- **?** Hilfe zur Seite
- Uhr-Symbol: Zeitschaltuhr
- **DE / EN** Sprache
- Zahnrad: Einstellungen

Ist ein Knopf gesperrt, nennt der Hinweis beim Darüberfahren oder Antippen den
Grund, zum Beispiel „keine Antwort der Heizung“ oder eine Tanksperre.

**Verbrauch ansehen** zeigt Verbrauch und Tankstand. Diese Ansicht ändert
keine Einstellungen.

![Weboberfläche, Verbrauch und Tankstand](images/bedienung/web-verbrauch-tank-fenster.png)

### 2.2 Zeitschaltuhr

![Weboberfläche, Zeitschaltuhr](images/bedienung/web-zeitschaltuhr-fenster.png)

Öffnen mit dem Uhr-Symbol oben rechts. Dieselben vier Einträge wie am
Display. Der Schalter rechts macht einen Eintrag aktiv. Jede Änderung wird
sofort gespeichert, einen Knopf zum Sichern gibt es hier nicht. Änderungen
gelten auch am Display und umgekehrt.

### 2.3 Einstellungen

Das Zahnrad öffnet die Einstellungen mit sechs Reitern.

**Heizung**

![Weboberfläche, Einstellungen Heizung](images/bedienung/web-einstellungen-heizung-fenster.png)

- **Betriebsart der Heizung:** Thermostat oder Fest-Hz.
- **Temperaturregelung:** **Sanft** passt die Leistung stufenlos an und läuft
  am Sollwert auf kleiner Stufe weiter. **Original** schaltet wie das
  Original-Bedienteil zwischen hoher und kleiner Stufe.
- **Frostschutz bei Fühlerausfall:** Ersatzfrequenz, mit der eine laufende
  Heizung ohne gültige Raumtemperatur weiterläuft. Das ist kein Frostschutz
  für den Raum, dafür dient die Heizautomatik.
- **Bluetooth-Fühler:** Liste der angemeldeten Fühler mit Empfang und
  Akkuspannung. **Fühler koppeln** nimmt einen neuen auf, der Code wird hier
  oder am Display bestätigt. **Entfernen** nimmt einen Fühler sofort aus der
  Liste. Er selbst erfährt es bei seiner nächsten Meldung, also innerhalb
  etwa einer Minute, wenn er in Reichweite ist.
- **Fühler benennen und einmessen:** Namen vergeben und eine Korrektur mit
  **−** und **+** einstellen. Die Korrektur wird vom Messwert abgezogen: Zeigt
  der Fühler 1,5 °C zu viel, stellst du 1,5 ein.
- **Automatisches Heizen:** **Manuell / Home Assistant** (Heizautomatik aus)
  oder **Lokale Automatik im P4** (Heizautomatik dieser Steuerung, P4 ist ihr
  Prozessor) mit den beiden Grenzen, wie am Display.
  **Automatik speichern** übernimmt die Auswahl. Einzelheiten stehen in
  [AUTOMATIK.md](AUTOMATIK.md).
- **Sensor im Gerät (SHT):** Temperatur und Luftfeuchte des eingebauten
  Sensors.
- **Regelfühler:** nach welchem Fühler geregelt wird.
- **Uhrzeit:** aktuelle Uhrzeit mit Quelle, **Uhr auf Browser-Zeit stellen**
  für den Betrieb ohne Internet.

**Verbindung**

![Weboberfläche, Einstellungen Verbindung](images/bedienung/web-einstellungen-verbindung-fenster.png)

- **Verbindungsart:** Heim-WLAN, Hotspot oder Aus. Wirkt nach Neustart.
- **WLAN:** **Netze suchen**, Netz antippen, Kennwort, **Speichern und neu
  starten**. Versteckte Netze von Hand eintragen.
- **MQTT / Home Assistant:** siehe [HOME_ASSISTANT.md](HOME_ASSISTANT.md).
  Die Schnittstellen für eine Haussteuerung über MQTT oder HTTP beschreibt
  [API.md](API.md).

**Tank & Verbrauch**

![Weboberfläche, Einstellungen Tank und Verbrauch](images/bedienung/web-einstellungen-tank-verbrauch-fenster.png)

- **Tank und Waage:** Vorratsquelle (Manuell ist der Normalfall), maximaler
  Tankinhalt, **Tankkonfiguration speichern**. Die Felder für Leergewicht und
  Dichte brauchst du nur mit einer Tankwaage.
- **Tankinhalt verwalten:** Menge in Litern eintragen, dann
  **Aktuellen Tankinhalt setzen** (ersetzt den Stand) oder
  **Nachfüllmenge hinzufügen** (addiert).
- **Fördermenge der Pumpe:** ml je 1.000 Pumpenhübe. Die Vorgabe 22 ist ein
  Schätzwert. Kennst du die Fördermenge deiner Pumpe, trägst du sie hier ein.

Unter 5 % Tankinhalt und bei unbekanntem Tankinhalt sind neue Starts gesperrt.
Eine laufende Heizung wird dadurch nicht gestoppt. Die vollständige
Beschreibung steht in Teil 3.

**Geschützt**

Erst PIN eingeben und **Entsperren**.

![Weboberfläche, Geschützt vor der PIN-Eingabe](images/bedienung/web-einstellungen-geschuetzt-pin-fenster.png)

Dann erscheinen:

![Weboberfläche, Einstellungen Geschützt](images/bedienung/web-einstellungen-geschuetzt-fenster.png)

- **Förderpumpe** und **Gebläse:** untere und obere Grenze
- **Werte aus dem geschützten Menü:** Betriebsspannung, Drehzahlsensor,
  Glühkerze
- **PIN ändern:** vier Ziffern, gilt für Display und Browser

Die Werte stammen aus dem Original-Menü deiner Heizung, siehe
[Nachbau-Anleitung](NACHBAU.md). Geänderte Werte überträgt die Steuerung an
die Heizung, die sie dauerhaft speichert.

**Wartung**

![Weboberfläche, Einstellungen Wartung](images/bedienung/web-einstellungen-wartung-fenster.png)

- **Priming (Leitung befüllen):** gedrückt halten, höchstens 30 Sekunden
- **Gerät:** installierte Version, **Neu starten** (nur das Display)
- **Firmware aktualisieren:** Update über WLAN (OTA), siehe
  [Nachbau-Anleitung](NACHBAU.md)
- **WLAN-Modul (C6):** Version der WLAN-Firmware. Ein Update davon ist im
  Normalfall nicht nötig.

**Mitschnitt**

![Weboberfläche, Einstellungen Mitschnitt](images/bedienung/web-einstellungen-mitschnitt-fenster.png)

Meldungen der Steuerung und Datenverkehr mit der Heizung: die letzten 400
Meldungen und 1200 Datenpakete. Bei laufender Heizung reichen die Datenpakete
nur wenige Minuten zurück. **Diagnose als ZIP herunterladen** sichert alles in
einer Datei für die Fehlersuche. Der Mitschnitt liegt nur im Arbeitsspeicher
und geht bei einem Neustart verloren. Nur die letzten Meldungen vor dem Neustart
bleiben erhalten und liegen im ZIP, außer nach einem Stromausfall.

## Teil 3: Tankvorrat

Die Steuerung führt einen geschätzten Tankinhalt. Einen Füllstandssensor im
Tank gibt es nicht: Du trägst ein, was im Tank ist, und die Steuerung zieht
den geschätzten Verbrauch der Pumpe ab. Wahlweise liefert eine Tankwaage den
Inhalt (Abschnitt 3.6).

Eingestellt wird im Browser unter **Einstellungen**, Reiter
**Tank & Verbrauch**, oder am Display auf der Seite Einstellungen unter
**Tank / Nachfüllen**. Die Beschriftungen unterscheiden sich leicht:

| Aufgabe | Im Browser | Am Display |
|---|---|---|
| Tankgröße | **Maximaler Tankinhalt (l)**, dann **Tankkonfiguration speichern** | **Tankgröße (l)**, dann **Tankkonfiguration speichern** |
| Aktuellen Inhalt setzen | **Menge in Litern**, dann **Aktuellen Tankinhalt setzen** | **Menge (l)**, dann **Stand setzen** |
| Nachfüllmenge hinzufügen | **Menge in Litern**, dann **Nachfüllmenge hinzufügen** | **Menge (l)**, dann **Nachfüllen** |

### 3.1 Tankgröße einstellen

Die Tankgröße ist zwischen 1 und 100 l einstellbar, Vorgabe ist 20 l. Dieser
Wert legt fest, was 100 % sind und wo die 5-%-Grenze der Startsperre liegt.

- Eine geänderte Tankgröße füllt den Tank nicht. Ein bekannter Literstand
  bleibt erhalten.
- Ist der bekannte Stand größer als die neue Tankgröße, gilt der Tankinhalt
  als unbekannt. Trage dann den tatsächlichen Inhalt neu ein. Ein späteres
  Zurückstellen der Tankgröße oder ein Neustart holt den alten Stand nicht
  zurück.

### 3.2 Aktuellen Inhalt setzen

Ohne Waage bleibt die Vorratsquelle auf **Manuell**. Stelle zuerst die
Tankgröße ein, trage dann die Menge ein, die tatsächlich im Tank ist, und
wähle **Aktuellen Tankinhalt setzen** (am Display **Stand setzen**). Das
ersetzt den bisherigen Stand.

Beispiel: Tankgröße 5 l, eingetragener Inhalt 5 l, Anzeige 100 %.

### 3.3 Nachfüllmenge hinzufügen

Nach dem Tanken trägst du die nachgefüllte Menge ein und wählst
**Nachfüllmenge hinzufügen** (am Display **Nachfüllen**). Die Menge wird zum
bisherigen Stand addiert.

- War der Tankinhalt vorher unbekannt, wird kein alter Rest angenommen. Es
  zählt nur die eingetragene Menge.
- Eine Nachfüllmenge über der eingestellten Tankgröße wird abgelehnt.
- Eine versehentlich doppelt abgeschickte Eingabe wird nicht doppelt addiert.

### 3.4 Startsperre unter 5 %

Unter 5 % der eingestellten Tankgröße sind neue Starts und Priming gesperrt.
Genau 5 % sind noch erlaubt.

| Tankgröße | Neue Starts und Priming gesperrt unter |
|---|---|
| 5 l | 0,25 l |
| 20 l | 1 l |
| 100 l | 5 l |

- Bei unbekanntem Tankinhalt ist ebenfalls kein neuer Start möglich.
- Eine laufende Heizung wird durch die Tanksperre nicht gestoppt.
- **Stopp** bleibt immer möglich.
- Die Sperre gilt für alle Wege: Display, Browser, Zeitschaltuhr,
  Heizautomatik, MQTT und HTTP.

Die Steuerung nennt den Grund, zum Beispiel „Start gesperrt: Tank unter 5 %“
oder „Start gesperrt: Tankinhalt eintragen“. Am Display steht der Hinweis in
der Fehlerzeile der Seite Betrieb, im Browser am gesperrten Start-Knopf und in
der Ansicht **Verbrauch ansehen**.

### 3.5 Verbrauchsschätzung

Der Verbrauch wird nicht gemessen, sondern aus der Pumpenfrequenz berechnet,
die die Heizung meldet, und aus der Fördermenge der Pumpe. Einen
Durchflussmesser gibt es nicht.

- Die Vorgabe von **22 ml je 1.000 Pumpenhübe** ist unkalibriert. Pumpen
  unterscheiden sich. Alle Literangaben, die Prozentanzeige und die
  Restlaufzeit bleiben deshalb Schätzwerte.
- Kennst du die Fördermenge deiner Pumpe aus dem Pumpentyp oder einer eigenen
  Messung, trägst du sie im Browser unter **Fördermenge der Pumpe** ein
  (5 bis 100 ml je 1.000 Hübe) und wählst **Fördermenge speichern**. Die seit
  dem Heizungsstart erfasste Menge wird dann mit dem neuen Wert umgerechnet.
- Der Verbrauchszähler gilt für den aktuellen oder letzten Heizungszyklus. Er
  beginnt bei einem bestätigten neuen Heizungsstart von vorn und enthält auch
  Startversuche. Ein Neustart des Displays oder eine Änderung des Tankinhalts
  setzt ihn nicht zurück.
- Priming wird vom Tankvorrat abgezogen, aber nicht einem schon
  abgeschlossenen Heizungszyklus zugerechnet.
- Zeiten ohne Daten von der Heizung werden nicht hochgerechnet. Solche Lücken
  sind als teilweise erfasst gekennzeichnet.
- Fällt die Stromversorgung der Steuerung abrupt aus, können seit der letzten
  Sicherung etwa 0,05 l in der Rechnung fehlen.
- Die Restlaufzeit („Bei aktueller Leistung“) gilt nur, solange die Heizung
  mit unveränderter Leistung weiterläuft.

Weil der Tankinhalt geschätzt ist, lohnt sich ab und zu ein Blick in den Tank
und ein Abgleich mit **Aktuellen Tankinhalt setzen**.

### 3.6 Tankwaage (optional)

Statt der manuellen Führung kann eine Waage unter dem Tank den Inhalt liefern.
Als Vorratsquelle gibt es dafür **Home Assistant / MQTT** (eine Waage, deren
Wert über MQTT ankommt) und **Direktwaage** (eine Waage, die ohne Home
Assistant direkt an die Steuerung sendet).

- Die Waage sendet das Bruttogewicht in kg, also einschließlich Tank und
  Aufbauten. Die Steuerung zieht das eingetragene
  **Leergewicht des Behälters (kg)** ab und rechnet mit dem Wert aus
  **Angenommene Dieseldichte (kg/l)** in Liter um. Die Dichte ist zwischen
  0,8 und 0,9 kg/l einstellbar und wird mit **Dichte speichern** übernommen.
- Ohne eingetragenes Leergewicht ist die Waage unkalibriert, und Start bleibt
  gesperrt („Start gesperrt: Tankleergewicht fehlt“).
- Eine Direktwaage wählst du im Browser unter **Direktwaage auswählen** aus
  (**Waagen aktualisieren** lädt die Liste neu). Verwendet wird sie erst nach
  **Tankkonfiguration speichern**. Am Display lässt sich die
  Direktwaage nicht auswählen, nur im Browser.
- Nach einem Neustart der Steuerung ist ein frischer Waagenwert nötig. Bis
  dahin meldet sie „Start gesperrt: Warte auf Tankwaage“.
- Ein Waagenwert gilt drei Minuten als frisch. Bleiben danach Werte aus,
  schätzt die Steuerung ab dem letzten gültigen Stand über den
  Pumpenverbrauch weiter. Eine bestehende Tanksperre wird durch fehlende
  Waagenwerte nicht aufgehoben.
- Liegt der Waagenwert über der eingestellten Tankgröße, ist Start gesperrt
  („Start gesperrt: Waagenwert über Tankgröße“). Prüfe dann Tankgröße und
  Leergewicht.

Wie eine Waage angebunden wird, steht in
[HOME_ASSISTANT.md](HOME_ASSISTANT.md), in [API.md](API.md) und in der
Beschreibung der [Tankwaage](../tankwaage/README.md).

## Teil 4: Typische Abläufe

### Heizung von Hand einschalten

1. Seite Betrieb, Soll auf die gewünschte Temperatur stellen.
2. **Start.** Vorglühen und Zündung dauern einige Minuten, dann meldet die
   Heizung **Läuft**.

Geht Start nicht, siehst du den Grund meist auf der Seite Betrieb:

| Grund | Woran du es erkennst |
|---|---|
| Heizautomatik ist aktiv | Statt „Soll“ steht „Automatik …“ |
| Tank leer oder Inhalt unbekannt | Hinweis in der Fehlerzeile |
| Heizung antwortet nicht | **Bus still** in der Fußzeile |
| Heizung läuft noch nach | Zustand Nachlauf-Glühen oder Abkühlen, abwarten |

Im Browser zeigt ein gesperrter Start den Grund, wenn du den Mauszeiger
darauf hältst oder ihn antippst.

### Heizung ausschalten

**Stopp.** Die Heizung kühlt mit Nachlauf ab und meldet danach
**Aus/Standby**. Erst dann darf die Versorgung der Heizung getrennt werden.

### Nach dem Tanken

Seite Einstellungen, **Tank / Nachfüllen**, getankte Menge einstellen,
**Nachfüllen**. Oder im Browser unter **Tank & Verbrauch**,
**Nachfüllmenge hinzufügen**. Mehr dazu in Teil 3.

### Nach einer Störung

1. Fehlercode ablesen. Die Codes stehen in der
   [Nachbau-Anleitung](NACHBAU.md).
2. Ursache beheben, siehe unten.
3. Sobald die Heizung **Aus/Standby** meldet, kann sie wieder gestartet
   werden. Nach zwei erfolglosen Startversuchen hintereinander nicht weiter
   probieren: Bei Zündproblemen sammelt sich Diesel in der Brennkammer. Erst
   die Ursache klären.
4. War die Automatik aktiv: aus- und wieder einschalten.

Die Fehlerzeile zeigt, was die Heizung meldet, und verschwindet, sobald die
Heizung den Fehler nicht mehr meldet.

**E-08 Flamme erloschen**, die häufigste Störung:

1. Tank ansehen. Ist er leer: tanken und den Tankinhalt eintragen
   (Abschnitt „Nach dem Tanken“).
2. Ist der Tank leergefahren worden, ist Luft in der Leitung. Dann die
   Leitung vorfüllen: im Browser unter **Einstellungen**, Reiter **Wartung**,
   **Priming** gedrückt halten, höchstens 30 Sekunden. Am Display liegt
   Priming auf der Seite Service hinter der PIN.
3. Einmal starten.

**E-07 Keine Verbindung zum Bedienteil** kann nach einem Neustart der
Steuerung oder einer kurzen Unterbrechung der Leitung erscheinen. Läuft danach
alles normal und meldet die Fußzeile **Bus OK**, ist nichts zu tun.
