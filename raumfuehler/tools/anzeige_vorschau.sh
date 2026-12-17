#!/bin/bash
# =====================================================================
# Baut das Display-Bild am PC und legt es als PNG neben dieses Skript.
#
#     tools/anzeige_vorschau.sh
#
# Braucht nur gcc und Pillow — kein ESP-IDF, kein Geraet. Das geht, weil
# die Zeichen- und Layoutschicht bewusst nichts aus dem IDF benutzt.
# =====================================================================
set -euo pipefail

HIER="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FW="$HIER/../firmware"
BAU="$(mktemp -d)"
trap 'rm -rf "$BAU"' EXIT

gcc -std=c11 -Wall -Wextra -O1 \
    -I "$FW/components/epaper/include" \
    -I "$FW/components/anzeige/include" \
    -o "$BAU/vorschau" \
    "$HIER/anzeige_vorschau.c" \
    "$FW/components/epaper/zeichnen.c" \
    "$FW/components/anzeige/anzeige.c" \
    -lm

"$BAU/vorschau" "$BAU" > /dev/null

# Die Einzelbilder untereinander, dreifach vergroessert und beschriftet.
# Ein Blatt statt sieben Dateien: Die Faelle vergleicht man nebeneinander,
# nicht nacheinander.
python3 - "$BAU" "$HIER/anzeige_vorschau.png" <<'PY'
import glob, os, sys
from PIL import Image, ImageDraw

quelle, ziel = sys.argv[1], sys.argv[2]
bilder = sorted(glob.glob(os.path.join(quelle, "*.pbm")))
if not bilder:
    sys.exit("keine Bilder erzeugt")

SKALA, BESCHRIFTUNG, LUFT = 3, 16, 10
b, h = Image.open(bilder[0]).size
blatt = Image.new("L", (b * SKALA + 2 * LUFT,
                        (h * SKALA + BESCHRIFTUNG + LUFT) * len(bilder) + LUFT), 200)
d = ImageDraw.Draw(blatt)

for i, pfad in enumerate(bilder):
    y = LUFT + i * (h * SKALA + BESCHRIFTUNG + LUFT)
    d.text((LUFT, y), os.path.basename(pfad)[:-4], fill=0)
    # Nicht selbst invertieren: Im PBM heisst 1 "schwarz", und genau so
    # laedt Pillow es auch. Ein zusaetzliches Umdrehen ergaebe ein
    # Negativ — und das sieht auf den ersten Blick nach einem Fehler im
    # Layout aus, wo keiner ist.
    bild = Image.open(pfad).convert("L")
    blatt.paste(bild.resize((b * SKALA, h * SKALA), Image.NEAREST),
                (LUFT, y + BESCHRIFTUNG))
    # Rahmen, damit der weisse Displayrand vom Blatt zu unterscheiden ist
    d.rectangle([LUFT - 1, y + BESCHRIFTUNG - 1,
                 LUFT + b * SKALA, y + BESCHRIFTUNG + h * SKALA], outline=0)

blatt.save(ziel)
print(ziel)
PY
