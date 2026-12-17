# Build guide: from the heater to the first start

[Deutsche Fassung](NACHBAU.md)

This page takes you through the build in the right order. Read it once from start to finish before you order parts. Daily operation is covered afterwards in [BEDIENUNG.md](BEDIENUNG.md) (German).

You build the device yourself and run it at your own risk. Some soldering is part of it. There are no ready-made firmware files, you build the firmware yourself with ESP-IDF.

## Contents

1. [Does your heater fit?](#1-does-your-heater-fit)
2. [Safety](#2-safety)
3. [Parts](#3-parts)
4. [Read the heater parameters from the original controller](#4-read-the-heater-parameters-from-the-original-controller)
5. [Optional: listen to the bus with the sniffer](#5-optional-listen-to-the-bus-with-the-sniffer)
6. [Set up ESP-IDF and check the chip revision](#6-set-up-esp-idf-and-check-the-chip-revision)
7. [Build and flash the firmware](#7-build-and-flash-the-firmware)
8. [Setup on the bench](#8-setup-on-the-bench)
9. [Wi-Fi module (C6): update needed?](#9-wi-fi-module-c6-update-needed)
10. [Wiring](#10-wiring)
11. [Connecting to the heater and first start](#11-connecting-to-the-heater-and-first-start)
12. [Troubleshooting](#12-troubleshooting)
13. [Updates and going back to the original](#13-updates-and-going-back-to-the-original)

## 1. Does your heater fit?

This controller replaces the control panel of a Chinese diesel air heater with the so-called Blue Wire bus. It only fits if all three features apply:

| Feature | How to check |
|---|---|
| Three wires between the control panel and the heater: red, black, blue | Look at the cable at the control panel or at the connector |
| Control panel with an LCD and a protected menu behind the PIN 1688 | Open the settings menu on the control panel and enter 1688 |
| Triangular 3-pin connector (type DJ7031A-4.8) | Look at the connector between the control panel and the wiring harness |

The protocol on the bus comes from the **heater's control unit**, not from the control panel. A control panel that looks right on a control unit with a different protocol will therefore not work.

Heaters that do not fit include newer Vevor heaters with a different protocol (4,800 baud, frames start with `AA`), heaters operated only by Bluetooth or an app, and devices with a different number of wires. There is no reliable outside feature that tells you the protocol. You only get certainty from the [sniffer](#5-optional-listen-to-the-bus-with-the-sniffer) or later from the **Bus OK** indication.

The controller has been **tested** on a single 12 V heater. It has not been tested on a 24 V heater or on other heaters. The controller itself does not depend on the vehicle voltage (its own 5 V supply, bus line at 5 V).

## 2. Safety

- **Carbon monoxide.** A diesel heater burns fuel. A leaking exhaust system produces odourless, deadly carbon monoxide (CO). Indoors, in vehicles, caravans and boats, only run it with a certified CO alarm (EN 50291). The controller does not replace a CO alarm.
- **No relay and no switch that cuts power to the heater while it is running.** After switching off, the heater needs its cool-down (run-on) to cool the combustion chamber. Always switch off with **Stop**. Only cut the power once it reports **Off/Standby** after the cool-down.
- **First burn attempt outdoors,** away from anything flammable, with a clear exhaust pipe and a clear air intake, under supervision.
- **Keep the original controller.** It is your fallback. It is only unplugged, not modified.
- **Never put 12 V or 24 V on the red or blue wire.** Red is the 5 V supply of the control panel, blue is the data line. The vehicle voltage does not belong on the level shifter or on the display.
- **Never have the original controller and this controller on the bus at the same time.** This controller works as the only bus master.
- **Web interface without login.** Anyone in your network or in the controller's hotspot can start and stop the heater through the web page and HTTP commands. Only the heater parameters and updates are protected by the PIN. Only run the controller in a network you trust, and change the hotspot password and the PIN (sections 7 and 8).
- **Schedules, automatic heating and remote control** start the heater unattended. For that, the exhaust system, fuel level and ventilation must be in order at all times.
- **Priming** (filling the fuel line) only with the heater stopped and only for as long as needed. Too much diesel collects in the combustion chamber.
- **Controller failure.** What the heater does when the controller fails or the data line breaks is decided by its control unit. Whether and when it then shuts down by itself has not been tested. In an emergency: unplug the controller, plug in the original controller, switch off there.
- **Not a safety component.** Overheat and flame monitoring are in the heater. This controller is a hobby project without approval and without warranty.

## 3. Parts

Prices are rough guide values from December 2026.

### Required

| Part | Notes | approx. price |
|---|---|---|
| Display board **Guition JC4880P443** (ESP32-P4 with ESP32-C6, 4.3 inch, 480 × 800, touch), variant `JC4880P443C_I_W` without or `JC4880P443C_I_W_Y` with enclosure | Manufacturer: [guition.com](https://www.guition.com/esp32p4-display-module/esp32p4-display). Mind the chip revision, see below | 30 € |
| Level shifter 3.3 V / 5 V, bidirectional, with BSS138 and pull-up resistors | for example [Adafruit 757](https://www.adafruit.com/product/757) or SparkFun BOB-12009. Modules labelled VA/VB instead of HV/LV usually have a different chip and do not fit | 5 € |
| Extension cable for the control panel, 3-pin, triangular connector (DJ7031A-4.8) | gets cut open. This way the heater's wiring harness stays unmodified | 10 € |
| 5 V supply with USB-C, at least 2 A | in a vehicle a car USB-C adapter or a 12/24 V panel socket with USB-C, at home a USB power supply. Protect the 12 V feed with its own fuse | 5 to 10 € |
| USB-C data cable | for flashing and as the supply cable. Charge-only cables do not work for flashing | 3 € |
| Dupont wires female to female, heat shrink tubing | | 5 € |
| CO alarm to EN 50291-1, for vehicles and boats also EN 50291-2 | check the permitted temperature range | 30 € |

Tools: soldering iron, multimeter, wire stripper, side cutters.

### Optional

| Part | What for | approx. price |
|---|---|---|
| Real-time clock DS3231 (module ZS-042) with CR2032 coin cell | Schedules without internet. Without the clock, the time is set over the network when in the home network | 5 € |
| Temperature and humidity sensor SHT3x or SHT4x | Room temperature in the device. Without the sensor, thermostat mode needs another source, for example MQTT or the wireless room sensor | 8 to 12 € |
| Pin header 2 × 13, 2.54 mm pitch | only if JP1 is not populated on your board | 1 € |
| [Wireless room sensor](../raumfuehler/README.md) (German, with an English summary) with ESP32-C3 | separate sub-project | |
| [Tank scale](../tankwaage/README.md) (German, with an English summary) with ESP8266 and HX711 | separate sub-project | |

### Do not mix up

The similar Waveshare **ESP32-P4-WIFI6-Touch-LCD-4.3** has the same display, but a 40-pin header and a different pinout. It does not fit.

### Chip revision of the ESP32-P4

The firmware is built for ESP32-P4 revisions **below v3** and runs on a board with **v1.3**. Espressif is discontinuing v1.3. Boards with v3.x are already on sale, some without any marking (sometimes "V3" appears in the part number or on the PCB). One image for both revisions is not possible. A build for v3.x has not been tested on any device in this project.

So check the revision right after you receive the board, while you can still return it (section 6).

## 4. Read the heater parameters from the original controller

Seven values determine the fuel/air mixture. They differ from heater to heater and are in the protected menu of the original controller (PIN 1688). Read them **before the conversion** and write them down:

| Original menu | Meaning | Field in the controller | Template `app_config.h` |
|---|---|---|---|
| P x.x Hz (smaller value) | Pump, lower limit | Fuel pump, Lower limit | `APP_PUMP_MIN_DHZ`, in 0.1 Hz (1.6 Hz = 16) |
| P x.x Hz (larger value) | Pump, upper limit | Fuel pump, Upper limit | `APP_PUMP_MAX_DHZ` |
| xxxx RPM (smaller value) | Fan, lower limit | Fan, Lower limit | `APP_FAN_MIN_RPM` |
| xxxx RPM (larger value) | Fan, upper limit | Fan, Upper limit | `APP_FAN_MAX_RPM` |
| U-12 / U-24 | Supply voltage | Supply voltage | `APP_VOLTAGE_DV` 120 or 240 |
| SN-1 / SN-2 | Fan speed sensor | Fan speed sensor | `APP_FAN_SENSOR` 1 or 2 |
| PF-1 to PF-6 | Glow plug level | Glow plug | `APP_GLOW_POWER` 1 to 6 |

The controller includes these values in every data exchange. According to the protocol description, what the heater does with them depends on the first byte of the data packet:

- **Normal operation (`78`):** The heater ignores the pump limits, fan limits and supply voltage. It works with the values it has stored from the original controller.
- **After a change in this controller (`76`):** Ten data packets go out with this identifier. The heater accepts the values and stores them permanently.
- **Fan speed sensor (SN) and glow plug level (PF):** For these two the protocol description names no such exception. Assume that they take effect in every data packet, including in normal operation. So they must be correct before you connect the heater for the first time.

Enter all seven values correctly anyway: the controller uses the pump limits to work out how much power it requests. If they differ from the values in the heater, the pump runs at a different frequency than the one you set. Wrong values that are transferred to the heater lead to poor combustion or fault shutdowns. The defaults in the template are the values of one single heater and not a general recommendation.

You can enter the values in `app_config.h` before building, or on the device after flashing (section 8). The values from `app_config.h` only apply on the very first start. After that, what is stored in the device counts.

## 5. Optional: listen to the bus with the sniffer

If you want to know before buying the display whether your heater speaks the Blue Wire protocol, you can listen to the bus with an ordinary ESP32 and ESPHome. The original controller stays connected for this, nothing is cut. Setup and evaluation are described in [esphome/README.md](../esphome/README.md) (German, with an English summary).

With a matching protocol, packets of 48 bytes appear continuously, about one per second: a 24-byte frame from the control panel that starts with `76 16` or `78 16`, directly followed by the 24-byte reply from the heater with `76 16`. Bytes 5 to 12 and byte 16 of the control panel frame contain the heater parameters from section 4.

## 6. Set up ESP-IDF and check the chip revision

You need **ESP-IDF 5.5.5** with the tools for `esp32p4`, plus Git. Espressif describes the installation: [Get Started, ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32p4/get-started/index.html). On Windows, the ESP-IDF installer with the command prompt it provides works, and there you skip the call to `export.sh`.

Connect the board to the PC with the USB-C data cable, using the USB-C socket closer to the pin 1 end of JP1 (in the photo in section 10 "USB-C: Flashen und Versorgung", which means flashing and power). Nothing else is connected. Then:

```sh
. /path/to/esp-idf/export.sh
esptool.py --chip esp32p4 -p /dev/ttyACM0 chip_id
```

Adjust the port, on Windows for example `COM5`. The output contains a line like `Chip is ESP32-P4 (revision v1.3)`. The command only reads and writes nothing.

- **v1.x:** fits, continue with section 7.
- **v3.x:** The firmware of this project does not start on it. To try it yourself, remove the two chip revision lines in `firmware/sdkconfig.defaults` and build in a fresh build folder. This is untested. Expect that the display, flash supply or Wi-Fi will not work right away.

If the board is not found: hold **BOOT**, press **RST** briefly, release **BOOT**, repeat the command. Other causes are a charge-only cable, the wrong USB-C socket or a USB hub. On Linux your user needs access to the port (group `dialout`, on Arch `uucp`).

## 7. Build and flash the firmware

During flashing the display is **not** connected to the heater.

```sh
git clone https://github.com/Bastelix-Lab/dieselheizung-p4.git
cd dieselheizung-p4
cp firmware/main/app_config.h.example firmware/main/app_config.h
```

**Adjust `firmware/main/app_config.h` before building:**

- `APP_AP_PASS`: The password of the device hotspot. The default `heizung12` is public in this repository. Choose your own password with at least 8 characters. The hotspot keeps running hidden even in home network mode. If you want to run the wireless room sensor or the tank scale through the hotspot, the same password must be entered there before building: for the room sensor in `raumfuehler/firmware/components/wlan/include/wlan.h` (`WLAN_HEIZUNG_PASS`), for the tank scale in `tankwaage/firmware/main/device_config.h` (`TW_HEATER_AP_PASSWORD`).
- The seven heater parameters from section 4, unless you prefer to enter them on the device.

Wi-Fi credentials do not belong in this file. They are entered on the device later and are then kept in its storage.

```sh
. /path/to/esp-idf/export.sh
cd firmware
export IDF_COMPONENT_CHECK_NEW_VERSION=0
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

On Windows the line with `export` is different:

| Window | Command |
|---|---|
| Command Prompt (cmd) | `set IDF_COMPONENT_CHECK_NEW_VERSION=0` |
| PowerShell | `$env:IDF_COMPONENT_CHECK_NEW_VERSION = "0"` |

In the Command Prompt, use `copy` instead of `cp` and write the paths with `\`.

Without `IDF_COMPONENT_CHECK_NEW_VERSION=0` the configuration aborts with "Missing required kconfig option". The first build downloads the pinned components from the network and takes a few minutes. `flash` writes the bootloader, partition table and application. `monitor` shows the boot log, you exit it with `Ctrl+]`.

The [boot animation](../boot-animation/README.md) (German) is optional and is flashed separately. The user interface also works without it.

More details on the build and the automated tests are in [BUILD.md](BUILD.md) (German, with an English summary).

## 8. Setup on the bench

Still without the heater, the display on USB only. Without a heater it shows **Bus silent** and blocks start and priming. This is correct.

### 8.1 Hotspot and Wi-Fi

On the first start the display opens its own Wi-Fi network named **Dieselheizung** with your password from `APP_AP_PASS`. Name and password are also shown on the **Overview** display page.

![Overview display page in hotspot mode](images/nachbau/display-uebersicht-hotspot.png)

*The labels in the images on this page are German. The device has an English interface as well, and the text here uses the English names. In this image: "Eigenes WLAN" = hotspot, "kein Netz" = no network.*

*The image shows the factory default password. All images on this page were generated on a PC with demo data.*

1. Join this Wi-Fi network with a phone or laptop. The setup page usually opens by itself, otherwise open `http://192.168.4.1`.
2. Tap the gear icon at the top right, **Connection** tab. It says "Hotspot active · no network saved yet". Tap **Scan networks**, select your Wi-Fi network, enter the password, **Save and restart**. Under **Connection mode**, **Home Wi-Fi** stays selected, even though the hotspot is running right now.

   ![Web interface in the hotspot, Connection tab](images/nachbau/web-einrichtung-hotspot-dialog.png)

   *In this image: "Einstellungen" = Settings, "Verbindung" = Connection, "Verbindungsart" = Connection mode, "Heim-WLAN" = Home Wi-Fi, "Netze suchen" = Scan networks, "Speichern und neu starten" = Save and restart.*

3. After the restart the display can be reached in your network at `http://dieselheizung.local`. If the name does not work, use the IP address. It is shown on the **Overview** display page and in your router.

If the display does not find your Wi-Fi network, it opens the hotspot again: after about 30 seconds at power-on, after about 2 minutes if the network drops during operation. After that it keeps looking for your Wi-Fi network every 5 minutes.

Check the signal strength at the later installation location (web interface, Wi-Fi row). Better than −70 dBm is good, worse than −85 dBm is too weak. Metal near the board costs a lot of signal.

### 8.2 Change the PIN

Heater parameters and firmware updates are protected by a PIN. The factory PIN is **1688**, as in the menu of the original controller, and so it is also public in this repository. Change it under **Settings**, **Protected** tab, **Change PIN**. It applies to the display and the web interface. If you lose the PIN, the only way out is flashing again over USB with erased storage, and all settings are lost in the process.

### 8.3 Enter the heater parameters

Under **Settings**, **Protected** tab (enter the PIN, **Unlock**), enter or check the values from section 4.

![Protected tab with the heater parameters](images/nachbau/web-einstellungen-geschuetzt-fenster.png)

*In this image: "Geschützt" = Protected, "Förderpumpe" = Fuel pump, "Gebläse" = Fan, "Untere Grenze" / "Obere Grenze" = Lower limit / Upper limit, "Betriebsspannung" = Supply voltage, "Drehzahlsensor" = Fan speed sensor, "Glühkerze" = Glow plug, "Werte an die Heizung übertragen" = Send settings to heater, "PIN ändern" = Change PIN.*

There is no save button here: every tap on **−**, **+** or a selection is saved immediately. If you change a value later with the heater connected, the heater also stores it permanently. So enter the values exactly as they appear in the original menu. You normally do not need the **Send settings to heater** button.

### 8.4 Tank

Without a known fuel level the controller blocks every start, including through MQTT and schedules. Under **Settings**, **Tank & consumption** tab:

1. Under **Tank and scale**, leave the fuel level source at **Manual**, enter the **Maximum tank capacity** in litres and tap **Save tank settings**.
2. Under **Manage fuel level**, enter the current amount in litres and tap **Set current fuel remaining**.

![Tank and consumption tab](images/nachbau/web-einstellungen-tank-verbrauch-fenster.png)

*In this image: "Tank & Verbrauch" = Tank & consumption, "Tank und Waage" = Tank and scale, "Vorratsquelle" = Fuel level source, "Manuell" = Manual, "Maximaler Tankinhalt (l)" = Maximum tank capacity (l), "Tankkonfiguration speichern" = Save tank settings, "Tankinhalt verwalten" = Manage fuel level, "Aktuellen Tankinhalt setzen" = Set current fuel remaining.*

The controller estimates consumption from the pump frequency. Below 5 % of the tank capacity, new starts and priming are blocked, a running heating operation continues. The estimate is uncalibrated and does not replace a level measurement. More on this in [BEDIENUNG.md](BEDIENUNG.md) (German).

### 8.5 Room temperature and fallback frequency

In thermostat mode the controller regulates to a room temperature: reported from outside (MQTT, wireless room sensor) or from the sensor in the device. You set which sensor regulates under **Settings**, **Heater** tab.

If every source fails, a running heater keeps running at a fixed **fallback frequency**, without temperature control. Set it explicitly under **Settings**, **Heater** tab, **Frost protection if sensors fail**. Choose a small value near the lower pump limit that suits your room.

You calibrate the sensor in the device against a reference thermometer (**Sensor names and calibration**).

### 8.6 Time, language, MQTT

- In the home network the clock sets itself, the real-time clock keeps the time without a network. In pure hotspot mode: **Settings**, **Heater** tab, **Set clock from browser**.
- You choose German or English on the display and in the web interface.
- For Home Assistant or another home automation system, enter the MQTT broker under **Settings**, **Connection** tab. Details in [HOME_ASSISTANT.md](HOME_ASSISTANT.md) (German, with an English summary) and [API.md](API.md) (German, with an English summary).

## 9. Wi-Fi module (C6): update needed?

Wi-Fi runs through a second chip on the board, an ESP32-C6 with its own firmware (ESP-Hosted) from the board manufacturer. The web interface shows which version runs on your board under **Settings**, **Maintenance** tab, **Wi-Fi module (C6)**.

No update is needed for a first run. The experience on a single board:

- With the shipped version 2.3.2 the Wi-Fi worked, but there were occasional permanent dropouts. The controller detects a silent C6 and restarts itself while the heater is stopped.
- After the update to 2.12.11 they became rare: two failures in a good two weeks, both cleared by the restart. The firmware contains a workaround for the suspected cause; its long-term test is still pending.
- Bluetooth reception of the wireless room sensor has only been tested with 2.12.11.

If you want to update: you build the C6 image yourself from pinned sources and flash it through the web interface. The procedure, protection mechanisms and risks are described in [c6-wlan/README.md](../c6-wlan/README.md) (German, with an English summary). A failed C6 update can only be repaired by cable.

## 10. Wiring

The heater and the display are without power during wiring.

### 10.1 The board

![Back of the board with connectors](images/nachbau/board-anschluesse.jpg)

*Back of the board, JP1 on the right with pin 1 at the top. Green: needed. Grey: do not use. Labels in the photo: "Flashen und Versorgung" = flashing and power, "nicht nötig" = not needed, "nicht verwenden" = do not use.*

| Designation | What | What for |
|---|---|---|
| JP1 | Pin header 2 × 13 | Bus line to the heater through the level shifter, clock and sensor |
| USB-C (two sockets) | Power and data connection | For flashing and for power during operation, the socket closer to the pin 1 end of JP1. The second socket is not needed |
| BOOT, RST | two small buttons at the edge | Download mode by hand |
| CN3 | 4-pin connector | not needed, possible alternative for clock and sensor (section 10.3) |

The pin numbers on JP1 and CN3 are connector positions, not GPIO numbers.

**How JP1 is counted:** two rows of 13 pins each. Next to the pin header, "25" is printed on the PCB. Pin 25 is at one end of a row, pin 1 at the other end of the same row. The row of pin 1 holds the odd numbers 1, 3, 5 to 25, the other row the even numbers 2, 4, 6 to 26. So pin 2 is right next to pin 1 in the other row.

![JP1 pinout: bus line on pins 1, 6, 8 and 19, clock and sensor on pins 3, 5, 23 and 25](images/nachbau/jp1-belegung.png)

*Labels in the graphic: "an LV des Pegelwandlers" / "an GND des Pegelwandlers" = to LV / to GND of the level shifter, "Busleitung, Empfang (RX)" = bus line, receive (RX), "Busleitung, Senden (TX)" = bus line, transmit (TX), "Uhr und Sensor" = clock and sensor, "frei" = free, "nicht verwenden" = do not use, "WLAN-Chip" = Wi-Fi chip.*

| JP1 pin | Assignment | Use |
|---|---|---|
| 1, 3 | 3.3 V | Pin 1 to LV of the level shifter, pin 3 for clock and sensor |
| 2, 4 | **5 V** | **do not use** |
| 5, 6 | Ground | Pin 6 to GND of the level shifter, pin 5 for clock and sensor |
| 8 | GPIO33 | Bus line, receive |
| 19 | GPIO32 | Bus line, transmit |
| 23, 25 | I²C SDA, SCL | Clock and sensor |
| 20 to 26 even | Wi-Fi chip | **do not use** |

**Check measurement before wiring:** board on USB only, nothing connected to JP1. Pin 1 against pin 6 must show about 3.3 V, pin 2 against pin 6 about 5 V. If that is not the case, you have miscounted.

The pinout was worked out from the manufacturer's schematic. Where to get the manufacturer's documents is stated in [hardware/guition-jc4880p443/README.md](../hardware/guition-jc4880p443/README.md) (German, with an English summary).

### 10.2 Bus line through the level shifter

The processor does not tolerate 5 V on its inputs. That is why the blue data wire runs through one channel of the level shifter. The other channels stay unused.

On the level shifter the supply pins are called HV (5 V side) and LV (3.3 V side). HV1 and LV1 are the two sides of the same channel. On the Adafruit 757 the board says B1 instead of HV1 and A1 instead of LV1. The module has a GND pin on each side, both are connected on the module.

| From | To the level shifter |
|---|---|
| Heater red (+5 V, measure first) | HV |
| Heater blue (data) | HV1 |
| Heater black (ground) | GND |
| Display JP1 pin 1 (3.3 V) | LV |
| Display JP1 pin 6 (ground) | GND |
| Display JP1 pin 8 (GPIO33, receive) | LV1 |
| Display JP1 pin 19 (GPIO32, transmit) | also LV1 |

```text
Heater                    Level shifter               Display JP1

red    (+5 V) ----------- HV
blue   (data) ----------- HV1 ======= LV1 ----+------ Pin 8  (GPIO33)
                                              +------ Pin 19 (GPIO32)
                          LV  ----------------------- Pin 1  (3.3 V)
black  (ground) --------- GND ----------------------- Pin 6  (ground)

separate 5 V supply --------------------------------- USB-C of the display
```

The receive pin and the transmit pin are both on LV1. This is correct: the bus has only one data line for both directions. In the firmware the transmit pin works as open drain and only pulls the line to ground.

The red wire only supplies the 5 V side of the level shifter. It is not connected to the 5 V supply of the display. The grounds of the heater, level shifter and display, on the other hand, must be connected.

For the heater side you cut open the extension cable. You need the end that fits into the heater's wiring harness, that is, where the original controller is normally plugged in. The wire colours of the extension can differ from red, black, blue. So assign the wires with the continuity check in section 10.5, not by the colour of the extension and not by the measured voltage. Keep the wires short for the first attempt.

### 10.3 Real-time clock and temperature sensor (optional)

Both modules sit on the I²C bus and are connected to JP1 in parallel.

| JP1 pin | Signal | DS3231 | SHT4x / SHT3x |
|---|---|---|---|
| 3 | 3.3 V | VCC | VIN or VCC |
| 5 | Ground | GND | GND |
| 23 | SDA | SDA | SDA |
| 25 | SCL | SCL | SCL |

JP1 has no separate pin for the second module. The clock module ZS-042 has a second row of pins on the opposite side (SCL, SDA, VCC, GND) where you can connect the sensor. Otherwise branch the four wires with a short piece of wire and insulate the solder joints.

- Run the real-time clock on 3.3 V, not on 5 V. Then a normal CR2032 is safe. The ZS-042 module has a charging circuit for the coin cell that only becomes active at 5 V.
- Place the temperature sensor as far away from the display as possible, for example on a 20 to 30 cm cable. The board warms up in operation and otherwise distorts the measurement.
- **CN3** carries the same signals (pin 1 ground, pin 2 3.3 V, pin 3 SCL, pin 4 SDA). This route has not been tested. Qwiic and STEMMA QT cables fit mechanically but have SDA and SCL in a different order and do not work there.

### 10.4 Powering the display

The display gets its own 5 V over USB-C, with at least 2 A.

- Do not power it from the red wire. It only delivers a small current for a simple control panel.
- Do not feed power into the 5 V pins of JP1 (pins 2 and 4).
- A PC USB port is enough for flashing and setup. In continuous operation it led to shutdowns due to undervoltage.

### 10.5 Assign the wires and measure

**The supply wire and the data wire both show about 5 V against ground. A voltmeter cannot tell them apart.** If they are swapped, the transmit pin pulls the heater's 5 V supply to ground through the level shifter. That can damage the heater, the level shifter and the display. So assign the wires first, then measure.

**Step 1: Assign the wires, everything without power.**

1. Cut power to the heater and unplug the original controller. On the connector of the heater's wiring harness, look up which cavity holds the red, the black and the blue wire, and draw it.
2. Hold the cut extension cable next to it, do not plug it in yet. Which of its three contacts meets which cavity when plugged together? Seen from the front they are mirrored.
3. With a continuity tester, measure from each of these contacts to the open wire end and label the end: red (+5 V), black (ground), blue (data). Only one wire end may show continuity each time.

If the heater's wiring harness has colours other than red, black and blue, the wires cannot be assigned this way. Then do not guess and do not connect anything.

**Step 2: Check the voltages.** Heater powered, original controller unplugged, this controller **not** connected yet. The wire ends must not touch each other. Plug the cut extension cable into the heater's wiring harness and measure at the open wire ends:

1. **Ground (black):** The other two wires show a positive voltage against it.
2. **Supply (red) against ground:** 4.5 to 5.5 V. If the value is outside this range, do not continue. If a wire shows the vehicle voltage (12 or 24 V), the heater does not fit.
3. **Data (blue) against ground:** also about 5 V. This is the idle level, the pull-up is in the control unit.

This measurement confirms ground and the voltage level, but not which wire is red and which is blue. Only step 1 tells you that. If something does not match, do not continue. Then cut power to the heater again and only then do the wiring.

## 11. Connecting to the heater and first start

### 11.1 Plugging in

1. Switch the heater off normally and wait for the cool-down (run-on) to finish.
2. Cut power to the heater and the display.
3. Unplug the original controller and keep it.
4. Plug your own cable assembly into the heater.
5. Switch on the heater (supply), then the display.

### 11.2 Watch, do not operate

After a few seconds **Bus OK** must appear: on the display in the footer of the operating page, in the web interface at the top right.

![Display with the heater stopped and Bus OK](images/nachbau/display-betrieb-bereit.png)

*In this image: "Aus/Standby" = Off/Standby, "Stopp" = Stop, "Spannung" = Voltage, "Wärmetauscher" = Heat exchanger, "Glühkerze" = Glow plug.*

Check whether the values are plausible:

- voltage roughly like your vehicle voltage
- state **Off/Standby**
- heat exchanger temperature roughly ambient temperature
- no error code
- the **Protected** tab still shows the values from your notes

If **Bus silent** appears, or **no response** in the web interface, see section 12.

### 11.3 First start

Outdoors, under supervision, with a clear exhaust:

1. If the fuel line is empty (new heater, tank run dry): Priming under **Settings**, **Maintenance** tab, hold the button down. The pump ticks audibly. One button press holds for 30 seconds at most, an empty line often needs several passes. Stop as soon as the diesel arrives at the heater without air bubbles.
2. Press **Start**. The heater goes through preheating and ignition and reports **Running** after a few minutes. Without a room temperature it runs at the fallback frequency from section 8.5.
3. Watch for a few minutes: rising heat exchanger temperature, no dense smoke. A new heater smokes for a while during its first run.
4. Press **Stop** and wait for the cool-down (run-on) until **Off/Standby**. Depending on the heater it takes a few minutes. Do not switch off the heater's supply during this time.

A failed start the first time is normal with an empty line. The heater tries again by itself. If an error code stays, see section 12.

## 12. Troubleshooting

### 12.1 Bus silent

![Display with a silent bus](images/nachbau/display-betrieb-bus-still.png)

*In this image: "Bus still" = Bus silent, "Keine Antwort" = No response.*

If the heater does not answer, check in this order:

1. The heater has power, the connector is seated.
2. Ground: black wire, GND on the level shifter and JP1 pin 6 connected.
3. Voltages at the level shifter against ground: about 5 V on HV, 3.3 V on LV. At idle also about 5 V on HV1 and 3.3 V on LV1. If HV and LV are swapped, you will notice it here.
4. Blue wire on HV1, JP1 pin 8 and pin 19 both on LV1.
5. Original controller unplugged.
6. If all of that is right and the bus stays silent, your heater probably speaks a different protocol (section 1).

**Bus silent while the heater is burning:** The controller keeps sending stop, but it is not certain that it arrives. Do not cut power to the heater. Instead unplug the controller's connector at the heater, plug in the original controller and switch off there. Wait for the cool-down (run-on) to finish.

### 12.2 Heater error codes

The controller shows the codes like the original controller.

| Code | Meaning | Typical cause |
|---|---|---|
| E-01 | Undervoltage | Weak battery, supply wire too thin, poor contact |
| E-02 | Overvoltage | Charger, wrong supply voltage set |
| E-03 | Glow plug | Glow plug defective or not connected |
| E-04 | Fuel pump | Pump or its wiring |
| E-05 | Overheating | Air intake or outlet opening covered |
| E-06 | Fan motor | Fan blocked, fan speed sensor (SN-1/SN-2) wrong |
| E-07 | No connection to the control panel | Data line interrupted or controller restarted |
| E-08 | Flame out | no fuel, air in the line, tank empty |
| E-09 | Temperature sensor | Sensor in the heater defective |

E-07 can be shown after a restart of the controller or a short interruption of the line, even though everything is running now. If the controller reports **Bus OK**, there is nothing to do.

After two unsuccessful start attempts in a row, do not keep trying. With ignition problems, diesel collects in the combustion chamber. Find the cause first.

### 12.3 Start does not work

A start is only accepted if all conditions are met:

- **Bus OK** and the heater is stopped (Off/Standby)
- fuel level known and above 5 %
- no priming and no update active, cool-down (run-on) finished
- with local automation switched on, the button, web page and MQTT do not accept a start, the automation then starts by itself based on temperature

The web interface usually shows the reason directly.

### 12.4 Diagnostics

Under **Settings**, **Diagnostics** tab, you can view the latest messages and the data traffic with the heater and download them as a ZIP. The diagnostics log is lost on a restart; only the last messages before it are kept and included in the ZIP, except after a power loss.

## 13. Updates and going back to the original

**Update over Wi-Fi:** Switch off the heater and wait for the cool-down (run-on) to finish. Then **Settings**, **Maintenance** tab, **Update firmware**, select the file `firmware/build/dieselheizung-fw.bin` from your new build and enter the PIN. The controller only accepts an update while the heater is stopped. All settings are kept. If the new version does not start completely, the device falls back to the previous one.

**Update over USB:** `idf.py -p PORT flash` with the heater connector unplugged. The settings are kept as long as you do not erase the storage (`erase-flash`).

**Back to the original controller:** Stop the heater through the controller, wait for the cool-down (run-on) to finish, cut power to the heater, unplug the controller's cable assembly, plug in the original controller. If you changed heater parameters in this controller, the heater has stored them. According to the protocol description, however, the original LCD controller sends its own values again and the heater accepts them. Check them there in the protected menu.
