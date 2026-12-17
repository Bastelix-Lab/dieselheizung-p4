# Erzeugt die Ladebalken-Overlay-Frames (RGBA, 800x480) im Glass-Stil
# der Weboberflaeche: milchige Spur, Akzent-Fuellung mit Verlauf + Glow.
from PIL import Image, ImageDraw, ImageFilter
import os, sys

BREITE, HOEHE = 800, 480
FRAMES = 156                    # 6,5 s bei 24 fps
AUS = sys.argv[1] if len(sys.argv) > 1 else "bar_frames"

# Balkengeometrie (unten mittig)
B_W, B_H = 420, 12
B_X = (BREITE - B_W) // 2
B_Y = 436
R = B_H // 2

AKZENT      = (111, 157, 255)    # #6f9dff
AKZENT_HELL = (157, 188, 255)    # #9dbcff

os.makedirs(AUS, exist_ok=True)

def verlauf_fuellung(w):
    """Fuellbalken mit horizontalem Verlauf Akzent -> Akzent-hell."""
    f = Image.new("RGBA", (max(w, 2), B_H), (0, 0, 0, 0))
    d = ImageDraw.Draw(f)
    for x in range(f.width):
        t = x / max(f.width - 1, 1)
        c = tuple(int(a + (b - a) * t) for a, b in zip(AKZENT, AKZENT_HELL))
        d.line([(x, 0), (x, B_H)], fill=c + (235,))
    # runde Enden ausstanzen
    maske = Image.new("L", f.size, 0)
    ImageDraw.Draw(maske).rounded_rectangle([0, 0, f.width - 1, B_H - 1], R, fill=255)
    f.putalpha(Image.composite(f.getchannel("A"), Image.new("L", f.size, 0), maske))
    return f

# Der Balken ist bei 4,5 s voll (Frame 108) — danach bleibt er stehen,
# waehrend das Video ausblendet (fade im ffmpeg-Schritt).
VOLL_BEI = 150

for i in range(FRAMES):
    p = min(1.0, i / (VOLL_BEI - 1))
    img = Image.new("RGBA", (BREITE, HOEHE), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # Spur: dunkles Milchglas mit feinem hellen Rand + Innenlicht oben
    d.rounded_rectangle([B_X, B_Y, B_X + B_W, B_Y + B_H], R,
                        fill=(255, 255, 255, 26), outline=(255, 255, 255, 46))
    d.line([(B_X + R, B_Y + 1), (B_X + B_W - R, B_Y + 1)], fill=(255, 255, 255, 40))

    w = int(B_W * p)
    if w > 3:
        fuellung = verlauf_fuellung(w)
        # Glow: dieselbe Form, aufgeblasen und weichgezeichnet
        glow = Image.new("RGBA", (BREITE, HOEHE), (0, 0, 0, 0))
        ImageDraw.Draw(glow).rounded_rectangle(
            [B_X - 4, B_Y - 4, B_X + w + 4, B_Y + B_H + 4], R + 4,
            fill=AKZENT + (70,))
        glow = glow.filter(ImageFilter.GaussianBlur(6))
        img = Image.alpha_composite(img, glow)
        img.paste(fuellung, (B_X, B_Y), fuellung)
        d = ImageDraw.Draw(img)
        # Glanzlinie auf der Fuellung
        if w > 2 * R:
            d.line([(B_X + R, B_Y + 2), (B_X + w - R, B_Y + 2)],
                   fill=(255, 255, 255, 110))

    img.save(f"{AUS}/bar_{i:04d}.png")

print(f"{FRAMES} Frames -> {AUS}/")
