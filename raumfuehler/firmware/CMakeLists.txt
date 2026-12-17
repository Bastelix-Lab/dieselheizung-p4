cmake_minimum_required(VERSION 3.16)
# bthome liegt beim P4: Sender und Empfaenger muessen dasselbe Funkformat
# sprechen, deshalb gibt es den Code nur einmal.
set(EXTRA_COMPONENT_DIRS components/ ../../firmware/components/bthome)
set(PROJECT_VER "2026.12.03-test5")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(diesel-thermostat-fw)
