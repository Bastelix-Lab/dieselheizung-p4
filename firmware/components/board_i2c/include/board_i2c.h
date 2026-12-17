// =====================================================================
// Gemeinsamer I2C-Bus des Guition JC4880P443 (SDA=GPIO7, SCL=GPIO8).
//
// Am selben Bus haengen mehrere Teilnehmer, deshalb darf ihn keiner
// exklusiv anlegen:
//   0x5D (bzw. 0x14)  Touch GT911, auf dem Board verloetet
//   0x68              RTC DS3231 (Steckmodul)
//   0x57              EEPROM AT24C32 auf demselben RTC-Modul
//   0x44 (bzw. 0x45)  Raumfuehler SHT3x/SHT4x (Steckmodul, optional)
// =====================================================================
#pragma once

#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_I2C_SDA_PIN   7
#define BOARD_I2C_SCL_PIN   8

// Liefert das Bus-Handle und legt den Bus beim ersten Aufruf an.
// Mehrfachaufrufe sind erlaubt (idempotent). NULL, wenn der Bus nicht
// eingerichtet werden konnte.
i2c_master_bus_handle_t board_i2c_bus(void);

#ifdef __cplusplus
}
#endif
