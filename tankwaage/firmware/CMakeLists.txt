cmake_minimum_required(VERSION 3.5)
# MQTT is optional at runtime; no CoAP or Tasmota component is used.
set(EXCLUDE_COMPONENTS coap)
set(COMPONENTS main esptool_py bootloader partition_table)
set(PROJECT_VER "2026.11.03-test4")
option(TANKWAAGE_GENERIC_BUILD "Ignore any private device seed" OFF)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(tankwaage)
include(compat/http_redirect_guard.cmake)
