# Diesel heater controller with ESP32-P4

[Deutsch](README.md) · [Build guide](docs/NACHBAU.en.md) · [Project page](https://bastelix-lab.com/en/project/dieselheizung)

A replacement control panel for a Chinese diesel air heater with the **Blue-Wire bus**: 4.3-inch touchscreen, a web interface served by the device, MQTT for Home Assistant and an HTTP API. It replaces the original controller and needs no cloud.

| Original controller (own photograph) | New touch interface (rendered on a PC, demo data) |
|---|---|
| ![Original control panel with its display illuminated](docs/images/original-bedienteil-anzeige.jpg) | ![Operation page of the touch interface in English](docs/images/dieselheizung-p4-betrieb-demo-en.png) |

## Does it fit my heater?

Only if your heater speaks the Blue-Wire protocol. Indications: three wires between controller and heater (red, black, blue), a controller with an LCD and a protected menu behind the PIN 1688, and a triangular 3-pin connector. Newer Vevor heaters and units operated only through an app do not fit. How to check before buying anything is described in the [build guide, section 1](docs/NACHBAU.en.md#1-does-your-heater-fit).

This is **not a universal controller for every diesel heater**.

## Status

The first run on the real heater was at the end of October 2026. Since November the controller has been running regularly on a single 12 V heater, for several weeks also unattended with local automatic heating and in frost. It is tested on the **Guition JC4880P443** board with ESP32-P4 chip revision **v1.3**; boards with revision v3.x, 24 V heaters and other heaters are untested.

This is a working development state of a hobby project, not a formal release. There are no ready-made firmware files, devices or kits. Recent changes are listed in the [changelog](CHANGELOG.md) (German).

## Safety

This controller operates a fuel-burning heater. Mistakes in wiring or software can cause fire, exhaust gas indoors or damage to the heater. The controller is not a safety component. Building and operating it is at your own risk and without warranty. A CO alarm in the heated room is mandatory.

The web interface has no login: anyone on the same network can start and stop the heater. Change the hotspot password before flashing and the PIN afterwards. Both factory defaults are public in this repository. The full notes are in the [build guide, section 2](docs/NACHBAU.en.md#2-safety).

## Building your own

The [build guide](docs/NACHBAU.en.md) takes you through these steps in order:

1. Check the heater and read the heater parameters from the original controller
2. Get the parts (display board, level shifter, extension cable, 5 V supply, CO alarm)
3. Set up ESP-IDF 5.5.5 and check the chip revision of your board
4. Build the firmware and flash it over USB
5. Set up on the bench: Wi-Fi, PIN, heater parameters, tank
6. Wire it, connect it, first supervised start

Short version of the build for those who know ESP-IDF:

```sh
. /path/to/esp-idf/export.sh
cp firmware/main/app_config.h.example firmware/main/app_config.h   # change the hotspot password
cd firmware
export IDF_COMPONENT_CHECK_NEW_VERSION=0
idf.py build
idf.py -p /dev/ttyACM0 flash monitor                               # heater not connected
```

## Features

- Touch interface with pages for operation, automatic heating, timer, settings, service and overview, in German and English.
- Web interface served by the device, usable on a phone.
- Thermostat, gentle control or a fixed pump frequency. Gentle control works over a 4 °C band and changes the demand by at most 0.1 Hz per 10 seconds.
- [Local automatic heating](docs/AUTOMATIK.md) with switch-on and switch-off thresholds, minimum run time and minimum pause, without Home Assistant.
- Four weekly schedules with a battery-backed clock (DS3231), alternatively time from the network or the browser.
- If all room sensors fail, a running heater continues at a configured fallback frequency without temperature control.
- [MQTT with Home Assistant discovery](docs/HOME_ASSISTANT.md), [HTTP API and WebSocket](docs/API.md).
- Fuel consumption estimate per heater cycle and a tracked tank level, manual or with a scale. Below 5 % tank level new starts are blocked.
- On-board sensor (SHT3x or SHT4x) for temperature and humidity.
- Diagnostics with log and bus capture as a ZIP, firmware update over Wi-Fi while the heater is stopped, with fallback to the previous version.
- Optional: wireless room sensor with SHT40 and e-paper, reporting over Bluetooth, based on the [nRF52840](raumfuehler-nrf52840/README.md) (Bluetooth only) or the [ESP32-C3](raumfuehler/README.md).
- Optional: [tank scale](tankwaage/README.md) with ESP8266 and HX711.

More views: [display and web screenshots](docs/SCREENSHOTS.md) · [photos of the original controller](docs/HARDWARE_PHOTOS.md)

## Hardware

| Part | Setup used |
|---|---|
| Touch display | Guition JC4880P443, ESP32-P4 with ESP32-C6, 4.3 inch, 800 × 480 landscape |
| Heater bus | Blue-Wire, three wires, one data line, UART at 25,000 baud |
| Level shifting | one channel of a bidirectional BSS138 module, 3.3 V ↔ 5 V |
| Power | separate 5 V over USB-C, common ground with the heater |
| Temperature | on-board sensor (SHT3x/SHT4x), wireless room sensor or MQTT |
| Clock | DS3231 on the I²C bus |

The Guition board uses different pins from similar-looking Waveshare boards. The heater's 12/24 V supply must never be connected to the bus adapter. Wiring with photo and pinout: [build guide, section 10](docs/NACHBAU.en.md#10-wiring).

## Repository layout

```text
firmware/         ESP-IDF firmware for the controller (ESP32-P4)
c6-wlan/          firmware update for the board's Wi-Fi chip (ESP32-C6)
raumfuehler/      optional wireless room sensor (ESP32-C3)
raumfuehler-nrf52840/  Bluetooth-only room sensor (nRF52840)
tankwaage/        optional tank scale (ESP8266, HX711)
esphome/          sniffer and heater emulator for checking the protocol
emulator/         simple heater model for the emulator and the tests
tests/            tests that run on a PC
tools/            check script for the license inventory
docs/             build guide, operation, interfaces, images, license notices
boot-animation/   optional boot animation
home-assistant/   example for Home Assistant
hardware/         sources for board and pinout
```

Most of the documentation is German; the build guide is available in English and several other pages end with an English summary. Identifiers and comments in the code and the field names of the API are mostly German.

## Tests

```sh
npm ci --prefix tests
sh tests/run.sh
```

The tests run on a PC and cover bus frames, interlocks, schedules, control, consumption, the web interface and language switching. Requirements and details: [docs/BUILD.md](docs/BUILD.md).

## Questions and contributions

Please report bugs and questions as an issue in this repository. I do custom adaptations through Fiverr: https://www.fiverr.com/bastelixiot

The companion app that uses the same API is not published.

## License

Private, noncommercial use, modification and sharing are allowed ([PolyForm Noncommercial 1.0.0](LICENSE.md)); commercial use is not. This is not an open-source license as defined by the OSI. Third-party components and fonts keep their own licenses: [license status](LICENSE-STATUS.md) · [origin and third-party components](docs/THIRD_PARTY.md).
