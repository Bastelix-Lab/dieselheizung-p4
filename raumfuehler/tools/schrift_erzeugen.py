#!/usr/bin/env python3
# =====================================================================
# Erzeugt die Bitmap-Schriften fuer das E-Paper aus den DejaVu-TTFs.
#
# Warum ein Generator und keine von Hand gepflegten Byte-Tabellen? Weil
# niemand ein 3-kB-Array im Kopf nachrechnet. Wer die Schriftgroesse
# aendern will, aendert hier eine Zahl und laesst das Skript laufen —
# statt in erzeugten Daten zu suchen, die kein Mensch mehr liest.
#
# Erzeugt werden proportionale Schriften (jeder Buchstabe so breit, wie
# er ist). Eine Festbreiten-Schrift waere einfacher, aber "Wohnzimmer"
# in Schreibmaschine sieht auf einem 250 Pixel breiten Display aus wie
# ein Kassenbon — und der Platz fehlt am Ende beim Namen.
#
# Aufruf (aus dem Projektverzeichnis):
#
#     python3 tools/schrift_erzeugen.py
#
# Schreibt die Header nach firmware/components/epaper/include/ und legt
# zur Sichtkontrolle ein PNG im selben Verzeichnis ab wie dieses Skript.
# =====================================================================
import os
import sys

try:
    from PIL import Image, ImageDraw, ImageFont
except ImportError:
    sys.exit("Pillow fehlt:  pip install Pillow")

HIER = os.path.dirname(os.path.abspath(__file__))
ZIEL = os.path.join(HIER, "..", "firmware", "components", "epaper", "include")
TTF = "/usr/share/fonts/truetype/dejavu"

# Ab diesem Grauwert gilt ein Pixel als schwarz. Gerendert wird mit
# Kantenglaettung und danach hart geschwellt — das Display kann nur
# schwarz oder weiss. 128 trifft die Strichbreite am ehesten: hoehere
# Werte fressen duenne Striche weg, niedrigere lassen kleine Schrift
# zulaufen.
SCHWELLE = 128

# Was ueberhaupt darstellbar sein muss. Alles, was hier fehlt, erscheint
# spaeter als leeres Rechteck — deshalb lieber grosszuegig.
ASCII = "".join(chr(c) for c in range(0x20, 0x7F))

# Der Gedankenstrich muss mit hinein, obwohl er nach Feinheit aussieht:
# Ohne ihn steht in "Fest-Hz — regelt nicht" ein leeres Kaestchen, und
# das liest sich wie ein Anzeigefehler. Ein Bindestrich waere hier
# falsch, weil daneben schon "Fest-Hz" mit einem steht.
DEUTSCH = "°ÄÖÜäöüß·–—"

# Die grosse Schrift zeigt ausschliesslich die Ist-Temperatur. Buchstaben
# braucht sie nicht, und jedes weggelassene Zeichen spart Flash: eine
# Ziffer in dieser Groesse wiegt rund 300 Byte.
ZIFFERN = "0123456789,.-"

SCHRIFTEN = [
    # (Name im C-Code, TTF-Datei, Pixelgroesse, Zeichenvorrat)
    ("schrift_klein",  "DejaVuSans.ttf",       13, ASCII + DEUTSCH),
    ("schrift_mittel", "DejaVuSans-Bold.ttf",  20, ASCII + DEUTSCH),
    # 52 px ist ausgereizt, nicht gegriffen: "-12,3" ist die breiteste
    # Temperatur, die vorkommen kann, und die braucht damit 160 der 250
    # Pixel. Groesser gesetzt, draengt sie die Soll-Spalte vom Bild.
    ("schrift_gross",  "DejaVuSans-Bold.ttf",  52, ZIFFERN + " "),
]


def glyph_rendern(font, zeichen, rand):
    """Ein Zeichen rastern und auf seinen Tintenbereich zuschneiden.

    Gezeichnet wird in ein grosszuegiges Feld und danach die tatsaechlich
    beschriebene Flaeche gesucht, statt den Metriken von Pillow zu
    glauben: deren Bezugspunkt hat sich zwischen den Versionen mehrfach
    verschoben. Selbst nachsehen ist eine Zeile mehr und gilt immer.
    """
    kante = rand * 3
    bild = Image.new("L", (kante, kante), 0)
    ImageDraw.Draw(bild).text((rand, rand), zeichen, font=font, fill=255, anchor="la")

    bild = bild.point(lambda w: 255 if w >= SCHWELLE else 0, mode="1")
    kasten = bild.getbbox()
    vorschub = round(font.getlength(zeichen))

    if kasten is None:  # Leerzeichen: kein Pixel, aber Vorschub
        return None, 0, 0, 0, 0, vorschub

    x0, y0, x1, y1 = kasten
    zugeschnitten = bild.crop(kasten)
    # links/oben sind der Versatz zum Zeilenanfang bzw. zur Oberkante der
    # Zeile — ohne sie saessen Buchstaben mit Unterlaenge zu hoch und
    # Anfuehrungszeichen auf der Grundlinie.
    return zugeschnitten, x1 - x0, y1 - y0, x0 - rand, y0 - rand, vorschub


def als_bits(bild, breite, hoehe):
    """1 bpp, zeilenweise, jede Zeile auf volle Bytes aufgefuellt.

    Aufgefuellt wird, weil der Zeichencode dann pro Zeile rechnen kann
    statt Bit fuer Bit durchzuzaehlen. Der Verschnitt betraegt im Mittel
    ein halbes Byte je Zeile — bei dieser Datenmenge kein Thema.
    """
    pro_zeile = (breite + 7) // 8
    daten = bytearray(pro_zeile * hoehe)
    px = bild.load()
    for y in range(hoehe):
        for x in range(breite):
            if px[x, y]:
                daten[y * pro_zeile + (x >> 3)] |= 0x80 >> (x & 7)
    return daten


def header_schreiben(name, ttf, groesse, zeichen):
    font = ImageFont.truetype(os.path.join(TTF, ttf), groesse)
    hoch, tief = font.getmetrics()

    glyphen, punkte = [], bytearray()
    # Sortiert, weil der Zeichencode die Glyphe binaer sucht. Bei 100
    # Zeichen waere lineares Suchen auch nicht teuer — aber die grosse
    # Schrift wird fuer jede Ziffer neu gesucht, und das mehrmals je
    # Bildaufbau.
    for z in sorted(set(zeichen)):
        bild, breite, hoehe, links, oben, vorschub = glyph_rendern(font, z, groesse)
        versatz = len(punkte)
        if bild is not None:
            punkte += als_bits(bild, breite, hoehe)
        glyphen.append((ord(z), breite, hoehe, links, oben, vorschub, versatz, z))

    pfad = os.path.join(ZIEL, name + ".h")
    with open(pfad, "w", encoding="utf-8") as f:
        f.write(f"""// =====================================================================
// {name} — {ttf}, {groesse} px
//
// ERZEUGT von tools/schrift_erzeugen.py. Nicht von Hand aendern:
// beim naechsten Lauf ist die Aenderung wieder weg. Wer die Schrift
// anpassen will, aendert die Tabelle im Skript und laesst es laufen.
//
// Zeichenvorrat: {len(glyphen)} Zeichen, Bitmapdaten {len(punkte)} Byte.
// =====================================================================
#pragma once

#include "zeichnen.h"

static const uint8_t {name}_punkte[] = {{
""")
        for i in range(0, len(punkte), 16):
            f.write("    " + " ".join(f"0x{b:02X}," for b in punkte[i:i + 16]) + "\n")
        f.write("};\n\nstatic const schrift_glyph_t " + name + "_glyphen[] = {\n")
        for cp, br, ho, li, ob, vor, ver, z in glyphen:
            sicht = z if z.isprintable() and z != " " else "SP"
            # Block- statt Zeilenkommentar, weil sonst ausgerechnet der
            # Backslash die naechste Zeile verschluckt: "// \" setzt den
            # Kommentar fort, und damit faellt eine Glyphe stumm aus der
            # Tabelle. Ein einzelnes Zeichen kann "*/" nie bilden.
            f.write(f"    {{ 0x{cp:04X}, {br:3d}, {ho:3d}, {li:4d}, {ob:4d}, "
                    f"{vor:3d}, {ver:5d} }},  /* {sicht} */\n")
        f.write(f"""}};

static const schrift_t {name} = {{
    .glyphen     = {name}_glyphen,
    .anzahl      = sizeof({name}_glyphen) / sizeof({name}_glyphen[0]),
    .punkte      = {name}_punkte,
    .zeilenhoehe = {hoch + tief},
    .grundlinie  = {hoch},
}};
""")
    print(f"{name}: {len(glyphen)} Zeichen, {len(punkte)} Byte Bitmap, "
          f"Zeilenhoehe {hoch + tief} → {os.path.relpath(pfad, HIER + '/..')}")
    return font


def vorschau(fonts):
    """Ein PNG in Displaygroesse, damit man die Schriftgroessen sieht,
    bevor das Geraet sie zeigt. Das ist keine Vorschau des Layouts —
    nur der Groessenvergleich."""
    bild = Image.new("1", (250, 122), 1)
    d = ImageDraw.Draw(bild)
    d.text((3, 0), "Wohnzimmer", font=fonts[0], fill=0)
    d.text((3, 18), "22,4", font=fonts[2], fill=0)
    d.text((160, 30), "21 °C", font=fonts[1], fill=0)
    d.text((3, 105), "meldet, regelt aber nicht", font=fonts[0], fill=0)
    pfad = os.path.join(HIER, "schrift_vorschau.png")
    bild.resize((750, 366), Image.NEAREST).save(pfad)
    print(f"Vorschau: {os.path.relpath(pfad, HIER + '/..')}")


if __name__ == "__main__":
    os.makedirs(ZIEL, exist_ok=True)
    vorschau([header_schreiben(*s) for s in SCHRIFTEN])
