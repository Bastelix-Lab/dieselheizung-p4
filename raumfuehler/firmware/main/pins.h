// =====================================================================
// Pinbelegung des Raumfuehlers — ESP32-C3 SuperMini.
//
// STAND: I2C und E-Paper sind angeschlossen und in Betrieb. Nur die
// Akkumessung ist noch geplante Belegung, damit spaeter nichts
// umgeloetet werden muss — nicht aufgebaut und nicht gemessen.
//
// Warum diese und keine anderen Pins? Der C3 hat drei Beine, die beim
// Start mitreden (Strapping), und die bleiben hier absichtlich leer:
//
//   GPIO2   muss beim Reset hoch liegen; ein Verbraucher, der ihn
//           herunterzieht, verhindert den Start.
//   GPIO8   ebenfalls Strapping — und auf dem SuperMini haengt die
//           eingebaute LED daran. Die zieht im Betrieb dauerhaft Strom;
//           fuer den Akkubetrieb wird sie ohnehin ausgeloetet.
//   GPIO9   liegt am BOOT-Taster. Beim Reset heruntergezogen landet das
//           Board im Download-Modus statt in der Firmware.
//
// GPIO11..17 sind der Flash-Speicher, GPIO18/19 der USB-Anschluss —
// beide gibt es nicht zum Anfassen. GPIO20/21 waeren normalerweise die
// serielle Konsole; die laeuft hier ueber USB (siehe sdkconfig.defaults),
// deshalb sind sie frei.
// =====================================================================
#pragma once

// --- I2C: der SHT40 -----------------------------------------------------
// In Betrieb. Ein Sensor allein am Bus, kurze Leitung, 100 kHz.
#define PIN_I2C_SDA          6
#define PIN_I2C_SCL          7

// --- E-Paper 2,13" (SSD1680), SPI ---------------------------------------
// In Betrieb. Waveshare "2.13inch e-Paper HAT" V4: Die Platine hat neben
// der Raspberry-Pi-Leiste einen 8-poligen Stecker mit beschrifteten Adern
// — der ist gemeint, die Pi-Leiste bleibt unbenutzt.
//
//   VCC -> 3V3      DIN -> GPIO10     CS -> GPIO5     RST  -> GPIO0
//   GND -> GND      CLK -> GPIO4      DC -> GPIO1     BUSY -> GPIO20
//
// Der Loetjumper BS auf der Platine bleibt auf 0 (4-Draht-SPI mit eigener
// DC-Leitung). Auf 1 faellt DC weg und der Treiber hier passt nicht mehr.
#define PIN_EPD_CLK          4
#define PIN_EPD_MOSI        10
#define PIN_EPD_CS           5
#define PIN_EPD_DC           1
#define PIN_EPD_RST          0
#define PIN_EPD_BUSY        20

// --- Akkuspannung -------------------------------------------------------
// Geplant. ADC1-Kanal 3. Der Teiler muss hochohmig sein (2x 1 MOhm ~ 1,6 uA)
// oder ueber einen Schalt-FET laufen — ein niederohmiger Teiler zieht rund
// um die Uhr mehr als der schlafende Rechner.
//
// Bei LiFePO4 taugt die Spannung ohnehin nur als Warnung, nicht als
// Fuellstandsanzeige: die Zelle haelt fast ihre ganze Entladung ueber
// 3,2-3,3 V und faellt erst am Ende steil ab.
#define PIN_VBAT_ADC         3

// Bewusst unbelegt: GPIO2, GPIO8, GPIO9 (Strapping, siehe oben), GPIO21.
