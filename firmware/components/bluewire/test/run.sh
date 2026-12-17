#!/bin/sh
# Protokoll-Selbsttest auf dem PC laufen lassen — ohne ESP-IDF, ohne Hardware.
#
#   ./run.sh
#
# Sinnvoll nach jeder Aenderung am Protokoll-Kern: der Test prueft die
# CRC-Rechnung und den Frame-Aufbau gegen echte, mitgeschnittene Frames
# eines Original-Bedienteils (abgedruckt in Ray Jones' Protokolldokument,
# siehe protokoll_v9.txt) — inklusive der originalen Pruefsummen. Nur so
# wird wirklich etwas bewiesen; setzt der Test die Pruefsumme selbst,
# bestaetigt er nur sich selbst.
#
# Rueckgabewert 0 = alles gut, sonst die Zahl der fehlgeschlagenen Pruefungen.
set -e

hier=$(dirname "$0")
kern=$hier/..
bau=$(mktemp -d)
trap 'rm -rf "$bau"' EXIT

cat > "$bau/main.c" <<'EOF'
int bluewire_selftest(void);
int main(void) { return bluewire_selftest(); }
EOF

cc -std=c11 -Wall -Wextra -Werror \
   -I"$hier" -I"$kern/include" \
   "$bau/main.c" "$kern/bluewire.c" "$kern/bluewire_selftest.c" \
   -o "$bau/selftest"

"$bau/selftest"
