cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(raumfuehler_nrf52840)

# Gemeinsam mit P4 und C3-Fuehler, keine Kopien: Funkformat, Vereinbarung, Bild.
set(p4 ${CMAKE_CURRENT_SOURCE_DIR}/../../firmware/components)
set(c3 ${CMAKE_CURRENT_SOURCE_DIR}/../../raumfuehler/firmware/components)
target_include_directories(app PRIVATE ${p4}/bthome/include ${p4}/fuehlerfunk/include
                                       ${c3}/epaper/include ${c3}/anzeige/include)
target_sources(app PRIVATE src/main.c src/funk.c
                           ${p4}/bthome/bthome.c ${p4}/fuehlerfunk/fuehlerfunk.c
                           ${c3}/epaper/zeichnen.c ${c3}/anzeige/anzeige.c)
if(CONFIG_SOC_POSIX)
  target_sources(app PRIVATE src/hardware_sim.c)
else()
  target_sources(app PRIVATE src/hardware.c)
endif()

if(CONFIG_RAUM_DIAGNOSE)
  target_sources(app PRIVATE src/diagnose.c)
endif()

option(RAUM_USB_ENTKOPPELN "USB-Serviceabbild zum Entfernen der P4-Bindung" OFF)
if(RAUM_USB_ENTKOPPELN)
  target_compile_definitions(app PRIVATE RAUM_USB_ENTKOPPELN)
endif()
