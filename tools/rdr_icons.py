"""Original icon set for the RDR-AP PopTracker pack (drawn from simple shapes; no game art).

Weapons are side-view silhouettes built from parts (barrel, frame, cylinder, grip, stock, lever, scope, ...),
with a small tag in the corner so look-alike guns can be told apart. Outfits are hat-and-coat figures in the
outfit's colours. Everything is drawn at 4x and scaled down for smooth edges.
"""
import math
from PIL import Image, ImageDraw, ImageFont

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
S = 4            # supersampling
N = 64 * S       # canvas size

STEEL = (52, 52, 58, 255)
DARK = (28, 26, 30, 255)
WOOD = (122, 74, 38, 255)
WOOD_D = (88, 52, 26, 255)
BRASS = (196, 152, 62, 255)
GLASS = (120, 170, 200, 255)

# Tile colours follow the game's own menus (aged paper, brown ink, deep red accents): guns on pale parchment, throwables
# on a warmer paper, outfits on worn leather, Dead Eye in its red. Original drawings, the game's look as inspiration.
GUN_BG = ((240, 228, 196), (210, 188, 142))
BG = {
    "revolver": GUN_BG, "pistol": GUN_BG, "repeater": GUN_BG, "rifle": GUN_BG, "sniper": GUN_BG, "shotgun": GUN_BG,
    "thrown": ((238, 212, 156), (206, 168, 102)),      # throwables: warm paper
    "outfit": ((206, 168, 128), (156, 112, 76)),       # outfits / gangs: worn leather
    "deadeye": ((150, 24, 24), (70, 8, 8)),
}
TILE_EDGE = (92, 62, 40, 255)


def _canvas(kind):
    img = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    top, bottom = BG[kind]
    for y in range(N):          # vertical gradient inside a rounded tile
        f = y / N
        c = tuple(int(top[i] * (1 - f) + bottom[i] * f) for i in range(3)) + (255,)
        d.line([(0, y), (N, y)], fill=c)
    mask = Image.new("L", (N, N), 0)
    ImageDraw.Draw(mask).rounded_rectangle((2 * S, 2 * S, N - 2 * S, N - 2 * S), 11 * S, fill=255)
    tile = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    tile.paste(img, (0, 0), mask)
    d = ImageDraw.Draw(tile)
    d.rounded_rectangle((2 * S, 2 * S, N - 2 * S, N - 2 * S), 11 * S, outline=TILE_EDGE if kind != "deadeye" else (232, 210, 168, 255), width=2 * S)
    return tile, d


def _poly(d, pts, fill, outline=DARK):
    d.polygon([(x * S, y * S) for x, y in pts], fill=fill, outline=outline)


def _rect(d, x0, y0, x1, y1, fill, r=0):
    if r:
        d.rounded_rectangle((x0 * S, y0 * S, x1 * S, y1 * S), r * S, fill=fill, outline=DARK, width=S // 2 or 1)
    else:
        d.rectangle((x0 * S, y0 * S, x1 * S, y1 * S), fill=fill, outline=DARK, width=S // 2 or 1)


def _circle(d, cx, cy, r, fill, width=0, outline=DARK):
    d.ellipse(((cx - r) * S, (cy - r) * S, (cx + r) * S, (cy + r) * S), fill=fill, outline=outline, width=width * S if width else 1)


def _tag(d, text):
    if not text:
        return
    font = ImageFont.truetype(FONT, 11 * S)
    w = d.textlength(text, font=font)
    x, y = N - 6 * S - w, N - 17 * S
    d.rounded_rectangle((x - 3 * S, y - 1 * S, x + w + 3 * S, y + 13 * S), 3 * S, fill=(20, 14, 10, 210))
    d.text((x, y), text, font=font, fill=(255, 238, 205, 255))


def _layer():
    layer = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    return layer, ImageDraw.Draw(layer)


def _place(tile, layer, angle=0.0, scale=1.0, dx=0, dy=0):
    """Scale and rotate a drawn weapon around the tile centre, then lay it on the tile."""
    if scale != 1.0:
        big = layer.resize((int(N * scale), int(N * scale)), Image.LANCZOS)
        off = (int(N * scale) - N) // 2
        layer = big.crop((off, off, off + N, off + N))
    if angle:
        layer = layer.rotate(angle, resample=Image.BICUBIC, center=(N / 2, N / 2))
    shadow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    shadow.paste((0, 0, 0, 110), (0, 0), layer.split()[3])
    tile.alpha_composite(shadow, (dx * S + 2 * S, dy * S + 2 * S))
    tile.alpha_composite(layer, (dx * S, dy * S))


def _finish(img, path):
    img.resize((128, 128), Image.LANCZOS).save(path)   # shown at 44 px; 128 keeps it sharp on high-dpi screens


# ---------------------------------------------------------------- handguns
NICKEL = (150, 154, 162, 255)
BLUED = (44, 48, 62, 255)
RUBBER = (40, 30, 26, 255)


def handgun(path, tag, style="cattleman"):
    """Side view of a handgun, muzzle to the right, drawn after the real gun each one is based on (original drawings):
    cattleman = single-action army revolver, schofield = top-break revolver, da = swing-out double-action revolver,
    lemat = nine-shot revolver with a shot barrel underneath, volcanic = brass lever-action pistol,
    semi = toggle-lock automatic with the long housing behind the grip, highpower = long-slide automatic,
    mauser = "broomhandle" with the magazine ahead of the trigger."""
    revolver = style in ("cattleman", "schofield", "da", "lemat")
    img, td = _canvas("revolver" if revolver else "pistol")
    layer, d = _layer()
    y = 21                                                                 # top of the barrel
    line = lambda pts, fill, w=1.0: d.line([(x * S, yy * S) for x, yy in pts], fill=fill, width=max(1, int(w * S)))

    def grip(pts, fill, panel=True):
        _poly(d, pts, fill)
        if panel and fill != RUBBER:
            (x0, y0), (x1, y1) = pts[0], pts[2]
            line([(x0 + 1.5, y0 + 5), (x1 - 4, y1 - 7)], WOOD_D, 0.8)

    def guard(x0, x1, top, depth=7, fill=DARK):
        d.arc((x0 * S, (top - depth) * S, x1 * S, (top + depth) * S), 0, 180, fill=fill, width=int(1.6 * S))
        line([((x0 + x1) / 2 + 1, top), ((x0 + x1) / 2 - 0.5, top + depth - 2.5)], fill, 1.2)   # trigger

    if revolver:
        metal = {"cattleman": STEEL, "schofield": NICKEL, "da": BLUED, "lemat": STEEL}[style]
        length = {"cattleman": 22, "schofield": 27, "da": 17, "lemat": 22}[style]
        fx = 20                                                            # frame front (barrel starts here)
        fat = style == "lemat"
        # barrel
        _rect(d, fx + 8, y, fx + 8 + length, y + 4.4, metal)
        if style == "cattleman":                                           # ejector rod housing under the barrel
            _rect(d, fx + 8, y + 4.4, fx + 8 + length - 6, y + 6.6, metal)
        if style == "schofield":                                           # top rib and the hinge of the top-break
            _rect(d, fx + 6, y - 1.4, fx + 8 + length - 1, y, metal)
            _poly(d, [(fx + 8, y + 4.4), (fx + 15, y + 4.4), (fx + 11, y + 9.5), (fx + 7, y + 9.5)], metal)
            _circle(d, fx + 9.5, y + 7.6, 1.3, DARK)
        if fat:                                                            # the LeMat's big shot barrel
            _rect(d, fx + 8, y + 4.4, fx + 8 + length - 7, y + 9.6, metal)
            _circle(d, fx + 8 + length - 7, y + 7, 1.2, DARK)
        _rect(d, fx + 8 + length - 2.4, y - 2, fx + 8 + length - 1, y, metal)   # front sight
        # frame with the top strap, then the cylinder in its window
        _poly(d, [(fx - 5, y - 0.6), (fx + 9, y - 0.6), (fx + 9, y + 11), (fx + 2, y + 12.5), (fx - 6, y + 9)], metal)
        ct, cb = (y + 0.6, y + 9.4) if not fat else (y - 0.2, y + 10.6)
        _rect(d, fx - 1.5, ct, fx + 7.6, cb, metal, r=1.6)
        for k in range(3 if not fat else 4):                               # flutes
            yy = ct + 2 + k * (cb - ct - 4) / (2 if not fat else 3)
            line([(fx, yy), (fx + 6, yy)], (96, 98, 108, 255) if metal != NICKEL else (96, 100, 108, 255), 0.9)
        # hammer
        if style == "da":
            _poly(d, [(fx - 5, y), (fx - 7.5, y - 2.6), (fx - 5.5, y - 3.2), (fx - 3, y - 0.6)], metal)
        else:
            _poly(d, [(fx - 4.5, y), (fx - 9, y - 4.6), (fx - 6.8, y - 5.6), (fx - 2.6, y - 0.6)], metal)
        # trigger guard and grip
        if style == "da":
            guard(fx - 3, fx + 8.5, y + 11.5, depth=7.5)
            grip([(fx - 6, y + 8), (fx + 0.5, y + 11), (fx - 2.5, y + 29), (fx - 12, y + 28), (fx - 11, y + 19)], RUBBER)
            _circle(d, fx - 6.5, y + 22, 1.4, (88, 70, 60, 255))           # grip medallion
        elif style == "schofield":
            guard(fx - 2, fx + 8, y + 11.5)
            grip([(fx - 6, y + 8), (fx + 0.5, y + 11), (fx - 3, y + 30), (fx - 13, y + 27.5), (fx - 10, y + 16)], WOOD)
        elif fat:
            guard(fx - 2, fx + 8, y + 12)
            line([(fx + 7.5, y + 13), (fx + 10.5, y + 18)], DARK, 1.4)    # the guard's finger spur
            grip([(fx - 6, y + 8), (fx + 0.5, y + 11.5), (fx - 4, y + 29), (fx - 13.5, y + 26), (fx - 9, y + 15)], WOOD_D)
            _circle(d, fx - 9, y + 29, 1.6, (0, 0, 0, 0), width=1)         # lanyard ring
        else:
            guard(fx - 2, fx + 8, y + 11.5)
            grip([(fx - 6, y + 8), (fx + 0.5, y + 11), (fx - 5, y + 30), (fx - 15, y + 27), (fx - 9.5, y + 15)], WOOD)
    elif style == "volcanic":
        _rect(d, 26, y, 58, y + 3.6, STEEL)                                # barrel
        _rect(d, 26, y + 3.6, 57, y + 6.6, STEEL)                          # magazine tube under it
        _rect(d, 56, y - 2, 57.4, y, STEEL)
        _poly(d, [(13, y - 1), (27, y - 1), (27, y + 9), (22, y + 11.5), (12, y + 9)], BRASS)   # brass receiver
        _poly(d, [(13.5, y - 1), (9.5, y - 5), (11.5, y - 6), (15.5, y - 1.4)], STEEL)          # hammer
        d.ellipse((14 * S, (y + 10.5) * S, 26 * S, (y + 21) * S), outline=BRASS, width=int(1.8 * S))   # lever ring
        d.ellipse((14 * S, (y + 10.5) * S, 26 * S, (y + 21) * S), outline=DARK, width=max(1, S // 3))
        grip([(12, y + 8), (18, y + 11), (12, y + 30), (2.5, y + 27), (7, y + 16)], WOOD)
    else:
        if style == "mauser":
            _rect(d, 30, y + 1, 59, y + 3.6, BLUED)                        # thin barrel
            _rect(d, 57, y - 0.8, 58.4, y + 1, BLUED)
            _rect(d, 12, y - 0.6, 31, y + 7.6, BLUED, r=1)                 # square receiver
            _rect(d, 21, y + 7.6, 30, y + 17, BLUED, r=1)                  # magazine ahead of the trigger
            _poly(d, [(12.5, y), (8.5, y - 3.6), (10.6, y - 4.8), (15, y - 0.4)], BLUED)        # hammer
            _rect(d, 16, y - 2.4, 19, y - 0.6, BLUED)                      # rear sight
            guard(13.5, 21.5, y + 8, depth=6)
            _poly(d, [(11, y + 7), (16, y + 8.6), (12.5, y + 30), (5.5, y + 29.4), (8, y + 17)], WOOD_D)   # broomhandle
            for k in range(6):
                line([(8.2 - k * 0.25, y + 14 + k * 2.6), (14 - k * 0.3, y + 14.8 + k * 2.6)], WOOD, 0.7)
            _circle(d, 9, y + 31, 1.5, (0, 0, 0, 0), width=1)
        elif style == "semi":                                              # Borchardt C-93: thin barrel, toggle housing far behind the grip
            _rect(d, 34, y + 1.2, 59, y + 3.8, BLUED)                      # barrel
            _rect(d, 57, y - 0.6, 58.4, y + 1.2, BLUED)
            _rect(d, 16, y - 0.4, 35, y + 6.4, BLUED, r=1)                 # receiver
            _poly(d, [(16, y + 0.4), (8, y + 1.4), (4.5, y + 5), (5.5, y + 10.5), (10, y + 12), (16, y + 8)], BLUED)   # rear spring housing
            _circle(d, 20.5, y - 0.6, 2.4, STEEL)                          # toggle knobs
            _circle(d, 20.5, y - 0.6, 0.9, DARK)
            guard(27, 35.5, y + 6.6, depth=6)
            _poly(d, [(18.5, y + 6.4), (27, y + 6.4), (25.5, y + 28), (16, y + 28)], BLUED)        # grip frame (magazine inside)
            _rect(d, 18.2, y + 9.5, 24.8, y + 25.5, WOOD_D, r=1)                                   # grip panel
            for k in range(5):
                line([(19, y + 12 + k * 2.8), (24, y + 12 + k * 2.8)], WOOD, 0.7)
            _rect(d, 16.5, y + 28, 25.5, y + 29.8, DARK)                   # magazine base
        else:                                                              # FN Model 1903: long, slab-sided slide
            sx1 = 57
            _rect(d, 12, y - 1, sx1, y + 6, STEEL, r=1)                    # slide
            _rect(d, sx1, y + 1.4, sx1 + 2, y + 4.2, DARK)                 # muzzle
            _rect(d, sx1 - 4, y - 2.6, sx1 - 2.6, y - 1, DARK)             # front sight
            for k in range(6):                                             # slide serrations
                line([(14.5 + k * 1.5, y + 0.4), (14.5 + k * 1.5, y + 4.6)], (92, 94, 104, 255), 0.7)
            _poly(d, [(13, y + 6), (sx1 - 10, y + 6), (sx1 - 10, y + 9), (28, y + 11), (13, y + 11)], STEEL)   # frame
            guard(20.5, 30, y + 11, depth=6.5)
            _poly(d, [(12.5, y + 9), (22, y + 11), (19.5, y + 31), (8.5, y + 30)], STEEL)          # grip
            _rect(d, 11.8, y + 12.5, 18.8, y + 28, RUBBER, r=1)
            _circle(d, 15.2, y + 20, 1.5, (88, 70, 60, 255))
    _place(img, layer, angle=6, scale=1.03, dx=1, dy=3)
    _tag(td, tag)
    _finish(img, path)


def story_icon(path, what):
    """Story progress tiles: dice (Liar's Dice opens), sombrero (Mexico opens), pines (West Elizabeth opens), grave (Seth)."""
    kind = {"dice": "thrown", "mexico": "outfit", "we": "revolver", "seth": "outfit"}[what]
    img, d = _canvas(kind)
    INK = (60, 36, 20, 255)
    if what == "dice":
        for (x, y, pips) in ((12, 22, [(0.25, 0.25), (0.75, 0.75), (0.5, 0.5)]), (32, 30, [(0.25, 0.25), (0.75, 0.25), (0.25, 0.75), (0.75, 0.75), (0.5, 0.5)])):
            d.rounded_rectangle((x * S + 2 * S, y * S + 2 * S, (x + 20) * S + 2 * S, (y + 20) * S + 2 * S), 4 * S, fill=(0, 0, 0, 90))
            d.rounded_rectangle((x * S, y * S, (x + 20) * S, (y + 20) * S), 4 * S, fill=(244, 238, 222, 255), outline=INK, width=S)
            for px, py in pips:
                _circle(d, x + 20 * px, y + 20 * py, 2.2, (150, 24, 24, 255), outline=(90, 10, 10, 255))
    elif what == "mexico":
        d.ellipse((6 * S, 34 * S, 58 * S, 50 * S), fill=(214, 176, 110, 255), outline=INK, width=S)          # brim
        _poly(d, [(22, 40), (26, 23), (32, 19), (38, 23), (42, 40)], (224, 190, 124, 255), INK)                # crown
        d.arc((21 * S, 33 * S, 43 * S, 45 * S), 0, 180, fill=(170, 40, 34, 255), width=3 * S)                # band
        d.arc((8 * S, 36 * S, 56 * S, 49 * S), 20, 160, fill=(170, 40, 34, 255), width=S)
        for k in range(5):
            _circle(d, 14 + k * 9, 47.5 - abs(2 - k) * 1.4, 1.2, (52, 110, 64, 255), outline=INK)
    elif what == "we":
        _poly(d, [(6, 50), (24, 20), (33, 34), (41, 24), (58, 50)], (132, 130, 136, 255), INK)                # peaks
        _poly(d, [(19.5, 27.5), (24, 20), (28.5, 27), (25.5, 29.5), (23, 27)], (240, 240, 244, 255), None)
        _poly(d, [(38, 28), (41, 24), (44, 28.5), (41, 30)], (240, 240, 244, 255), None)
        for x, h in ((14, 22), (30, 26), (47, 22)):                                                           # pines
            _rect(d, x - 1, 50 - 4, x + 1, 52, (96, 60, 30, 255))
            for k in range(3):
                w = 8 - k * 2.2
                _poly(d, [(x - w, 48 - k * h / 4), (x, 48 - h / 2.6 - k * h / 4), (x + w, 48 - k * h / 4)], (44, 96, 60, 255), (24, 56, 36, 255))
    else:                                                                                                     # Seth: a grave
        d.ellipse((10 * S, 44 * S, 54 * S, 54 * S), fill=(96, 64, 40, 255), outline=INK, width=S)            # mound
        d.rounded_rectangle((21 * S, 14 * S, 43 * S, 48 * S), 10 * S, fill=(150, 148, 152, 255), outline=INK, width=S)
        d.rectangle((21 * S, 36 * S, 43 * S, 48 * S), fill=(150, 148, 152, 255), outline=None)
        d.line((21 * S, 34 * S, 21 * S, 48 * S), fill=INK, width=S)
        d.line((43 * S, 34 * S, 43 * S, 48 * S), fill=INK, width=S)
        d.line((32 * S, 20 * S, 32 * S, 34 * S), fill=(70, 70, 76, 255), width=2 * S)                         # cross
        d.line((27 * S, 25 * S, 37 * S, 25 * S), fill=(70, 70, 76, 255), width=2 * S)
        d.line((27 * S, 39 * S, 37 * S, 39 * S), fill=(110, 108, 112, 255), width=S)
        d.line((27 * S, 42 * S, 35 * S, 42 * S), fill=(110, 108, 112, 255), width=S)
    _finish(img, path)


# ---------------------------------------------------------------- long guns
def long_gun(path, tag, kind="repeater", barrel=26, lever=False, tube=False, bolt=False, scope=False, pump=False,
             double=False, short=False, receiver=STEEL, stock=WOOD, semi=False, hammer=False, forearm="short",
             heavy=False, butt_mag=False):
    """Side view of a long gun, drawn level and then tilted. barrel is the barrel length in tile pixels (20 carbine ..
    32 long rifle) so the guns read by length; forearm is "none", "short" or "full" (military rifles)."""
    img, td = _canvas(kind)
    layer, d = _layer()
    y = 30
    bt = 4.5 if kind == "shotgun" else 3.2 if heavy else 2.2   # barrel thickness: rifles slim, Buffalo heavy, shotguns fat
    stock_len = 16 if not short else 9
    rx0 = 4 + stock_len                                                     # receiver
    rx1 = rx0 + 9
    bx1 = min(rx1 + (barrel if not short else barrel // 2), 62)
    if double:
        _rect(d, rx1, y - 2, bx1, y + 2, STEEL)
        _rect(d, rx1, y + 2, bx1, y + 6, STEEL)
    else:
        _rect(d, rx1, y, bx1, y + bt, STEEL)                                # barrel
        if heavy:                                                           # octagonal barrel flat
            d.line((rx1 * S, (y + bt / 2) * S, bx1 * S, (y + bt / 2) * S), fill=(90, 90, 98, 255), width=S)
    if tube:
        tb = y + bt + 0.6
        _rect(d, rx1, tb, bx1 - 3, tb + (3 if kind == "shotgun" else 1.8), STEEL)   # magazine tube
    fa_y = y + bt + (0 if not tube else (3.6 if kind == "shotgun" else 2.4))
    if pump:
        _rect(d, rx1 + 5, fa_y - 0.5, rx1 + 15, fa_y + 4.5, WOOD_D, r=1)    # pump slide
    elif forearm == "full" and not short:
        _rect(d, rx1, y + bt, bx1 - 4, y + bt + 3, stock, r=1)              # military full-length stock
        for bx in (rx1 + 9, bx1 - 8):                                       # barrel bands
            _rect(d, bx, y - 0.4, bx + 1.4, y + bt + 3, STEEL)
    elif forearm == "short" and not short:
        _rect(d, rx1, fa_y, rx1 + 13, fa_y + (4 if kind == "shotgun" else 3), stock, r=1)
    _rect(d, rx0, y - 2, rx1 + 1, y + 7, receiver, r=1)
    if semi:                                                                # humpback receiver
        _poly(d, [(rx0, y - 2), (rx0 + 2, y - 6), (rx1 - 1, y - 6), (rx1 + 1, y - 2)], STEEL)
    if hammer:                                                              # external hammer spur
        _poly(d, [(rx0 + 1, y - 2), (rx0 - 1.5, y - 6), (rx0 + 0.8, y - 6.5), (rx0 + 3.4, y - 2)], STEEL)
    _poly(d, [(rx0, y), (rx0, y + 6), (rx0 - stock_len, y + 13), (rx0 - stock_len - 1, y + 5),
              (rx0 - stock_len + 2, y + 2)], stock)                          # stock
    if butt_mag:                                                            # Evans: magazine in the butt, brass cap
        _poly(d, [(rx0 - stock_len - 1, y + 5), (rx0 - stock_len + 2, y + 2), (rx0 - stock_len + 3.5, y + 3),
                  (rx0 - stock_len + 2, y + 13.5), (rx0 - stock_len, y + 13)], BRASS)
        d.line(((rx0 - 2) * S, (y + 3.5) * S, (rx0 - stock_len + 3) * S, (y + 8) * S), fill=WOOD_D, width=S)
    d.arc(((rx0 + 1) * S, (y + 5) * S, (rx0 + 9) * S, (y + 13) * S), 0, 180, fill=DARK, width=2 * S)  # trigger guard
    if lever:
        d.arc(((rx0 - 2) * S, (y + 5) * S, (rx0 + 10) * S, (y + 17) * S), 0, 200, fill=STEEL, width=2 * S)
    if bolt:
        d.line(((rx1 - 2) * S, (y + 1) * S, (rx1 - 6) * S, (y + 8) * S), fill=STEEL, width=2 * S)
        _circle(d, rx1 - 6, y + 9, 1.6, STEEL)
    if scope:
        _rect(d, rx0 + 1, y - 8, rx1 + 12, y - 4, DARK, r=2)
        _rect(d, rx1 + 10, y - 9, rx1 + 13, y - 3, DARK)
        _rect(d, rx0 - 1, y - 9, rx0 + 2, y - 3, DARK)
        d.line(((rx0 + 3) * S, (y - 7) * S, (rx1 + 9) * S, (y - 7) * S), fill=GLASS, width=S)
    elif kind != "shotgun":
        _rect(d, bx1 - 3, y - 1.6, bx1 - 1.5, y, STEEL)                     # front sight
    _place(img, layer, angle=24, scale=1.12 if not short else 1.3, dx=0, dy=-1)
    _tag(td, tag)
    _finish(img, path)


# ---------------------------------------------------------------- thrown weapons
def thrown(path, what, tag):
    img, d = _canvas("thrown")
    if what == "knives":                                                  # one throwing knife, point up-right
        layer, ld = _layer()
        _poly(ld, [(30, 33), (54, 31), (58, 32), (54, 34.5), (30, 36)], (214, 216, 226, 255))       # blade
        ld.line((32 * S, 34.2 * S, 54 * S, 32.6 * S), fill=(160, 162, 176, 255), width=S)            # edge line
        _rect(ld, 27, 29, 30, 40, BRASS, r=1)                                                         # guard
        _rect(ld, 11, 31.5, 27, 37.5, WOOD_D, r=2)                                                    # handle
        for k in range(4):
            ld.line(((14 + k * 3.5) * S, 31.5 * S, (12.5 + k * 3.5) * S, 37.5 * S), fill=(60, 34, 18, 255), width=S)
        _circle(ld, 10.5, 34.5, 2.2, BRASS)                                                           # pommel
        _place(img, layer, angle=35, scale=1.05, dx=0, dy=0)
    elif what == "bottle":
        _rect(d, 24, 26, 40, 50, (70, 110, 60, 255), r=5)
        _rect(d, 29, 16, 35, 27, (70, 110, 60, 255))
        _rect(d, 28, 12, 36, 17, (230, 220, 200, 255))
        for k, c in enumerate([(255, 210, 60, 255), (255, 140, 30, 255), (220, 60, 20, 255)]):
            r = 6 - k * 1.6
            _circle(d, 32, 9 - k * 1.5, r, c, outline=c)
    elif what == "dynamite":
        for k in range(3):
            _rect(d, 18 + k * 9, 20, 26 + k * 9, 50, (190, 40, 36, 255), r=2)
        _rect(d, 17, 30, 45, 34, (60, 40, 30, 255))
        d.line((31 * S, 20 * S, 36 * S, 12 * S, 40 * S, 10 * S), fill=(40, 30, 20, 255), width=S + 2)
        _circle(d, 41, 9, 3, (255, 200, 60, 255), outline=(255, 120, 30, 255))
    elif what == "tomahawk":                                              # hatchet head, wrapped haft, two hanging feathers
        layer, ld = _layer()
        _rect(ld, 30, 14, 34.5, 60, WOOD, r=2)                                               # haft
        for k in range(5):                                                                    # leather wrap under the head
            ld.line((30 * S, (23 + k * 2) * S, 34.5 * S, (24.4 + k * 2) * S), fill=(70, 40, 22, 255), width=S)
        _rect(ld, 30, 50, 34.5, 60, (96, 58, 30, 255), r=2)                                  # grip wrap
        arc = [(46 + 8.5 * math.cos(math.radians(g)), 17 + 10.5 * math.sin(math.radians(g))) for g in range(-80, 81, 10)]
        _poly(ld, [(34, 12.5), (42, 14.5)] + arc + [(42, 20.5), (34, 21.5)], (196, 198, 208, 255))   # curved, flared blade
        edge = [(46 + 7.6 * math.cos(math.radians(g)), 17 + 9.6 * math.sin(math.radians(g))) for g in range(-70, 71, 10)]
        ld.line([(x * S, y * S) for x, y in edge], fill=(250, 250, 255, 255), width=S)                  # bright cutting edge
        _poly(ld, [(30, 13), (22, 15), (21, 17.5), (30, 20)], (150, 152, 164, 255))          # poll / back spike
        _circle(ld, 32.2, 17, 1.2, (60, 60, 70, 255))                                         # rivet
        ld.line((30 * S, 22 * S, 24 * S, 28 * S), fill=(70, 40, 22, 255), width=S)            # cord to the feathers
        _circle(ld, 24, 28.5, 1.4, (40, 120, 160, 255))                                       # bead
        _circle(ld, 23.4, 31.5, 1.3, (190, 50, 40, 255))
        for fx, top in ((21, 31), (26.5, 33)):                                                # two feathers
            tip = top + 20
            _poly(ld, [(fx, top), (fx + 3, top + 5), (fx + 3.3, top + 13), (fx, tip), (fx - 3.3, top + 13), (fx - 3, top + 5)],
                  (246, 240, 228, 255))
            _poly(ld, [(fx - 3.3, top + 13), (fx, tip), (fx + 3.3, top + 13), (fx, top + 11)], (66, 40, 26, 255))   # dark tip
            ld.line((fx * S, top * S, fx * S, (tip - 1) * S), fill=(130, 104, 76, 255), width=S)                  # quill
        _place(img, layer, angle=-24, scale=1.08, dx=-1, dy=0)
    _tag(d, tag)
    _finish(img, path)


# ---------------------------------------------------------------- outfits and Dead Eye
def outfit(path, hat, coat, accent, tag, style="cowboy", skin=(214, 176, 142, 255), badge=False, bandolier=False,
           bandana=None, serape=None, buttons=None, mustache=False, tie=None, eyepatch=False, neckerchief=None,
           fur=None, vest=None):
    img, d = _canvas("outfit")
    # body / coat
    _poly(d, [(16, 60), (20, 38), (32, 34), (44, 38), (48, 60)], coat)
    if serape:                                                             # striped poncho / serape over the shoulders
        _poly(d, [(14, 52), (20, 37), (32, 33), (44, 37), (50, 52), (32, 47)], serape[0])
        for k, c in enumerate(serape[1:]):
            yy = 40 + k * 3.5
            d.line((19 * S, (yy + 4) * S, 32 * S, (yy - 0.5) * S, 45 * S, (yy + 4) * S), fill=c, width=int(1.6 * S))
    if vest:                                                               # open coat over a waistcoat
        _poly(d, [(25, 60), (26, 37), (32, 35), (38, 37), (39, 60)], vest)
    _poly(d, [(29, 35), (32, 44), (35, 35)], accent)                       # shirt / collar
    if tie:
        _poly(d, [(31, 36), (33, 36), (33.6, 43), (32, 45), (30.4, 43)], tie)
    if buttons:
        for k in range(3):
            _circle(d, 32, 46 + k * 4, 1.1, buttons, outline=buttons)
    elif not serape:
        d.line((32 * S, 44 * S, 32 * S, 60 * S), fill=DARK, width=S)
    if bandolier:                                                          # crossed ammo belts
        for (x0, x1) in ((20, 44), (44, 20)):
            d.line((x0 * S, 38 * S, x1 * S, 58 * S), fill=(110, 80, 40, 255), width=3 * S)
            for k in range(6):
                f = (k + 0.5) / 6
                _circle(d, x0 + (x1 - x0) * f, 38 + 20 * f, 0.9, BRASS, outline=BRASS)
    if badge:                                                              # tin star
        cx, cy = 24, 44
        pts = []
        for k in range(10):
            r = 3.6 if k % 2 == 0 else 1.6
            a_ = math.radians(-90 + k * 36)
            pts.append((cx + math.cos(a_) * r, cy + math.sin(a_) * r))
        _poly(d, pts, (236, 212, 96, 255), outline=(120, 90, 30, 255))
    if fur:                                                                # pelt collar
        _poly(d, [(21, 40), (24, 34), (32, 37.5), (40, 34), (43, 40), (32, 43)], fur)
        for k in range(7):
            d.line(((23 + k * 3) * S, 39.5 * S, (23.6 + k * 3) * S, 36.8 * S), fill=(60, 42, 26, 255), width=S)
    if neckerchief:                                                        # bandana hanging loose on the chest
        _poly(d, [(25.5, 33.5), (38.5, 33.5), (32, 44)], neckerchief)
    # head (John: stubble, scars on the cheek)
    _circle(d, 32, 27, 7, skin)
    d.pieslice((25 * S, 20 * S, 39 * S, 34 * S), 10, 170, fill=tuple(int(c * 0.82) for c in skin[:3]) + (255,))
    d.arc((25 * S, 20 * S, 39 * S, 34 * S), 0, 360, fill=DARK, width=1)
    d.line((35.2 * S, 26.2 * S, 37 * S, 28.6 * S), fill=(150, 96, 84, 255), width=S)
    d.line((34.2 * S, 27 * S, 35.6 * S, 29.4 * S), fill=(150, 96, 84, 255), width=S)
    if eyepatch:
        d.line((25.5 * S, 22.5 * S, 38.5 * S, 26 * S), fill=BLACK, width=S)
        _circle(d, 29.2, 25.4, 2.1, BLACK)
    if mustache:
        _poly(d, [(27.5, 30), (32, 28.6), (36.5, 30), (35, 31.4), (32, 30.4), (29, 31.4)], (52, 34, 24, 255))
    if bandana:                                                            # bandit mask over the lower face
        _poly(d, [(25, 27.5), (39, 27.5), (38, 32), (32, 36), (26, 32)], bandana)
    # hats
    if style == "sombrero":
        d.ellipse((10 * S, 17 * S, 54 * S, 25 * S), fill=hat, outline=DARK)
        d.pieslice((24 * S, 6 * S, 40 * S, 26 * S), 180, 360, fill=hat, outline=DARK)
        d.line((25 * S, 18.5 * S, 39 * S, 18.5 * S), fill=accent, width=2 * S)
    elif style == "tophat":
        d.ellipse((20 * S, 18 * S, 44 * S, 23 * S), fill=hat, outline=DARK)
        _rect(d, 25, 5, 39, 20, hat, r=1)
        d.line((25 * S, 17 * S, 39 * S, 17 * S), fill=accent, width=2 * S)
    elif style == "bowler":
        d.ellipse((21 * S, 18 * S, 43 * S, 23 * S), fill=hat, outline=DARK)
        d.pieslice((24 * S, 10 * S, 40 * S, 26 * S), 180, 360, fill=hat, outline=DARK)
        d.line((25 * S, 17.5 * S, 39 * S, 17.5 * S), fill=accent, width=S + 1)
    elif style == "kepi":                                                  # army cap with a short visor
        _poly(d, [(25, 21), (26, 11), (39, 13), (39, 21)], hat)
        _poly(d, [(38, 19.5), (45, 21), (39, 22)], DARK)
        _circle(d, 32, 16, 1.4, BRASS, outline=BRASS)
    elif style == "furcap":
        d.pieslice((23 * S, 11 * S, 41 * S, 29 * S), 180, 360, fill=hat, outline=DARK)
        for k in range(6):
            d.line(((24 + k * 3) * S, 20 * S, (24.5 + k * 3) * S, 17 * S), fill=(70, 50, 30, 255), width=S)
        d.line((41 * S, 19 * S, 46 * S, 30 * S), fill=hat, width=2 * S)    # tail
    elif style == "headband":                                              # no hat: dark hair and a cloth band
        d.pieslice((24.4 * S, 18.6 * S, 39.6 * S, 34 * S), 180, 360, fill=(46, 34, 28, 255), outline=DARK)
        d.line((25 * S, 23.4 * S, 39 * S, 23.4 * S), fill=accent, width=int(2.2 * S))
        d.line((39 * S, 23.4 * S, 42.5 * S, 28 * S), fill=accent, width=int(1.6 * S))
    elif style == "flatcap":
        d.pieslice((23.6 * S, 13 * S, 40.4 * S, 28 * S), 180, 360, fill=hat, outline=DARK)
        _poly(d, [(24, 20.5), (40.4, 20.5), (45.5, 22.6), (24.5, 22.4)], hat)
        _circle(d, 32, 14.4, 0.9, DARK)
    elif style == "miner":                                                 # floppy brim, rolled sleeves look
        d.ellipse((17 * S, 17 * S, 47 * S, 23 * S), fill=hat, outline=DARK)
        d.pieslice((24 * S, 9 * S, 40 * S, 27 * S), 180, 360, fill=hat, outline=DARK)
    else:                                                                  # cowboy hat (wide or regular)
        brim = 15 if style == "wide" else 12
        d.ellipse(((32 - brim) * S, 17 * S, (32 + brim) * S, 22.5 * S), fill=hat, outline=DARK)
        _poly(d, [(25, 20), (26, 11), (29, 13), (32, 11), (35, 13), (38, 11), (39, 20)], hat)
        d.line((25.5 * S, 17.5 * S, 38.5 * S, 17.5 * S), fill=accent, width=2 * S)
    _tag(d, tag)
    _finish(img, path)


def dead_eye(path, level=0):
    """Dead Eye eye; level 1-4 adds that level's mark: 1 plain, 2 lock-on reticle, 3 painted X marks, 4 recovery arrows."""
    img, d = _canvas("deadeye")
    d.ellipse((8 * S, 20 * S, 56 * S, 44 * S), fill=(245, 235, 220, 255), outline=DARK, width=2 * S)
    _circle(d, 32, 32, 10, (150, 20, 20, 255), width=1)
    _circle(d, 32, 32, 4.5, (20, 10, 10, 255))
    for a in range(0, 360, 45):
        r = math.radians(a)
        d.line(((32 + math.cos(r) * 15) * S, (32 + math.sin(r) * 15) * S, (32 + math.cos(r) * 20) * S,
                (32 + math.sin(r) * 20) * S), fill=(255, 220, 200, 255), width=S)
    gold = (250, 210, 90, 255)
    if level == 2:                                                         # auto lock-on: reticle corners
        for sx, sy in ((-1, -1), (1, -1), (-1, 1), (1, 1)):
            x, y = 32 + sx * 14, 32 + sy * 14
            d.line((x * S, y * S, (x - sx * 6) * S, y * S), fill=gold, width=2 * S)
            d.line((x * S, y * S, x * S, (y - sy * 6) * S), fill=gold, width=2 * S)
    elif level == 3:                                                       # target painting: red X marks
        for x, y in ((14, 14), (50, 14), (14, 50)):
            d.line(((x - 4) * S, (y - 4) * S, (x + 4) * S, (y + 4) * S), fill=(255, 60, 40, 255), width=2 * S)
            d.line(((x - 4) * S, (y + 4) * S, (x + 4) * S, (y - 4) * S), fill=(255, 60, 40, 255), width=2 * S)
    elif level == 4:                                                       # fast recovery: circular arrow
        d.arc((16 * S, 16 * S, 48 * S, 48 * S), 200, 520, fill=gold, width=2 * S)
        _poly(d, [(14, 25), (20, 22), (19, 29)], gold, outline=gold)
    if level:
        _tag(d, str(level))
    _finish(img, path)


# ---------------------------------------------------------------- the set
def weapon_icon(name, path):
    W = {
        "Cattleman Revolver": lambda p: handgun(p, "CAT", "cattleman"),
        "Schofield Revolver": lambda p: handgun(p, "SCH", "schofield"),
        "Double Action Revolver": lambda p: handgun(p, "DA", "da"),
        "LeMat Revolver": lambda p: handgun(p, "LM", "lemat"),
        "Volcanic Pistol": lambda p: handgun(p, "VOL", "volcanic"),
        "Semi-Auto Pistol": lambda p: handgun(p, "SA", "semi"),
        "High Power Pistol": lambda p: handgun(p, "HP", "highpower"),
        "Mauser Pistol": lambda p: handgun(p, "MAU", "mauser"),
        "Carbine Repeater": lambda p: long_gun(p, "CAR", barrel=20, lever=True, hammer=True),             # Spencer carbine: no tube under the barrel
        "Winchester Repeater": lambda p: long_gun(p, "WIN", barrel=26, lever=True, tube=True),
        "Henry Repeater": lambda p: long_gun(p, "HEN", barrel=27, lever=True, tube=True, receiver=BRASS, forearm="none"),
        "Evans Repeater": lambda p: long_gun(p, "EV", barrel=28, lever=True, stock=WOOD_D, butt_mag=True),
        "Springfield Rifle": lambda p: long_gun(p, "SPR", kind="rifle", barrel=27, hammer=True),          # trapdoor cavalry carbine: half stock
        "Bolt Action Rifle": lambda p: long_gun(p, "BA", kind="rifle", barrel=30, bolt=True, forearm="full"),
        "Buffalo Rifle": lambda p: long_gun(p, "BUF", kind="rifle", barrel=33, hammer=True, heavy=True, stock=WOOD_D),
        "Rolling Block Rifle": lambda p: long_gun(p, "RB", kind="sniper", barrel=31, scope=True, hammer=True),
        "Carcano Rifle": lambda p: long_gun(p, "CRC", kind="sniper", barrel=30, scope=True, bolt=True, forearm="full"),
        "Sawed-Off Shotgun": lambda p: long_gun(p, "SAW", kind="shotgun", barrel=26, double=True, short=True),
        "Double Barrel Shotgun": lambda p: long_gun(p, "DBL", kind="shotgun", barrel=26, double=True, hammer=True),
        "Pump Action Shotgun": lambda p: long_gun(p, "PMP", kind="shotgun", barrel=26, pump=True, tube=True),
        "Semi-Auto Shotgun": lambda p: long_gun(p, "SAS", kind="shotgun", barrel=26, tube=True, semi=True),
        "Throwing Knives": lambda p: thrown(p, "knives", ""),
        "Fire Bottles": lambda p: thrown(p, "bottle", ""),
        "Dynamite": lambda p: thrown(p, "dynamite", ""),
        "Tomahawk": lambda p: thrown(p, "tomahawk", ""),
    }
    W[name](path)


TAN = (190, 140, 100, 255)        # skin tones
LIGHT = (226, 188, 154, 255)
BLACK = (24, 22, 26, 255)
WHITE = (238, 234, 224, 255)

JOHN_HAT = (58, 44, 34, 255)      # John's own dark, worn cowboy hat
DENIM = (86, 100, 124, 255)       # his waistcoat
SHIRT = (196, 170, 132, 255)      # his light-brown shirt

# Every outfit is John Marston wearing what that outfit changes (descriptions: the Red Dead wiki's outfit page). Original
# drawings. The three uniforms and Gentleman's Attire are not items but keep a look in case they are needed again.
OUTFIT_LOOK = {
    "Gentleman's Attire": dict(hat=BLACK, coat=(46, 46, 56, 255), accent=WHITE, tag="GEN", style="tophat", tie=(150, 30, 40, 255)),
    "Bureau Uniform": dict(hat=BLACK, coat=(54, 56, 66, 255), accent=WHITE, tag="BUR", style="bowler", tie=BLACK, badge=True),
    "U.S. Army Uniform": dict(hat=(44, 54, 92, 255), coat=(52, 66, 116, 255), accent=(220, 190, 80, 255), tag="ARMY", style="kepi", buttons=(230, 196, 80, 255)),
    "U.S. Marshal Uniform": dict(hat=WHITE, coat=(84, 72, 60, 255), accent=(220, 200, 80, 255), tag="USM", style="cowboy", badge=True),
    # a sombrero and two crossed bandoliers over his own clothes
    "Bandito Outfit": dict(hat=(176, 142, 88, 255), coat=DENIM, accent=SHIRT, tag="BAN", style="sombrero", bandolier=True),
    # his hat, with a red bandana hanging loose across the chest
    "Bollard Twins Outfit": dict(hat=JOHN_HAT, coat=(104, 78, 54, 255), accent=SHIRT, tag="BOL", style="wide", neckerchief=(170, 36, 32, 255)),
    # black waistcoat and duster, and an eyepatch
    "Deadly Assassin Outfit": dict(hat=BLACK, coat=(30, 28, 32, 255), accent=(120, 118, 122, 255), tag="DA", style="wide", eyepatch=True, vest=(52, 50, 56, 255)),
    # his cowboy outfit under a brown leather duster
    "Duster Coat": dict(hat=JOHN_HAT, coat=(128, 92, 58, 255), accent=SHIRT, tag="DUS", style="wide", vest=DENIM),
    # blazer, formal waistcoat and tie
    "Elegant Suit": dict(hat=JOHN_HAT, coat=(72, 70, 80, 255), accent=WHITE, tag="SUIT", style="wide", tie=(120, 28, 36, 255), vest=(120, 112, 100, 255)),
    # winter clothing made of pelts
    "Expert Hunter Outfit": dict(hat=(120, 90, 56, 255), coat=(124, 96, 64, 255), accent=(200, 180, 140, 255), tag="HUN", style="furcap", fur=(92, 66, 40, 255)),
    # black waistcoat and duster in place of the blue waistcoat
    "Legend of the West": dict(hat=(36, 32, 34, 255), coat=(44, 40, 42, 255), accent=SHIRT, tag="LEG", style="wide", vest=(24, 22, 26, 255), buttons=(170, 150, 96, 255)),
    # his cowboy outfit with a worn old poncho over it
    "Mexican Poncho": dict(hat=JOHN_HAT, coat=(90, 60, 40, 255), accent=SHIRT, tag="PON", style="wide",
                           serape=[(150, 104, 70, 255), (196, 160, 110, 255), (104, 70, 46, 255), (196, 160, 110, 255)]),
    # grey shirt and grey waistcoat, his usual hat
    "Rancher Outfit": dict(hat=JOHN_HAT, coat=(128, 128, 132, 255), accent=(168, 168, 170, 255), tag="RAN", style="wide"),
    # a different poncho, a headband in place of the hat
    "Reyes' Rebels Outfit": dict(hat=BLACK, coat=(90, 60, 40, 255), accent=(176, 36, 32, 255), tag="REB", style="headband",
                                 serape=[(224, 214, 190, 255), (176, 36, 32, 255), (60, 100, 76, 255), (176, 36, 32, 255)]),
    # his cowboy outfit with a flat cap and a blue coat
    "Savvy Merchant Outfit": dict(hat=(88, 84, 78, 255), coat=(52, 70, 112, 255), accent=SHIRT, tag="MER", style="flatcap", vest=DENIM),
    # a dirty pink shirt
    "Treasure Hunter Outfit": dict(hat=(112, 96, 70, 255), coat=(190, 138, 132, 255), accent=(206, 160, 152, 255), tag="TH", style="miner"),
    # a different shirt and hat
    "Walton's Gang Outfit": dict(hat=(150, 120, 78, 255), coat=(126, 58, 42, 255), accent=(206, 190, 160, 255), tag="WAL", style="cowboy"),
}


def outfit_icon(name, path):
    look = OUTFIT_LOOK.get(name.replace("Outfit: ", ""))
    if look is None:
        look = dict(hat=(80, 60, 40, 255), coat=(100, 90, 80, 255), accent=(200, 180, 140, 255), tag="")
    outfit(path, **look)


# ---------------------------------------------------------------- map
def badge(d, name, x, y):
    """Little ink drawings for the Anywhere pins: a hat, a pair of cards, a wanted poster. Original artwork."""
    ink, paper = (84, 52, 30, 255), (250, 238, 210, 255)
    if name == "Hat Tricks":                                                 # cowboy hat
        d.ellipse((x - 26, y + 4, x + 26, y + 16), fill=(120, 80, 46, 255), outline=ink, width=2)
        d.rounded_rectangle((x - 13, y - 12, x + 13, y + 10), 7, fill=(140, 94, 54, 255), outline=ink, width=2)
        d.rectangle((x - 13, y + 1, x + 13, y + 5), fill=(150, 30, 26, 255))
    elif name == "Minigames":                                                # two playing cards and a die
        for dx, ang in ((-10, -12), (6, 10)):
            cx = x + dx
            d.polygon([(cx - 9 + ang * 0.3, y - 13), (cx + 9 + ang * 0.3, y - 13), (cx + 9 - ang * 0.3, y + 13),
                       (cx - 9 - ang * 0.3, y + 13)], fill=paper, outline=ink)
        d.polygon([(x + 4, y - 3), (x + 8, y + 3), (x + 4, y + 8), (x, y + 3)], fill=(150, 30, 26, 255))   # diamond
        d.rounded_rectangle((x + 16, y + 2, x + 30, y + 16), 3, fill=paper, outline=ink, width=2)
        for px, py in ((x + 20, y + 6), (x + 26, y + 12)):
            d.ellipse((px - 1.6, py - 1.6, px + 1.6, py + 1.6), fill=ink)
    elif name == "Ranks":                                                    # a sheriff's star
        pts = []
        for i in range(10):
            r = 15 if i % 2 == 0 else 6
            a = math.pi / 2 + i * math.pi / 5
            pts.append((x + r * math.cos(a), y - r * math.sin(a)))
        d.polygon(pts, fill=(212, 170, 60, 255), outline=ink)
        d.ellipse((x - 3, y - 3, x + 3, y + 3), fill=ink)
    elif name == "Bounties":                                                 # wanted poster
        d.rectangle((x - 14, y - 16, x + 14, y + 16), fill=paper, outline=ink, width=2)
        d.rectangle((x - 10, y - 12, x + 10, y - 9), fill=ink)
        d.ellipse((x - 5, y - 6, x + 5, y + 4), fill=(140, 94, 54, 255), outline=ink)
        d.rectangle((x - 10, y + 8, x + 10, y + 10), fill=ink)
        d.ellipse((x - 2, y - 19, x + 2, y - 15), fill=(150, 30, 26, 255))   # the nail


def draw_map(path, boxes, W=1200, H=800, seed=7, labels=None, keepout=(), anywhere_pins=(), title_box=None, compass=None):
    """Hand-drawn style frontier map in the spirit of the game's own map: aged parchment, the territories laid out like the
    real ones (New Austin west, West Elizabeth north-east, Mexico along the south), sandstone mesas and cacti, pines and
    peaks, adobe huts, a compass rose and a title ribbon. Original artwork."""
    import random
    rnd = random.Random(seed)
    img = Image.new("RGBA", (W, H), (0, 0, 0, 255))
    d = ImageDraw.Draw(img)
    for y in range(H):                                                     # parchment gradient
        f = y / H
        d.line([(0, y), (W, y)], fill=(int(226 - 30 * f), int(200 - 34 * f), int(150 - 40 * f), 255))
    for _ in range(2600):                                                  # paper grain
        x, y = rnd.randrange(W), rnd.randrange(H)
        c = rnd.randrange(150, 215)
        d.point((x, y), fill=(c, int(c * 0.86), int(c * 0.62), 255))
    for k in range(18):                                                    # burnt edge
        d.rectangle((k, k, W - 1 - k, H - 1 - k), outline=(110 - k * 3, 70 - k * 2, 40 - k, 255))

    tint = {"West Elizabeth": (140, 160, 112), "New Austin": (214, 176, 118), "Nuevo Paraiso": (212, 146, 98)}

    def rough(box):
        x0, y0, x1, y1 = box
        pts = []
        steps = 14
        for i in range(steps):
            pts.append((x0 + (x1 - x0) * i / steps, y0 + rnd.uniform(-9, 9)))
        for i in range(steps):
            pts.append((x1 + rnd.uniform(-9, 9), y0 + (y1 - y0) * i / steps))
        for i in range(steps):
            pts.append((x1 - (x1 - x0) * i / steps, y1 + rnd.uniform(-9, 9)))
        for i in range(steps):
            pts.append((x0 + rnd.uniform(-9, 9), y1 - (y1 - y0) * i / steps))
        return pts

    labels = labels or {}
    anywhere = boxes.get("Anywhere")
    boxes = {k: v for k, v in boxes.items() if k != "Anywhere"}
    over = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    od = ImageDraw.Draw(over)
    for region, box in boxes.items():
        pts = rough(box)
        od.polygon(pts, fill=tint[region] + (150,))
        od.line(pts + [pts[0]], fill=(84, 52, 30, 255), width=4)
    img.alpha_composite(over)
    d = ImageDraw.Draw(img)

    # (rivers removed 2026-11-05, user request)
    na, np_, we = boxes["New Austin"], boxes["Nuevo Paraiso"], boxes["West Elizabeth"]

    def mountain(x, y, s):
        d.polygon([(x - s, y), (x, y - s * 1.2), (x + s, y)], fill=(130, 96, 64, 255), outline=(70, 44, 26, 255))
        d.polygon([(x - s * 0.28, y - s * 0.86), (x, y - s * 1.2), (x + s * 0.28, y - s * 0.86)], fill=(240, 236, 228, 255))

    def cactus(x, y, s):
        g = (70, 110, 60, 255)
        d.rounded_rectangle((x - s * 0.18, y - s, x + s * 0.18, y), s * 0.18, fill=g)
        d.rounded_rectangle((x - s * 0.6, y - s * 0.7, x - s * 0.35, y - s * 0.3), s * 0.12, fill=g)
        d.rectangle((x - s * 0.6, y - s * 0.42, x, y - s * 0.3), fill=g)
        d.rounded_rectangle((x + s * 0.35, y - s * 0.85, x + s * 0.6, y - s * 0.45), s * 0.12, fill=g)
        d.rectangle((x, y - s * 0.57, x + s * 0.6, y - s * 0.45), fill=g)

    def pine(x, y, s):
        for k in range(3):
            w = s * (0.7 - k * 0.18)
            d.polygon([(x - w, y - k * s * 0.32), (x, y - s * 0.55 - k * s * 0.32), (x + w, y - k * s * 0.32)],
                      fill=(46, 86, 54, 255))
        d.rectangle((x - s * 0.08, y, x + s * 0.08, y + s * 0.18), fill=(90, 60, 30, 255))

    scenery = []                                                             # (y, x, size, drawer), drawn back to front

    def clear(x, y, s):
        # a pin is a 36 px square with its label under it (y + 22 .. y + 42, up to ~70 px each side): keep scenery off
        # both, and off other scenery so nothing piles up
        for px, py in keepout:
            if px - 66 - s * 0.6 < x < px + 66 + s * 0.6 and py - 24 < y < py + 46 + s:
                return False
        return all(abs(qx - x) > (qs + s) * 0.7 or abs(qy - y) > (qs + s) * 0.5 for qy, qx, qs, _ in scenery)

    def scatter(box, fn, count, s, band=None, x_min=0):
        # band: (top, bottom) offsets from the box top for the base line; x_min: keep clear of the region's name label
        x0, y0, x1, y1 = box
        top, bottom = band or (70, y1 - y0 - 20)
        placed, tries = 0, 0
        while placed < count and tries < count * 60:
            tries += 1
            x, y, size = rnd.uniform(x0 + 30 + x_min, x1 - 30), rnd.uniform(y0 + top, y0 + bottom), s * rnd.uniform(0.8, 1.2)
            if clear(x, y, size):
                scenery.append((y, x, size, fn))
                placed += 1

    def mesa(x, y, s):                                                       # flat-topped sandstone butte, New Austin style
        rock, shade, ink = (178, 92, 58, 255), (140, 66, 40, 255), (84, 40, 22, 255)
        w, h = s * 1.2, s * 1.1
        d.polygon([(x - w, y), (x - w * 0.55, y - h), (x + w * 0.55, y - h), (x + w, y)], fill=rock, outline=ink)
        d.polygon([(x + w * 0.2, y), (x + w * 0.35, y - h), (x + w * 0.55, y - h), (x + w, y)], fill=shade)
        for k in (0.35, 0.65):                                               # rock strata
            yy, inset = y - h * k, w * 0.45 * k
            d.line([(x - w + inset, yy), (x + w - inset, yy)], fill=ink, width=1)

    def adobe(x, y, s):
        wall, dark = (200, 140, 92, 255), (120, 70, 40, 255)
        d.rectangle((x - s * 0.7, y - s * 0.7, x + s * 0.7, y), fill=wall, outline=dark, width=2)
        d.rectangle((x - s * 0.75, y - s * 0.8, x + s * 0.75, y - s * 0.66), fill=(176, 118, 74, 255), outline=dark)
        for k in range(4):                                                  # roof beams poking out
            bx = x - s * 0.55 + k * s * 0.37
            d.rectangle((bx, y - s * 0.75, bx + s * 0.1, y - s * 0.62), fill=(90, 54, 30, 255))
        d.rectangle((x - s * 0.15, y - s * 0.38, x + s * 0.15, y), fill=(84, 52, 30, 255))      # door
        d.rectangle((x + s * 0.3, y - s * 0.5, x + s * 0.5, y - s * 0.32), fill=(84, 52, 30, 255))  # window

    # a skyline along the top of each territory (between its name label and the first row of pins), then fill-in
    scatter(we, mountain, 4, 30, band=(52, 66), x_min=300)
    scatter(we, mountain, 3, 28)
    scatter(we, pine, 26, 22)
    scatter(na, mesa, 5, 26, band=(50, 66), x_min=270)
    scatter(na, mesa, 2, 26)
    scatter(na, cactus, 18, 22)
    scatter(np_, adobe, 4, 28, band=(50, 66), x_min=170)
    scatter(np_, cactus, 14, 22)
    for y, x, size, fn in sorted(scenery, key=lambda t: t[0]):
        fn(x, y, size)

    if anywhere:                                                            # checks that can happen anywhere
        x0, y0, x1, y1 = anywhere
        d.rounded_rectangle(anywhere, 14, fill=(244, 228, 192, 120), outline=(84, 52, 30, 255), width=3)
        f = ImageFont.truetype(FONT, 26)
        d.text((x0 + 16, y0 + 10), "Anywhere", fill=(70, 36, 20, 255), font=f)
        for name, px, py in anywhere_pins:                                   # a small drawing above each pin
            badge(d, name, px, py - 40)

    big = ImageFont.truetype(FONT, 34)
    for region, box in boxes.items():                                       # region names on a paper label
        region = labels.get(region, region)
        w = d.textlength(region, font=big)
        d.rounded_rectangle((box[0] + 14, box[1] + 8, box[0] + 34 + w, box[1] + 54), 8, fill=(244, 228, 192, 235),
                            outline=(84, 52, 30, 255), width=3)
        d.text((box[0] + 24, box[1] + 12), region, fill=(70, 36, 20, 255), font=big)

    # compass rose
    cx, cy, r = compass or (1090, 310, 52)
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=(84, 52, 30, 255), width=3)
    for k, a in enumerate(range(0, 360, 45)):
        rr = r if k % 2 == 0 else r * 0.6
        ang = math.radians(a - 90)
        side = math.radians(a)
        tip = (cx + math.cos(ang) * rr, cy + math.sin(ang) * rr)
        d.polygon([tip, (cx + math.cos(side) * 9, cy + math.sin(side) * 9), (cx - math.cos(side) * 9, cy - math.sin(side) * 9)],
                  fill=(150, 30, 26, 255) if k == 0 else (84, 52, 30, 255))
    d.text((cx - 9, cy - r - 36), "N", fill=(84, 52, 30, 255), font=ImageFont.truetype(FONT, 26))

    # title ribbon
    title = ImageFont.truetype(FONT, 36)
    sub = ImageFont.truetype(FONT, 22)
    tx0, ty0, tx1, ty1 = title_box or (610, 70, 1160, 190)
    d.polygon([(tx0 - 30, ty0 + 20), (tx0, ty0 + 20), (tx0, ty1 - 20), (tx0 - 30, ty1 - 20), (tx0 - 12, (ty0 + ty1) / 2)],
              fill=(120, 26, 22, 255))
    d.polygon([(tx1 + 30, ty0 + 20), (tx1, ty0 + 20), (tx1, ty1 - 20), (tx1 + 30, ty1 - 20), (tx1 + 12, (ty0 + ty1) / 2)],
              fill=(120, 26, 22, 255))
    d.rounded_rectangle((tx0, ty0, tx1, ty1), 10, fill=(170, 36, 30, 255), outline=(84, 20, 16, 255), width=4)
    for text, font, yy in (("RED DEAD REDEMPTION", title, ty0 + 14), ("~ Archipelago ~", sub, ty0 + 62)):
        w = d.textlength(text, font=font)
        d.text(((tx0 + tx1 - w) / 2, yy), text, fill=(250, 238, 210, 255), font=font)
    img.convert("RGB").save(path)


def logo(path):
    """Small square pack logo: a red tile with a revolver crossed over a rope ring and 'AP'."""
    img, d = _canvas("deadeye")
    d.ellipse((10 * S, 10 * S, 54 * S, 54 * S), outline=(232, 200, 140, 255), width=3 * S)
    font = ImageFont.truetype(FONT, 22 * S)
    w = d.textlength("AP", font=font)
    d.text(((N - w) / 2, 19 * S), "AP", font=font, fill=(250, 238, 210, 255))
    _finish(img, path)
