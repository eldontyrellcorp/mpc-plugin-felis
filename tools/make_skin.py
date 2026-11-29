#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""make_skin.py - draws Felis's touch UI for the MPC into skins/ (and preview/*.png to look at).

    python3 tools/make_skin.py          (after a native build: reads build/params.json)

The look: the front panel of the 1970s two-oscillator "cat" as its 2020 reissue has it. A black panel with white
silk-screen; each section in a thin rounded outline with screws; black knobs with a white pointer in a ring of
ticks; vertical faders with round caps (red for the keyboard and the filter, white for the oscillators and the
noise, grey for the envelopes) and their scales; black slide switches with a white lever, their positions marked
with the small wave and envelope pictures; the patch sockets, the MIDI sockets, wooden cheeks. The maker's name and
logo are not there: the name is Felis, with a cat of its own.

Pages (function keys):
  F1 PANEL, PATCH  the whole front panel, every control where it is on the instrument; (F1 again) the patch bay
  F2 VCO 1, VCO 2  (press F2 again for VCO 2)
  F3 VCF
  F4 ENV           the transient generators
  F5 KYBD . VCA    the keyboard section, the VCA, the noise
On the zoomed pages each row of controls is a bank of the four Q-Links (top row first); on PANEL the banks are the
VCO 1, VCO 2, VCF and envelope sections' main controls.

The layout is written in the coordinates of a 1536 x 610 picture of the panel (the reissue's published top view),
then mapped to each page: positions are stretched to fit, the controls themselves keep their shape (a scale of
their own). A switch is one button per position: touch a position to move the lever there. The input sockets are patched
inside the plugin: touch one to pick its source (a plug shows in it, the source's name under it); PATCH has the
sources and the attenuators.

Needs Pillow. The JSON writer follows Rack-95's tools/make_skin.py (same author); the format: docs/ui-reference.md
of the MPC Plugin SDK.
"""

import json
import math
import os
import random

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "skins")
PREVIEW = os.path.join(ROOT, "preview")
SS = 2                       # supersampling of the page pictures
W, H = 1280, 628
KNOB_FRAMES = 127

# colours
PANEL = (24, 24, 26)
SILK = (238, 238, 234)
OUTLINE = (150, 150, 152)
CAPS = {"red": (222, 36, 30), "white": (240, 240, 236), "grey": (150, 150, 154)}
FOCUS = (255, 255, 255)


# ------------------------------------------------------------------------------------------------ the panel
# In the photo's coordinates. K: a knob; S: a switch (positions listed top to bottom; the parameter's choices
# count from the bottom); F: a fader (slot top, slot bottom); labels of a control are offsets from it (scaled with
# the control).
def K(p, x, y, labels=()):
    return dict(kind="knob", p=p, x=x, y=y, labels=list(labels))


def S(p, x, y, pos, labels_side="right", h=40, extra=()):
    return dict(kind="switch", p=p, x=x, y=y, pos=list(pos), side=labels_side, h=h, labels=list(extra))


def F(p, x, y0, y1, cap, scale="right", ends=(), name=None, bipolar=False):
    return dict(kind="fader", p=p, x=x, y0=y0, y1=y1, cap=cap, scale=scale, ends=list(ends), name=name, bipolar=bipolar)


SECTIONS = {
    # name: (box, title, title y)
    "midi": ((42, 15, 338, 150), None, 0),
    "kbd": ((42, 352, 338, 530), None, 0),
    "vco1": ((345, 15, 645, 530), "VCO 1", 519),
    "vco2": ((652, 15, 882, 530), "VCO 2", 519),
    "vcf": ((888, 15, 1097, 530), "VCF", 519),
    "tg": ((1104, 157, 1395, 530), "TRANSIENT GENERATORS", 519),
    "vca": ((1402, 157, 1495, 345), "VCA", 335),
    "noise": ((1402, 352, 1495, 530), None, 0),
}

LFO_POS = ["~sine", "~square", "S+H"]
CONTROLS = {
    "kbd": [
        F("Pitch Bend", 77, 370, 480, "red", scale="center", ends=[("+1", "top", 22), ("-1", "bottom", 22)], name="PITCH\nBEND", bipolar=True),
        S("Octave Shift", 140, 423, ["+2", "0", "-2"], labels_side="above", h=40),
        F("Glide", 203, 370, 480, "red", scale="right", ends=[("MAX", "top", -24), ("MIN", "bottom", -24)], name="GLIDE"),
        F("LFO Freq", 265, 370, 480, "red", scale="right", ends=[("30Hz", "top", 28), ("0.03Hz", "bottom", 32)], name="LFO\nFREQ"),
    ],
    "vco1": [
        K("VCO1 Fine", 401, 100, [(-24, 40, "-"), (0, 41, "FINE"), (26, 40, "+")]),
        K("VCO1 Coarse", 496, 100, [(-30, 30, "0.2Hz"), (0, 41, "COARSE"), (32, 30, "2KHz")]),
        S("Kbd Control", 590, 102, ["POLY", "OFF", "MONO"]),
        S("VCO1 Mod 1", 401, 198, LFO_POS),
        S("VCO1 Mod 2", 496, 198, ["~adsr", "~ar", "VCO 2"]),
        S("PW Source", 590, 198, ["~sine", "~adsr", "DC"]),
        K("VCO1 Depth 1", 401, 290),
        K("VCO1 Depth 2", 496, 290),
        K("Pulse Width", 590, 290, [(-32, 33, "~sqwide"), (32, 33, "~pulses")]),
        F("VCO1 Sub", 401, 366, 480, "white", name="SUB\nOCTAVE"),
        F("VCO1 Saw", 464, 366, 480, "white", name="~saw"),
        F("VCO1 Triangle", 527, 366, 480, "white", name="~tri"),
        F("VCO1 Pulse", 590, 366, 480, "white", scale=None, name="~pulses"),
    ],
    "vco2": [
        K("VCO2 Fine", 720, 100, [(-24, 40, "-"), (0, 41, "FINE TUNE"), (26, 40, "+")]),
        S("Sync", 815, 102, ["MODE A", "OFF", "MODE B"]),
        S("VCO2 Mod 1", 720, 198, LFO_POS),
        S("VCO2 Mod 2", 815, 198, ["~adsr", "~ar", "VCO 1"]),
        K("VCO2 Depth 1", 720, 290),
        K("VCO2 Depth 2", 815, 290),
        F("VCO2 Sub", 705, 366, 480, "white", name="SUB\nOCTAVE"),
        F("VCO2 Square", 768, 366, 480, "white", name="~square"),
        F("VCO2 Saw", 831, 366, 480, "white", scale=None, name="~saw"),
    ],
    "vcf": [
        S("VCO1 Audio", 945, 107, ["ON", "OFF"], h=34),
        K("VCF Kbd", 1040, 97, [(-30, 43, "OFF"), (35, 43, "MAX")]),
        S("VCF Mod 1", 945, 198, LFO_POS),
        S("VCF Mod 2", 1040, 198, ["~adsr", "~ar", "VCO 1"]),
        K("VCF Depth 1", 945, 290),
        K("VCF Depth 2", 1040, 290),
        F("Cutoff", 961, 366, 480, "red", name="Fc"),
        F("Resonance", 1024, 366, 480, "red", scale=None, name="Q"),
    ],
    "tg": [
        F("Attack", 1155, 180, 285, "grey", name="~adsrA"),
        F("Decay", 1218, 180, 285, "grey", name="~adsrD"),
        F("Sustain", 1280, 180, 285, "grey", name="~adsrS"),
        F("Release", 1343, 180, 285, "grey", scale=None, name="~adsrR"),
        F("AR Attack", 1155, 365, 480, "grey", name="A"),
        F("AR Release", 1218, 365, 480, "grey", scale=None, name="R"),
        S("ADSR Repeat", 1280, 352, ["GATED", "OFF", "AUTO"], extra=[(0, 40, "ADSR\nREPEAT")]),
        S("S+H Source", 1280, 449, ["VCO 1", "NOISE"], h=36, extra=[(0, 40, "SAMPLE\n+ HOLD")]),
        F("LFO Delay", 1343, 375, 470, "grey", scale="left", ends=[("5 SEC.", "top", 28), ("0", "bottom", 20)], name="LFO\nDELAY"),
    ],
    "vca": [
        S("VCA Mode", 1447, 200, ["~adsr", "~ar", "BYPASS"]),
        K("Volume", 1447, 290),
    ],
    "noise": [
        F("Noise Level", 1447, 370, 480, "white", name="NOISE\nLEVEL"),
    ],
}

# free silk-screen: (x, y, text, size) in photo coordinates; "rule" texts get lines either side
FREE_TEXT = {
    "vco1": [(450, 48, "FREQUENCY", 12), (590, 50, "KEYBOARD\nCONTROL", 12), (590, 239, "PULSE WIDTH", 12),
             (496, 340, "rule:MODULATION DEPTH", 11), (496, 356, "rule:AUDIO LEVEL", 11)],
    "vco2": [(815, 62, "SYNC", 12), (767, 340, "rule:MODULATION DEPTH", 11), (767, 356, "rule:AUDIO LEVEL", 11)],
    "vcf": [(945, 41, "VCO 1\nAUDIO", 12), (1040, 41, "KEYBOARD\nCONTROL", 12), (993, 340, "rule:MODULATION DEPTH", 11)],
    "tg": [(1155, 167, "A", 12), (1218, 167, "D", 12), (1280, 167, "S", 12), (1343, 167, "R", 12),
           (1155, 350, "~ar", 12), (1218, 350, "~ar", 12)],
    "vca": [(1447, 241, "VOLUME", 12)],
}
# arrows from a switch to the knob under it
ARROWS = {"vco1": [(401, 228, 248), (496, 228, 248), (590, 228, 233), (590, 333, 356)],
          "vco2": [(720, 228, 248), (815, 228, 248)], "vcf": [(945, 228, 248), (1040, 228, 248)]}
SCREWS = [(66, 18), (570, 18), (966, 18), (1468, 18), (66, 528), (570, 528), (966, 528), (1468, 528)]
JACKS = [  # (x, y, label)
    (1128, 65, "VCO1 CV"), (1180, 65, "GATE"), (1128, 123, "VCO2 CV"), (1180, 123, "VCF Fc"),
    (1237, 123, "VCF Q"), (1290, 123, "EXT AUDIO"), (1343, 123, "VCA CV"),
    (1237, 65, "KB CV"), (1290, 65, "GATE"), (1343, 65, "ADSR ~adsr"), (1395, 65, "AR ~ar"),
    (1400, 123, "PHONES"), (1453, 123, "MAIN OUT")]


# the input sockets that are patched: (source parameter, amount parameter, photo x, y, the cable's colour)
SOCKETS = [("VCO1 CV", "VCO1 CV Amt", 1128, 65, (236, 196, 40)), ("Gate In", "Gate In Amt", 1180, 65, (180, 120, 230)),
           ("VCO2 CV", "VCO2 CV Amt", 1128, 123, (240, 130, 30)), ("VCF Fc CV", "VCF Fc Amt", 1180, 123, (220, 40, 36)),
           ("VCF Q CV", "VCF Q Amt", 1237, 123, (50, 120, 230)), ("VCA CV", "VCA CV Amt", 1343, 123, (60, 180, 90))]
SOCKET_TITLES = {"VCO1 CV": "VCO1 CV", "Gate In": "GATE", "VCO2 CV": "VCO2 CV", "VCF Fc CV": "VCF Fc",
                 "VCF Q CV": "VCF Q", "VCA CV": "VCA CV"}


# ------------------------------------------------------------------------------------------------ the pages
class Page:
    """a page: its name, function key, how photo coordinates map to it, its sections and Q-Link banks"""

    def __init__(self, name, fn, sub, sections, xmap, ymap, scale, banks, full=False):
        self.name, self.fn, self.sub = name, fn, sub
        self.sections = sections            # [(section name, its own xmap or None)]
        self.xmap, self.ymap = xmap, ymap     # piecewise linear: [(photo, page), ...]
        self.e = scale                        # the controls' own scale (photo units to pixels)
        self.banks = banks                    # [(rect in page px, [4 parameter names or None])]
        self.full = full


def pw(points, v):
    for (a0, b0), (a1, b1) in zip(points, points[1:]):
        if v <= a1 or (a1, b1) == points[-1]:
            t = (v - a0) / float(a1 - a0)
            return b0 + t * (b1 - b0)
    return points[-1][1]


VCO_Y = [(15, 4), (48, 26), (62, 42), (100, 104), (128, 144), (141, 156), (178, 180), (198, 212), (218, 244),
         (241, 264), (290, 330), (333, 376), (340, 392), (356, 406), (366, 418), (480, 566), (490, 580),
         (503, 596), (519, 612), (530, 625)]


def section_box(name):
    return SECTIONS[name][0]


def build_pages():
    pages = []
    # F1 PANEL: the whole panel inside the wooden cheeks
    px = [(35, 16), (1500, 1264)]
    py = [(8, 3), (538, 625)]
    m = lambda x, y: (pw(px, x), pw(py, y))
    def rect(sec):
        x0, y0, x1, y1 = section_box(sec)
        a, b = m(x0, y0)
        c, d = m(x1, y1)
        return (a, b, c - a, d - b)
    pages.append(Page("PANEL", 0, 0, [(s, None) for s in SECTIONS], px, py, 0.86, [
        (rect("vco1"), ["VCO1 Coarse", "VCO1 Fine", "VCO1 Depth 1", "Pulse Width"]),
        (rect("vco2"), ["VCO2 Fine", "VCO2 Depth 1", "VCO2 Depth 2", "VCO2 Saw"]),
        (rect("vcf"), ["Cutoff", "Resonance", "VCF Depth 2", "VCF Kbd"]),
        (rect("tg"), ["Attack", "Decay", "Sustain", "Release"]),
    ], full=True))
    pages.append(Page("PATCH", 0, 1, [], [(0, 0), (1, 1)], [(0, 0), (1, 1)], 1.0, [
        ((296, 6 + 205 * r, 908, 200), [SOCKETS[2 * r][0], SOCKETS[2 * r][1], SOCKETS[2 * r + 1][0], SOCKETS[2 * r + 1][1]])
        for r in range(3)]))

    def zoom(name, fn, sub, sec, x0, x1, rows):
        bx0, _, bx1, _ = section_box(sec)
        xmap = [(bx0, x0), (bx1, x1)]
        bands = []
        for (ya, yb), params in rows:
            bands.append(((x0 - 4, pw(VCO_Y, ya), x1 - x0 + 8, pw(VCO_Y, yb) - pw(VCO_Y, ya)), params))
        return Page(name, fn, sub, [(sec, None)], xmap, VCO_Y, 1.4, bands)

    pages.append(zoom("VCO 1", 1, 0, "vco1", 300, 1200, [
        ((24, 170), ["VCO1 Fine", "VCO1 Coarse", "Kbd Control", None]),
        ((172, 250), ["VCO1 Mod 1", "VCO1 Mod 2", "PW Source", None]),
        ((252, 392), ["VCO1 Depth 1", "VCO1 Depth 2", "Pulse Width", None]),
        ((394, 512), ["VCO1 Sub", "VCO1 Saw", "VCO1 Triangle", "VCO1 Pulse"]),
    ]))
    pages.append(zoom("VCO 2", 1, 1, "vco2", 380, 1110, [
        ((24, 170), ["VCO2 Fine", "Sync", None, None]),
        ((172, 250), ["VCO2 Mod 1", "VCO2 Mod 2", None, None]),
        ((252, 392), ["VCO2 Depth 1", "VCO2 Depth 2", None, None]),
        ((394, 512), ["VCO2 Sub", "VCO2 Square", "VCO2 Saw", None]),
    ]))
    pages.append(zoom("VCF", 2, 0, "vcf", 390, 1060, [
        ((24, 170), ["VCO1 Audio", "VCF Kbd", None, None]),
        ((172, 250), ["VCF Mod 1", "VCF Mod 2", None, None]),
        ((252, 392), ["VCF Depth 1", "VCF Depth 2", None, None]),
        ((394, 512), ["Cutoff", "Resonance", None, None]),
    ]))
    # F4 ENV: the transient generators
    tg_x = [(1104, 300), (1395, 1200)]
    tg_y = [(157, 4), (167, 20), (180, 40), (285, 230), (300, 254), (330, 280), (350, 296), (365, 314),
            (480, 540), (503, 576), (519, 610), (530, 625)]
    pages.append(Page("ENV", 3, 0, [("tg", None)], tg_x, tg_y, 1.5, [
        ((296, 14, 908, 268), ["Attack", "Decay", "Sustain", "Release"]),
        ((296, 278, 908, 340), ["AR Attack", "AR Release", "ADSR Repeat", "LFO Delay"]),
        ((690, 470, 190, 130), ["S+H Source", None, None, None]),
    ]))
    # F5 KYBD . VCA: the keyboard section above, the VCA and the noise below
    kb_x = [(42, 300), (338, 1200)]
    kb_y = [(352, 4), (370, 40), (480, 236), (503, 280), (530, 300)]
    vca_x = [(1402, 330), (1495, 690)]
    vca_y = [(157, 310), (200, 380), (241, 432), (290, 520), (335, 606), (345, 624)]
    noise_x = [(1402, 760), (1495, 1120)]
    noise_y = [(352, 310), (370, 344), (480, 540), (503, 590), (530, 624)]
    pages.append(Page("KYBD . VCA", 4, 0, [("kbd", (kb_x, kb_y)), ("vca", (vca_x, vca_y)), ("noise", (noise_x, noise_y))],
                      kb_x, kb_y, 1.5, [
        ((296, 2, 908, 302), ["Pitch Bend", "Octave Shift", "Glide", "LFO Freq"]),
        ((296, 306, 908, 320), ["VCA Mode", "Volume", "Noise Level", None]),
    ]))
    return pages


# ------------------------------------------------------------------------------------------------ JSON helpers
class O(list):
    pass


def obj(*pairs):
    return O(pairs)


def dumps(o):
    if isinstance(o, O):
        return "{" + ", ".join(json.dumps(k) + ": " + dumps(v) for k, v in o) + "}"
    if isinstance(o, (list, tuple)):
        return "[" + ", ".join(dumps(v) for v in o) + "]"
    return json.dumps(o)


def argb(rgb, a=255):
    return "%02x%02x%02x%02x" % (a, rgb[0], rgb[1], rgb[2])


TRANSPARENT = obj(("version", 1), ("focussed", obj(("version", 1), ("colour", "0"), ("image", ""))),
                  ("unfocussed", obj(("version", 1), ("colour", "0"), ("image", ""))))


def bounds(rect, focus="No", invalid="Show", when="Always"):
    return obj(("version", 1), ("acceptsHWFocus", focus), ("showWhenDataModelInvalid", invalid),
               ("whenVisible", when), ("boundsType", "Absolute"), ("bounds", "%g %g %g %g" % tuple(round(v) for v in rect)))


def entry(name, typ, data, rect, remap=None, **kw):
    return obj(("version", 2),
               ("componentData", obj(("version", 1), ("name", name), ("type", typ), ("data", data))),
               ("handle remapping", obj(("version", 1), ("map", [obj(("key", k), ("value", v)) for k, v in (remap or [])]))),
               ("bounds", bounds(rect, **kw)))


def action(on, handler, extra=""):
    return obj(("version", 1), ("onAction", on), ("handler", handler), ("handleName", "Data"), ("additionalData", extra))


def component(children, overlay=None, qlink=True):
    acts = [action("Mouse Down", "Q-Link")] if qlink else []
    if overlay:
        acts += [action("Double Click", "Show Overlay", overlay), action("Enter Pressed", "Show Overlay", overlay)]
    return obj(("version", 2), ("actions", acts), ("backgroundData", TRANSPARENT), ("ignoreMousePresses", False),
               ("disableCoarseDataWheel", False), ("componentsData", children))


def text_style(height, colour, just, style="SemiBold", case="Original"):
    return obj(("version", 1), ("font", obj(("version", 1), ("name", "Titillium Web"), ("style", style), ("height", float(height)))),
               ("colour", colour), ("justification", just), ("case", case))


def label(kind, rect, height, colour, just, style="SemiBold"):
    data = O([("version", 1), ("textStyle", text_style(height, colour, just, style)), ("type", kind), ("handleName", "Data")])
    return entry(kind.lower(), "Label", data, rect)


def text_when(text, rect, height, colour, just, param_index, k, n):
    """a fixed text shown only while parameter param_index is at choice k of n (bound to that parameter: a text
    bound to nothing did not show under a condition on the device, MultiTones)"""
    cond = "IndexedEnabling/%d/%d/Parameter %d" % (k, n, param_index)
    data = O([("version", 1), ("textStyle", text_style(height, colour, just, "Bold")), ("type", "Text"),
              ("handleName", "Parameter %d" % param_index), ("text", text)])
    b = obj(("version", 2), ("acceptsHWFocus", "No"), ("showWhenDataModelInvalid", "Show"), ("whenVisible", "Always"),
            ("boundsType", "Absolute"), ("bounds", "%g %g %g %g" % tuple(round(v) for v in rect)),
            ("additionalInvalidatingHandles", [cond]))
    return obj(("version", 2), ("componentData", obj(("version", 1), ("name", "text"), ("type", "Label"), ("data", data))),
               ("handle remapping", obj(("version", 1), ("map", []))), ("bounds", b))


def image(name, file, rect):
    return entry(name, "Image", obj(("version", 2), ("imageType", "Regular"), ("colour", "0"), ("image", file)), rect)


def focus_ring(w, h):
    return entry("focus", "Focus", obj(("version", 1), ("backgroundColour", "14ffffff"), ("outlineColour", argb(FOCUS)),
                                       ("backgroundInset", 2.0), ("outlineThickness", 2.0)),
                 (0, 0, w, h), when="WhenFocussed")


def knob_overlay(polarity):
    focus_lost = [obj(("version", 1), ("onAction", "Focus Lost"), ("handler", "Focus Lost"), ("handleName", "Focus Lost"), ("additionalData", ""))]
    data = O([("version", 2), ("version", 1), ("actions", focus_lost), ("overlayType", "Knob With Header"), ("scaleType", "Linear"),
              ("polarityType", polarity), ("showMinusSign", True), ("handleName", "Data")])
    dark = obj(("version", 1), ("focussed", obj(("version", 1), ("colour", "ff1e1d1e"), ("image", ""))),
               ("unfocussed", obj(("version", 1), ("colour", "ff1e1d1e"), ("image", ""))))
    return obj(("version", 2), ("actions", []), ("backgroundData", dark), ("ignoreMousePresses", True), ("disableCoarseDataWheel", False),
               ("componentsData", [entry("overlay", "KnobOverlay", data, (0, 0, 1280, 800))]))


def film(name, strip, frames, rect):
    return entry(name, "Knob", obj(("version", 2), ("knobType", "FilmStrip"), ("filmStrip", strip), ("numFrames", frames),
                                   ("invert", False), ("handleName", "Data")), rect)


def button(name, on, off, k, n, rect):
    return entry(name, "Button", obj(("version", 2), ("onImage", on), ("offImage", off), ("buttonId", k),
                                     ("numButtonsInGroup", n), ("handleName", "Data"), ("gestureBehaviour", "Instant")), rect)


# ------------------------------------------------------------------------------------------------ drawing
def pil():
    global Image, ImageDraw, ImageFont, ImageFilter
    from PIL import Image, ImageDraw, ImageFont, ImageFilter  # noqa: F401


def font_path(kind):
    base = "/usr/share/fonts/truetype/"
    cands = {"bold": [base + "roboto/unhinted/RobotoCondensed-Bold.ttf", base + "dejavu/DejaVuSansCondensed-Bold.ttf"],
             "logo": [base + "roboto/unhinted/RobotoTTF/Roboto-Black.ttf", base + "dejavu/DejaVuSans-Bold.ttf"],
             "reg": [base + "roboto/unhinted/RobotoCondensed-Regular.ttf", base + "dejavu/DejaVuSansCondensed.ttf"]}[kind]
    for p in cands:
        if os.path.isfile(p):
            return p
    raise SystemExit("make_skin.py: no TrueType font found (install fonts-roboto or fonts-dejavu)")


_fonts = {}


def font(kind, size):
    k = (kind, int(round(size * SS)))
    if k not in _fonts:
        _fonts[k] = ImageFont.truetype(font_path(kind), k[1])
    return _fonts[k]


def sc(*v):
    return tuple(int(round(x * SS)) for x in v)


def icon(d, kind, cx, cy, s, col=SILK):
    """the small pictures of the panel, centred at (cx, cy), s: their size (about the height of a capital)"""
    w = s * 1.4
    h = s * 0.9
    lw = max(1, int(round(s * 0.13 * SS)))
    x0, x1, y0, y1 = cx - w / 2, cx + w / 2, cy - h / 2, cy + h / 2
    pts = None
    if kind == "sine":
        pts = [(x0 + w * t / 24, cy - h / 2 * math.sin(2 * math.pi * t / 24)) for t in range(25)]
    elif kind == "square":
        pts = [(x0, y1), (x0, y0), (cx, y0), (cx, y1), (x1, y1), (x1, y0)]
    elif kind == "sqwide":
        pts = [(x0, y1), (x0 + w * 0.15, y1), (x0 + w * 0.15, y0), (x1 - w * 0.15, y0), (x1 - w * 0.15, y1), (x1, y1)]
    elif kind == "pulses":
        pts = []
        for k in range(3):
            a = x0 + w * k / 3
            pts += [(a, y1), (a + w * 0.08, y1), (a + w * 0.08, y0), (a + w * 0.2, y0), (a + w * 0.2, y1)]
        pts.append((x1, y1))
    elif kind == "saw":
        pts = [(x0, y1), (x0, y0), (cx, y1), (cx, y0), (x1, y1)]
    elif kind == "tri":
        pts = [(x0, y1), (x0 + w / 4, y0), (cx, y1), (x0 + 3 * w / 4, y0), (x1, y1)]
    elif kind.startswith("adsr"):
        pts = [(x0, y1), (x0 + w * 0.18, y0), (x0 + w * 0.4, cy), (x0 + w * 0.7, cy), (x1, y1)]
    elif kind == "ar":
        pts = [(x0, y1), (x0 + w * 0.12, y0), (x1 - w * 0.12, y0), (x1, y1)]
    if pts:
        d.line([sc(*p) for p in pts], fill=col + (255,), width=lw, joint="curve")


def silk(d, cx, cy, text, size, col=SILK, kind="bold", anchor="mm"):
    """a text or an icon (~name), several lines centred on (cx, cy)"""
    lines = text.split("\n")
    lh = size * 1.12
    y = cy - lh * (len(lines) - 1) / 2
    for ln in lines:
        parts = ln.split(" ~")
        if ln.startswith("~"):
            icon(d, ln[1:], cx, y, size, col)
        elif len(parts) == 2:                                 # a word and an icon after it
            d.text(sc(cx - size * 0.6, y), parts[0], font=font(kind, size), fill=col + (255,), anchor="rm")
            icon(d, parts[1], cx + size * 0.4, y, size * 0.9, col)
        else:
            d.text(sc(cx, y), ln, font=font(kind, size), fill=col + (255,), anchor=anchor)
        y += lh


def panel_background(img, wood):
    d = ImageDraw.Draw(img)
    rnd = random.Random(7)
    d.rectangle((0, 0, img.size[0], img.size[1]), fill=PANEL + (255,))
    for _ in range(int(W * H * 0.04)):                        # a fine powder-coat grain
        x, y = rnd.randrange(img.size[0]), rnd.randrange(img.size[1])
        v = rnd.randint(-5, 5)
        d.point((x, y), fill=(PANEL[0] + v, PANEL[1] + v, PANEL[2] + v, 255))
    if wood:
        for x0 in (0, W - 14):
            base = (86, 40, 20)
            d.rectangle(sc(x0, 0, x0 + 14, H), fill=base + (255,))
            for k in range(26):
                yy = rnd.uniform(0, H)
                c = (base[0] + rnd.randint(-18, 20), base[1] + rnd.randint(-10, 10), base[2] + rnd.randint(-6, 6), 255)
                d.line(sc(x0, yy, x0 + 14, yy + rnd.uniform(-6, 6)), fill=c, width=SS)
            d.line(sc(x0 + (13 if x0 == 0 else 1), 0, x0 + (13 if x0 == 0 else 1), H), fill=(30, 14, 6, 255), width=SS)


def box(d, rect, title, title_y, mapf, e):
    x0, y0, x1, y1 = rect
    a, b = mapf(x0, y0)
    c, dd = mapf(x1, y1)
    d.rounded_rectangle(sc(a, b, c, dd), radius=int(7 * SS), outline=OUTLINE + (255,), width=max(1, int(1.5 * SS)))
    if title:
        tx, ty = mapf((x0 + x1) / 2, title_y)
        d.text(sc(tx, ty), title, font=font("bold", 13 * e), fill=SILK + (255,), anchor="mm")


def screw(d, x, y, r):
    d.ellipse(sc(x - r, y - r, x + r, y + r), fill=(52, 52, 56, 255), outline=(10, 10, 12, 255), width=SS)
    d.ellipse(sc(x - r * 0.75, y - r * 0.75, x + r * 0.75, y + r * 0.75), fill=(38, 38, 42, 255))
    k = r * 0.55
    d.line(sc(x - k, y - k, x + k, y + k), fill=(12, 12, 14, 255), width=max(1, int(r * 0.3 * SS)))
    d.line(sc(x - k, y + k, x + k, y - k), fill=(12, 12, 14, 255), width=max(1, int(r * 0.3 * SS)))


def jack(d, x, y, r):
    d.ellipse(sc(x - r, y - r, x + r, y + r), fill=(190, 190, 194, 255))
    d.ellipse(sc(x - r * 0.8, y - r * 0.8, x + r * 0.8, y + r * 0.8), fill=(120, 120, 124, 255))
    d.ellipse(sc(x - r * 0.48, y - r * 0.48, x + r * 0.48, y + r * 0.48), fill=(6, 6, 8, 255))


def din(d, x, y, r):
    d.ellipse(sc(x - r, y - r, x + r, y + r), fill=(170, 170, 174, 255))
    d.ellipse(sc(x - r * 0.86, y - r * 0.86, x + r * 0.86, y + r * 0.86), fill=(20, 20, 22, 255))
    for k in range(5):
        a = math.radians(-180 + 45 * k)
        px, py = x + r * 0.5 * math.cos(a), y + r * 0.5 * math.sin(a) + r * 0.05
        d.ellipse(sc(px - r * 0.08, py - r * 0.08, px + r * 0.08, py + r * 0.08), fill=(200, 200, 200, 255))
    d.rectangle(sc(x - r * 0.12, y + r * 0.62, x + r * 0.12, y + r * 0.86), fill=(170, 170, 174, 255))


def led(d, x, y, r, lit):
    col = (255, 70, 50) if lit else (110, 26, 20)
    if lit:
        for k in range(6, 0, -1):
            a = int(18 * (7 - k))
            d.ellipse(sc(x - r - k, y - r - k, x + r + k, y + r + k), fill=(255, 60, 40, a // 4))
    d.ellipse(sc(x - r, y - r, x + r, y + r), fill=col + (255,))
    d.ellipse(sc(x - r * 0.45, y - r * 0.6, x + r * 0.1, y - r * 0.1), fill=(255, 220, 200, 160 if lit else 60))


def cat_logo(d, x, y, s):
    """Felis's own cat: a sitting cat seen from the side, in white lines (an original drawing)"""
    col = SILK + (255,)
    lw = max(1, int(s * 0.09 * SS))
    # body
    d.ellipse(sc(x - s * 0.55, y - s * 0.2, x + s * 0.55, y + s * 1.0), outline=col, width=lw)
    # head and ears
    hx, hy, hr = x + s * 0.2, y - s * 0.45, s * 0.34
    d.ellipse(sc(hx - hr, hy - hr, hx + hr, hy + hr), fill=PANEL + (255,), outline=col, width=lw)
    for side in (-1, 1):
        ex = hx + side * hr * 0.55
        d.polygon([sc(ex - hr * 0.35, hy - hr * 0.7), sc(ex + side * hr * 0.15, hy - hr * 1.55), sc(ex + hr * 0.35, hy - hr * 0.7)],
                  fill=PANEL + (255,), outline=col)
        d.line([sc(ex - hr * 0.35, hy - hr * 0.7), sc(ex + side * hr * 0.15, hy - hr * 1.55), sc(ex + hr * 0.35, hy - hr * 0.7)], fill=col, width=lw)
    # eyes, whiskers
    for side in (-1, 1):
        d.ellipse(sc(hx + side * hr * 0.38 - s * 0.04, hy - s * 0.05, hx + side * hr * 0.38 + s * 0.04, hy + s * 0.05), fill=col)
        for k in (-1, 0, 1):
            d.line(sc(hx + side * hr * 0.5, hy + hr * 0.35, hx + side * hr * 1.6, hy + hr * 0.25 + k * hr * 0.25), fill=col, width=max(1, lw // 2))
    # stripes on the body, the tail curling round the front
    for k in range(4):
        yy = y + s * (0.05 + 0.2 * k)
        d.arc(sc(x - s * 0.55, yy - s * 0.1, x - s * 0.1, yy + s * 0.18), 200, 330, fill=col, width=lw)
    pts = [(x + s * 0.5, y + s * 0.85), (x + s * 0.9, y + s * 0.95), (x + s * 1.1, y + s * 0.7), (x + s * 1.0, y + s * 0.45)]
    d.line([sc(*p) for p in pts], fill=col, width=lw, joint="curve")


# ------------------------------------------------------------------------------------------------ strips
def knob_strip(size):
    """knob_<size>.png: a black knob with a knurled skirt and a white line, turned through 300 degrees"""
    name = "knob_%d.png" % size
    path = os.path.join(OUT, name)
    if os.path.exists(path):
        return name
    S4 = 4
    N = size * S4
    c = N / 2
    R = N * 0.47
    body = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    sh = Image.new("L", (N, N), 0)
    ImageDraw.Draw(sh).ellipse((c - R + N * 0.02, c - R + N * 0.05, c + R + N * 0.02, c + R + N * 0.05), fill=200)
    sh = sh.filter(ImageFilter.GaussianBlur(N * 0.03))
    body.paste((0, 0, 0, 255), (0, 0), sh)
    d = ImageDraw.Draw(body)
    # the knurled skirt: ridges lit from the top left
    n = 36
    for i in range(n):
        a0 = 360.0 * i / n
        facing = math.cos(math.radians(a0 - 315))
        v = int(max(18, min(110, 46 + 34 * facing)))
        pts = [(c, c)] + [(c + R * math.sin(math.radians(a0 + t * 10.0 / 6)), c - R * math.cos(math.radians(a0 + t * 10.0 / 6))) for t in range(7)]
        d.polygon(pts, fill=(v, v, v + 2, 255))
    # the cap: dark, a soft highlight at the top left
    r2 = R * 0.8
    cap = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    cp = cap.load()
    for y in range(int(c - r2) - 1, int(c + r2) + 2):
        for x in range(int(c - r2) - 1, int(c + r2) + 2):
            dx, dy = (x + 0.5 - c) / r2, (y + 0.5 - c) / r2
            rr = dx * dx + dy * dy
            if rr > 1.0:
                continue
            v = 22 + 18 * max(0.0, -(dx + dy) * 0.7) * (1 - rr) + 4 * rr
            edge = 1.0 if rr < 0.96 else max(0.0, (1.0 - rr) / 0.04)
            cp[x, y] = (int(v), int(v), int(v + 3), int(255 * edge))
    body.alpha_composite(cap)
    strip = Image.new("RGBA", (size, size * KNOB_FRAMES), (0, 0, 0, 0))
    for f in range(KNOB_FRAMES):
        ang = math.radians(-150.0 + 300.0 * f / (KNOB_FRAMES - 1.0))
        im = body.copy()
        dd = ImageDraw.Draw(im)
        dd.line([(c + R * 0.25 * math.sin(ang), c - R * 0.25 * math.cos(ang)), (c + R * 0.95 * math.sin(ang), c - R * 0.95 * math.cos(ang))],
                fill=(246, 246, 242, 255), width=int(N * 0.055))
        strip.paste(im.resize((size, size), Image.LANCZOS), (0, f * size))
    strip.save(path, optimize=True)
    return name


def fader_strip(cap, travel, cap_d):
    """fader_<colour>_<travel>_<cap>.png: a round cap from the bottom (frame 0) to the top of its travel"""
    frames = max(2, min(101, 15800 // (travel + cap_d + 4)))
    name = "fader_%s_%d_%d.png" % (cap, travel, cap_d)
    path = os.path.join(OUT, name)
    if os.path.exists(path):
        return name, frames
    w, h = cap_d + 8, travel + cap_d + 4
    S4 = 4
    col = CAPS[cap]
    one = Image.new("RGBA", (w * S4, (cap_d + 8) * S4), (0, 0, 0, 0))
    sh = Image.new("L", one.size, 0)
    ImageDraw.Draw(sh).ellipse((5 * S4, 6 * S4, (cap_d + 5) * S4, (cap_d + 7) * S4), fill=190)
    sh = sh.filter(ImageFilter.GaussianBlur(2 * S4))
    one.paste((0, 0, 0, 255), (0, 0), sh)
    cp = Image.new("RGBA", one.size, (0, 0, 0, 0))
    px = cp.load()
    cx, cy, r = (4 + cap_d / 2) * S4, (3 + cap_d / 2) * S4, cap_d / 2 * S4
    for y in range(int(cy - r) - 1, int(cy + r) + 2):
        for x in range(int(cx - r) - 1, int(cx + r) + 2):
            dx, dy = (x + 0.5 - cx) / r, (y + 0.5 - cy) / r
            rr = dx * dx + dy * dy
            if rr > 1.0:
                continue
            lit = 0.82 + 0.3 * max(0.0, -(dx * 0.6 + dy * 0.8)) - 0.25 * rr ** 2
            edge = 1.0 if rr < 0.95 else max(0.0, (1.0 - rr) / 0.05)
            px[x, y] = (min(255, int(col[0] * lit)), min(255, int(col[1] * lit)), min(255, int(col[2] * lit)), int(255 * edge))
    one.alpha_composite(cp)
    one = one.resize((w, cap_d + 8), Image.LANCZOS)
    strip = Image.new("RGBA", (w, h * frames), (0, 0, 0, 0))
    for f in range(frames):
        t = f / (frames - 1.0)
        top = int(round((1 - t) * travel))
        strip.alpha_composite(one, (0, f * h + top - 2 if top >= 2 else f * h))
    strip.save(path, optimize=True)
    return name, frames


def lever_images(sw, sh_):
    """lever_<w>_<h>.png: the switch's white lever (seen from above, ribbed); none_<w>_<h>.png: nothing"""
    on = "lever_%d_%d.png" % (sw, sh_)
    off = "none_%d_%d.png" % (sw, sh_)
    if not os.path.exists(os.path.join(OUT, on)):
        S4 = 4
        im = Image.new("RGBA", (sw * S4, sh_ * S4), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        m = 2 * S4
        d.rounded_rectangle((m, m, sw * S4 - m, sh_ * S4 - m), radius=2 * S4, fill=(236, 236, 232, 255), outline=(150, 150, 150, 255), width=S4)
        for k in range(1, 5):
            yy = m + (sh_ * S4 - 2 * m) * k / 5
            d.line((m + S4, yy, sw * S4 - m - S4, yy), fill=(170, 170, 168, 255), width=S4)
        im.resize((sw, sh_), Image.LANCZOS).save(os.path.join(OUT, on))
        Image.new("RGBA", (sw, sh_), (0, 0, 0, 0)).save(os.path.join(OUT, off))
    return on, off


def plug_strip(size, colour, n):
    """plug_<size>_<rgb>.png: n frames, the first an empty socket (nothing), the others a patch cable's plug in it,
    seen from the front: its coloured sleeve, ribbed, the cable hanging down out of the picture"""
    name = "plug_%d_%02x%02x%02x.png" % (size, colour[0], colour[1], colour[2])
    path = os.path.join(OUT, name)
    if os.path.exists(path):
        return name
    S4 = 4
    N = size * S4
    c = N / 2
    im = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    dark = tuple(int(v * 0.55) for v in colour)
    # the cable, down to the bottom edge
    d.rectangle((c - N * 0.12, c, c + N * 0.12, N), fill=dark + (255,))
    d.rectangle((c - N * 0.12, c, c - N * 0.05, N), fill=tuple(min(255, int(v * 0.8)) for v in colour) + (255,))
    # the sleeve: a ring of ribs, lit at the top left
    R_ = N * 0.42
    for i in range(48):
        a0 = 360.0 * i / 48
        lit = 0.65 + 0.35 * math.cos(math.radians(a0 - 315))
        col = tuple(min(255, int(v * lit)) for v in colour)
        pts = [(c, c)] + [(c + R_ * math.sin(math.radians(a0 + t * 7.5 / 3)), c - R_ * math.cos(math.radians(a0 + t * 7.5 / 3))) for t in range(4)]
        d.polygon(pts, fill=col + (255,))
    d.ellipse((c - R_ * 0.62, c - R_ * 0.62, c + R_ * 0.62, c + R_ * 0.62), fill=dark + (255,))
    d.ellipse((c - R_ * 0.3, c - R_ * 0.3, c + R_ * 0.3, c + R_ * 0.3), fill=(30, 30, 32, 255))
    d.ellipse((c - R_ * 0.55, c - R_ * 0.58, c - R_ * 0.1, c - R_ * 0.3), fill=(255, 255, 255, 60))
    one = im.resize((size, size), Image.LANCZOS)
    strip = Image.new("RGBA", (size, size * n), (0, 0, 0, 0))
    for f in range(1, n):
        strip.alpha_composite(one, (0, f * size))
    strip.save(path, optimize=True)
    return name


def socket_control(p_src, colour, cx, cy, size, index, params, defs, children, prev, text_rect, text_h):
    """an input socket: its plug (bound to its source: touch to pick it) and the source's name while patched"""
    n = len(params[p_src]["choices"])
    strip = plug_strip(size, colour, n)
    rect = (cx - size / 2, cy - size / 2, size, size)
    cname = "plug_%d_%02x%02x%02x" % (size, colour[0], colour[1], colour[2])
    if cname not in defs:
        defs[cname] = component([focus_ring(size, size), film("plug", strip, n, (0, 0, size, size))], "knob overlay")
    children.append(entry(p_src, cname, obj(("version", 1), ("handleName", "Data")), rect,
                          remap=[("Data", "Parameter %d" % index[p_src])], focus="Yes"))
    prev.append(("plug", p_src, rect, strip, n))
    for k, src in enumerate(params[p_src]["choices"]):
        if k == 0:
            continue
        children.append(text_when(src.upper(), text_rect, text_h, argb(colour), "centred", index[p_src], k, n))


# ------------------------------------------------------------------------------------------------ main
def main():
    pil()
    params_path = os.path.join(ROOT, "build", "params.json")
    if not os.path.isfile(params_path):
        raise SystemExit("build/params.json is missing: run the SDK's tools/build.py . --target native first")
    info = json.load(open(params_path))
    params = {p["name"]: p for p in info["params"]}
    index = {n: p["index"] for n, p in params.items()}
    for sec in CONTROLS.values():
        for c in sec:
            if c["p"] not in index:
                raise SystemExit("make_skin.py: no parameter %r" % c["p"])

    os.makedirs(OUT, exist_ok=True)
    os.makedirs(PREVIEW, exist_ok=True)
    for d_ in (OUT, PREVIEW):
        for f in os.listdir(d_):
            if f.endswith((".png", ".json")):
                os.remove(os.path.join(d_, f))

    defs, tabs, qmaps, previews = {}, [], [], []
    defs["knob overlay"] = knob_overlay("Unipolar")
    defs["knob overlay bipolar"] = knob_overlay("Bipolar")

    for page in build_pages():
        img = Image.new("RGBA", (W * SS, H * SS), PANEL + (255,))
        panel_background(img, page.full)
        d = ImageDraw.Draw(img)
        e = page.e
        children, prev = [], []

        for sec, own in page.sections:
            xm, ym = own if own else (page.xmap, page.ymap)
            mapf = lambda x, y, xm=xm, ym=ym: (pw(xm, x), pw(ym, y))
            rect, title, ty = SECTIONS[sec]
            box(d, rect, title if page.full or sec in ("tg", "vca") else None, ty, mapf, e if not page.full else 0.95)
            for (x, y, text, size) in FREE_TEXT.get(sec, []):
                cx, cy = mapf(x, y)
                if text.startswith("rule:"):
                    t = text[5:]
                    tw = d.textlength(t, font=font("bold", size * e)) / SS
                    silk(d, cx, cy, t, size * e)
                    bx0 = mapf(rect[0], y)[0] + 12 * e
                    bx1 = mapf(rect[2], y)[0] - 12 * e
                    d.line(sc(bx0, cy, cx - tw / 2 - 6, cy), fill=SILK + (255,), width=max(1, int(1.2 * SS)))
                    d.line(sc(cx + tw / 2 + 6, cy, bx1, cy), fill=SILK + (255,), width=max(1, int(1.2 * SS)))
                else:
                    silk(d, cx, cy, text, size * e)
            for (x, ya, yb) in ARROWS.get(sec, []):
                ax, a0 = mapf(x, ya)
                _, a1 = mapf(x, yb)
                d.ellipse(sc(ax - 2.2 * e, a0 - 2.2 * e, ax + 2.2 * e, a0 + 2.2 * e), fill=SILK + (255,))
                d.line(sc(ax, a0, ax, a1 - 4 * e), fill=SILK + (255,), width=max(1, int(1.2 * SS)))
                d.polygon([sc(ax - 3.5 * e, a1 - 6 * e), sc(ax + 3.5 * e, a1 - 6 * e), sc(ax, a1)], fill=SILK + (255,))
            for c in CONTROLS.get(sec, []):
                place_control(d, img, c, mapf, e, index, params, defs, children, prev)

        if page.full:
            decorate_panel(d, page, index, defs, children, prev, params)
        elif page.name == "PATCH":
            side_strip(d, page)
            patch_page(d, index, params, defs, children, prev)
        else:
            side_strip(d, page)

        bg_name = "page_%s.png" % page.name.lower().replace(" ", "").replace(".", "_")
        img.resize((W, H), Image.LANCZOS).convert("RGB").save(os.path.join(OUT, bg_name), optimize=True)
        root = obj(("version", 2), ("actions", []),
                   ("backgroundData", obj(("version", 1), ("focussed", obj(("version", 1), ("colour", argb(PANEL)), ("image", ""))),
                                          ("unfocussed", obj(("version", 1), ("colour", argb(PANEL)), ("image", ""))))),
                   ("ignoreMousePresses", False), ("disableCoarseDataWheel", False),
                   ("componentsData", [image("panel", bg_name, (0, 0, W, H))] + children))
        tabs.append(obj(("version", 1), ("tabName", page.name), ("fnKeyIndex", page.fn), ("fnKeySubIndex", page.sub),
                        ("componentDefinition", root),
                        ("qlinkBoundsData", ["%d %d %d %d" % tuple(round(v) for v in r) for r, _ in page.banks])))
        ql = {}
        for b, (_, names) in enumerate(page.banks):
            for c, n in enumerate(names):
                ql[13 + c - 4 * b] = index[n] if n else -1
        qmaps.append(obj(("Tab", page.fn + 1), ("SubTab", page.sub + 1), ("Bank Direction", "RowTopDown"),
                         ("Q-Links", O([("Q-Link %d" % q, ql.get(q, -1)) for q in range(1, 17)]))))
        previews.append((bg_name, prev))

    tui = obj(("pageData", obj(
        ("version", 1),
        ("componentDefinitions", obj(("version", 2), ("importFiles", []),
                                     ("localComponentDefinitions", [obj(("key", k), ("value", v)) for k, v in defs.items()]))),
        ("replacementStrings", []),
        ("info", obj(("version", 1), ("type", "CompleteDescription"))),
        ("tabs", tabs))))
    open(os.path.join(OUT, "TUI.json"), "w").write(dumps(tui) + "\n")
    program_qlinks = ["Cutoff", "Resonance", "VCF Depth 2", "VCF Kbd", "Attack", "Decay", "Sustain", "Release",
                      "VCO1 Coarse", "VCO2 Fine", "Pulse Width", "Glide", "LFO Freq", "VCF Depth 1", "VCO1 Depth 1", "Volume"]
    qfile = obj(("version", 4), ("info", obj(("version", 1), ("type", "CompleteDescription"))),
                ("Screen Mode Q-Links", obj(("version", 4), ("map", qmaps))),
                ("Program Mode Q-Links", O([("Q-Link %d" % (i + 1), index[n]) for i, n in enumerate(program_qlinks)])))
    open(os.path.join(OUT, "Q-Links.json"), "w").write(dumps(qfile) + "\n")
    make_previews(previews, params)
    n_png = len([f for f in os.listdir(OUT) if f.endswith(".png")])
    big = max(Image.open(os.path.join(OUT, f)).size[1] for f in os.listdir(OUT) if f.endswith(".png"))
    print("skins/: %d pages, %d components, %d images (tallest %d px); previews in preview/" % (len(tabs), len(defs), n_png, big))


def place_control(d, img, c, mapf, e, index, params, defs, children, prev):
    p = c["p"]
    pi = index[p]
    if c["kind"] == "knob":
        cx, cy = mapf(c["x"], c["y"])
        size = int(round(46 * e)) // 2 * 2
        ring = 36 * e
        for k in range(11):                                           # the ring of ticks
            a = math.radians(-150 + 30 * k)
            r0, r1 = size / 2 + 3 * e, ring
            d.line(sc(cx + r0 * math.sin(a), cy - r0 * math.cos(a), cx + r1 * math.sin(a), cy - r1 * math.cos(a)),
                   fill=SILK + (255,), width=max(1, int(1.3 * SS)))
        for (dx, dy, text) in c["labels"]:
            silk(d, cx + dx * e, cy + dy * e, text, 10.5 * e)
        strip = knob_strip(size)
        rect = (cx - size / 2, cy - size / 2, size, size)
        cname = "knob_%d_%s" % (size, "bi" if p in ("VCO1 Fine", "VCO2 Fine") else "uni")
        if cname not in defs:
            defs[cname] = component([focus_ring(size, size), film("knob", strip, KNOB_FRAMES, (0, 0, size, size))],
                                    "knob overlay bipolar" if cname.endswith("bi") else "knob overlay")
        children.append(entry(p, cname, obj(("version", 1), ("handleName", "Data")), rect,
                              remap=[("Data", "Parameter %d" % pi)], focus="Yes"))
        prev.append(("knob", p, rect, strip))
    elif c["kind"] == "fader":
        cx, ya = mapf(c["x"], c["y0"])
        _, yb = mapf(c["x"], c["y1"])
        cap_d = int(round(26 * e))
        slot_w = 5 * e
        d.rounded_rectangle(sc(cx - slot_w / 2, ya, cx + slot_w / 2, yb), radius=int(slot_w / 2 * SS), fill=(4, 4, 5, 255),
                            outline=(70, 70, 74, 255), width=SS)
        # the scale: ten marks beside the slot (the centre one longer for a bipolar fader)
        top, bot = ya + cap_d / 2, yb - cap_d / 2
        for k in range(11):
            yy = top + (bot - top) * k / 10
            ln = 14 * e if (c["bipolar"] and k == 5) else (9 * e if k % 5 == 0 else 6.5 * e)
            sides = {"right": [1], "left": [-1], "center": [-1, 1], None: []}[c["scale"]]
            for s in sides:
                x0 = cx + s * (slot_w / 2 + 5 * e)
                d.line(sc(x0, yy, x0 + s * ln, yy), fill=SILK + (255,), width=max(1, int(1.2 * SS)))
        for (text, where, dx) in c["ends"]:
            yy = top if where == "top" else bot
            silk(d, cx + dx * e, yy, text, 10 * e)
        if c["name"]:
            n = c["name"]
            lines = n.count("\n") + 1
            silk(d, cx, yb + (10 + 6 * (lines - 1)) * e, n, 10.5 * e)
        travel = int(round(bot - top))
        strip, frames = fader_strip(c["cap"], travel, cap_d)
        rect = (cx - cap_d / 2 - 4, top - cap_d / 2 - 1, cap_d + 8, travel + cap_d + 4)
        cname = "fader_%s_%d_%d" % (c["cap"], travel, cap_d)
        if cname not in defs:
            defs[cname] = component([focus_ring(rect[2], rect[3]), film("fader", strip, frames, (0, 0, rect[2], rect[3]))],
                                    "knob overlay bipolar" if c["bipolar"] else "knob overlay")
        children.append(entry(p, cname, obj(("version", 1), ("handleName", "Data")), rect,
                              remap=[("Data", "Parameter %d" % pi)], focus="Yes"))
        prev.append(("fader", p, rect, strip, frames))
    else:
        cx, cy = mapf(c["x"], c["y"])
        n = len(c["pos"])
        sw_w = int(round(15 * e))
        sh_ = c["h"] * e
        x0, y0 = cx - sw_w / 2, cy - sh_ / 2
        # the housing: a black slot with a lit rim
        d.rounded_rectangle(sc(x0 - 2 * e, y0 - 2 * e, x0 + sw_w + 2 * e, y0 + sh_ + 2 * e), radius=int(2 * e * SS),
                            fill=(8, 8, 9, 255), outline=(120, 120, 124, 255), width=SS)
        cell = sh_ / n
        lev_h = int(round(cell * 1.15)) if n == 3 else int(round(cell * 0.95))
        on, off = lever_images(sw_w, lev_h)
        for k, text in enumerate(c["pos"]):
            py = y0 + cell * (k + 0.5)
            if c["side"] == "right":
                tx = cx + sw_w / 2 + 6 * e
                if text.startswith("~"):
                    icon(d, text[1:], tx + 7 * e, py, 9.5 * e)
                else:
                    d.text(sc(tx, py), text, font=font("bold", 9.5 * e), fill=SILK + (255,), anchor="lm")
            elif k in (0, n - 1):                                     # above: the end positions above and below
                yy = y0 - 10 * e if k == 0 else y0 + sh_ + 10 * e
                silk(d, cx, yy, text, 10 * e)
        for (dx, dy, text) in c["labels"]:
            silk(d, cx + dx * e, cy + dy * e + 6 * e * text.count("\n"), text, 10.5 * e)
        for k in range(n):
            choice = n - 1 - k                                       # positions top to bottom, choices from the bottom
            py = y0 + cell * (k + 0.5)
            rect = (cx - sw_w / 2, py - lev_h / 2, sw_w, lev_h)
            cname = "sw_%d_%d_%d_%d" % (sw_w, lev_h, choice, n)
            if cname not in defs:
                defs[cname] = component([button("lever", on, off, choice, n, (0, 0, sw_w, lev_h))], qlink=False)
            children.append(entry("%s %d" % (p, choice), cname, obj(("version", 1), ("handleName", "Data")), rect,
                                  remap=[("Data", "Parameter %d" % pi)]))
            prev.append(("lever", p, rect, choice, n, on))
        # a touch target over the whole switch for the Q-Link and its focus (behind the levers)
        hit = (x0 - 4 * e, y0 - 4 * e, sw_w + 8 * e, sh_ + 8 * e)
        cname = "swfocus_%d_%d" % (round(hit[2]), round(hit[3]))
        if cname not in defs:
            defs[cname] = component([focus_ring(round(hit[2]), round(hit[3]))], "knob overlay")
        children.insert(len(children) - n, entry(p + " focus", cname, obj(("version", 1), ("handleName", "Data")), hit,
                                                 remap=[("Data", "Parameter %d" % pi)], focus="Yes"))


def decorate_panel(d, page, index, defs, children, prev, params):
    m = lambda x, y: (pw(page.xmap, x), pw(page.ymap, y))
    e = page.e
    for (x, y) in SCREWS:
        screw(d, *m(x, y), 5.5)
    # the sockets: INPUT, OUTPUT, PHONES and MAIN OUT
    pts = [(1104, 15), (1205, 15), (1205, 88), (1368, 88), (1368, 150), (1104, 150)]
    d.line([sc(*m(*p)) for p in pts + [pts[0]]], fill=OUTLINE + (255,), width=int(1.5 * SS), joint="curve")
    for rect in ((1212, 15, 1495, 85), (1376, 92, 1495, 150)):
        a, b = m(rect[0], rect[1])
        c, dd = m(rect[2], rect[3])
        d.rounded_rectangle(sc(a, b, c, dd), radius=int(6 * SS), outline=OUTLINE + (255,), width=int(1.5 * SS))
    silk(d, *m(1155, 25), "INPUT", 11 * e)
    silk(d, *m(1300, 25), "OUTPUT", 11 * e)
    for (x, y, text) in JACKS:
        cx, cy = m(x, y)
        jack(d, cx, cy, 10 * e)
        silk(d, cx, cy - 17 * e, text, 7.5 * e)
    for (p_src, _amt, x, y, colour) in SOCKETS:              # the patched ones
        cx, cy = m(x, y)
        size = int(round(30 * e))
        socket_control(p_src, colour, cx, cy, size, index, params, defs, children, prev,
                       (cx - 34 * e, cy + 11 * e, 68 * e, 14 * e), 9)
    cx, cy = m(1455, 65)
    silk(d, cx, cy - 17 * e, "POWER", 7.5 * e)
    led(d, cx, cy, 4 * e, True)
    # MIDI
    silk(d, *m(180, 48), "MIDI IN", 10 * e)
    silk(d, *m(273, 48), "MIDI THRU", 10 * e)
    for x in (180, 273):
        din(d, *m(x, 95), 25 * e)
    ux, uy = m(85, 95)
    d.rectangle(sc(ux - 15 * e, uy - 14 * e, ux + 15 * e, uy + 14 * e), fill=(190, 190, 194, 255))
    d.rectangle(sc(ux - 11 * e, uy - 10 * e, ux + 11 * e, uy + 10 * e), fill=(10, 10, 12, 255))
    d.rectangle(sc(ux - 6 * e, uy - 4 * e, ux + 6 * e, uy + 6 * e), fill=(190, 190, 194, 255))
    silk(d, ux, uy - 28 * e, "USB", 9 * e)
    # the LFO lamp
    led(d, *m(318, 423), 4.2 * e, True)
    # the name, the cat, the program
    lx, ly = m(205, 292)
    d.text(sc(lx, ly), "Felis", font=font("logo", 54 * e), fill=SILK + (255,), anchor="ls")
    cat_logo(d, *m(110, 255), 38 * e)
    silk(d, *m(190, 318), "electronic music synthesizer", 12 * e)
    gx, gy = m(58, 168)
    gx1, gy1 = m(238, 214)
    d.rounded_rectangle(sc(gx - 4, gy - 4, gx1 + 4, gy1 + 4), radius=int(5 * SS), fill=(8, 8, 9, 255), outline=(90, 90, 94, 255), width=SS)
    d.rounded_rectangle(sc(gx, gy, gx1, gy1), radius=int(3 * SS), fill=(26, 6, 4, 255))
    d.text(sc(gx + 8, gy + 5), "PROGRAM", font=font("bold", 9 * e), fill=(255, 90, 60, 255), anchor="la")
    rect = (gx + 6, gy + 15 * e, gx1 - gx - 12, gy1 - gy - 15 * e - 2)
    defs["program_display"] = component([label("Value", (0, 0, rect[2], rect[3]), 22, "ffff5a3c", "left verticallyCentred", style="Bold")], qlink=False)
    children.append(entry("program name", "program_display", obj(("version", 1), ("handleName", "Data")), rect,
                          remap=[("Data", "Parameter %d" % index["Program View"])], invalid="Hide"))
    prev.append(("display", "Program View", rect))
    hit = (gx - 4, gy - 4, gx1 - gx + 8, gy1 - gy + 8)
    defs["program_touch"] = component([focus_ring(round(hit[2]), round(hit[3]))], "knob overlay")
    children.append(entry("program", "program_touch", obj(("version", 1), ("handleName", "Data")), hit,
                          remap=[("Data", "Parameter %d" % index["Program"])], focus="Yes"))
    # the random patch generator: its button and, under it, its kind (touch it to pick one)
    bx, by = m(250, 166)
    bx1, by1 = m(322, 195)
    bw, bh = int(round(bx1 - bx)), int(round(by1 - by))
    for name, lit in (("random_on.png", True), ("random_off.png", False)):
        random_button(bw, bh, lit).save(os.path.join(OUT, name))
    defs["random_button"] = component([button("button", "random_on.png", "random_off.png", 1, 1, (0, 0, bw, bh))], qlink=False)
    children.append(entry("random", "random_button", obj(("version", 1), ("handleName", "Data")), (bx, by, bw, bh),
                          remap=[("Data", "Parameter %d" % index["Random"])]))
    prev.append(("image", "random_off.png", (bx, by, bw, bh)))
    kx, ky = m(250, 200)
    kx1, ky1 = m(322, 216)
    d.rounded_rectangle(sc(kx, ky, kx1, ky1), radius=int(3 * SS), fill=(26, 6, 4, 255), outline=(90, 90, 94, 255), width=SS)
    krect = (kx + 3, ky + 1, kx1 - kx - 6, ky1 - ky - 2)
    defs["random_kind"] = component([focus_ring(round(krect[2]), round(krect[3])),
                                     label("Value", (0, 0, krect[2], krect[3]), 14, "ffff5a3c", "centred", style="Bold")], "knob overlay")
    children.append(entry("random kind", "random_kind", obj(("version", 1), ("handleName", "Data")), krect,
                          remap=[("Data", "Parameter %d" % index["Random Kind"])], focus="Yes"))
    prev.append(("smalltext", "Random Kind", krect))


def random_button(w, h, lit):
    """the RANDOM key: a dark rubber key with its name, lit red while it works"""
    S4 = 4
    im = Image.new("RGBA", (w * S4, h * S4), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    top, bot = ((255, 96, 70), (190, 30, 24)) if lit else ((74, 74, 80), (40, 40, 44))
    for y in range(h * S4):
        t = y / (h * S4)
        c = tuple(int(top[i] + (bot[i] - top[i]) * t) for i in range(3))
        d.line((0, y, w * S4, y), fill=c + (255,))
    mask = Image.new("L", im.size, 0)
    ImageDraw.Draw(mask).rounded_rectangle((S4, S4, w * S4 - S4, h * S4 - S4), radius=5 * S4, fill=255)
    out = Image.new("RGBA", im.size, (0, 0, 0, 0))
    out.paste(im, (0, 0), mask)
    d = ImageDraw.Draw(out)
    d.rounded_rectangle((S4, S4, w * S4 - S4, h * S4 - S4), radius=5 * S4, outline=(150, 150, 154, 255), width=S4)
    f = ImageFont.truetype(font_path("bold"), int(h * 0.42 * S4))
    d.text((w * S4 / 2, h * S4 / 2), "RANDOM", font=f, fill=(250, 250, 246, 255), anchor="mm")
    return out.resize((w, h), Image.LANCZOS)


def patch_page(d, index, params, defs, children, prev):
    """PATCH: the six input sockets, each with its source (the plug: touch it, or turn its Q-Link) and its
    attenuator; the outputs they can take, listed"""
    d.rounded_rectangle(sc(300, 4, 1200, 624), radius=int(7 * SS), outline=OUTLINE + (255,), width=int(1.5 * SS))
    for i, (p_src, p_amt, _x, _y, colour) in enumerate(SOCKETS):
        r, col = i // 2, i % 2
        x0, y0 = 300 + 450 * col, 6 + 205 * r
        if r:
            d.line(sc(312, y0 - 3, 1188, y0 - 3), fill=(70, 70, 74, 255), width=SS)
        if col:
            d.line(sc(750, y0 + 10, 750, y0 + 190), fill=(70, 70, 74, 255), width=SS)
        jx, jy = x0 + 120, y0 + 92
        d.text(sc(jx, y0 + 24), SOCKET_TITLES[p_src], font=font("bold", 22), fill=SILK + (255,), anchor="mm")
        d.text(sc(jx, y0 + 44), "IN", font=font("reg", 13), fill=(150, 150, 154, 255), anchor="mm")
        jack(d, jx, jy, 26)
        socket_control(p_src, colour, jx, jy, 76, index, params, defs, children, prev, (jx - 110, jy + 44, 220, 30), 20)
        # the attenuator
        kx, ky = x0 + 330, y0 + 96
        size = 70
        for k in range(11):
            a = math.radians(-150 + 30 * k)
            r0, r1 = size / 2 + 4, size / 2 + (16 if k in (0, 5, 10) else 11)
            d.line(sc(kx + r0 * math.sin(a), ky - r0 * math.cos(a), kx + r1 * math.sin(a), ky - r1 * math.cos(a)),
                   fill=SILK + (255,), width=max(1, int(1.3 * SS)))
        d.text(sc(kx - 52, ky + 42), "-", font=font("bold", 18), fill=SILK + (255,), anchor="mm")
        d.text(sc(kx + 52, ky + 42), "+", font=font("bold", 18), fill=SILK + (255,), anchor="mm")
        d.text(sc(kx, y0 + 24), "AMOUNT", font=font("bold", 16), fill=SILK + (255,), anchor="mm")
        strip = knob_strip(size)
        rect = (kx - size / 2, ky - size / 2, size, size)
        cname = "knob_%d_bi" % size
        if cname not in defs:
            defs[cname] = component([focus_ring(size, size), film("knob", strip, KNOB_FRAMES, (0, 0, size, size))], "knob overlay bipolar")
        children.append(entry(p_amt, cname, obj(("version", 1), ("handleName", "Data")), rect,
                              remap=[("Data", "Parameter %d" % index[p_amt])], focus="Yes"))
        prev.append(("knob", p_amt, rect, strip))
    d.text(sc(30, 470), "Sources: KB CV, GATE, ADSR, AR,", font=font("reg", 14), fill=(150, 150, 154, 255), anchor="ls")
    d.text(sc(30, 490), "LFO sine, square, S+H, VCO 1,", font=font("reg", 14), fill=(150, 150, 154, 255), anchor="ls")
    d.text(sc(30, 510), "VCO 2, velocity, mod wheel.", font=font("reg", 14), fill=(150, 150, 154, 255), anchor="ls")
    d.text(sc(30, 540), "VCO1 CV moves both VCOs.", font=font("reg", 14), fill=(150, 150, 154, 255), anchor="ls")


def side_strip(d, page):
    """the zoomed pages: the name and the cat on the left, the page's name"""
    d.text(sc(30, 92), "Felis", font=font("logo", 58), fill=SILK + (255,), anchor="ls")
    cat_logo(d, 205, 52, 30)
    d.text(sc(32, 118), "electronic music synthesizer", font=font("bold", 13), fill=SILK + (255,), anchor="ls")
    d.line(sc(30, 136, 268, 136), fill=OUTLINE + (255,), width=SS)
    d.text(sc(30, 176), page.name, font=font("bold", 30), fill=SILK + (255,), anchor="ls")
    y = 230
    names = ["PANEL / PATCH", "VCO 1 / VCO 2", "VCF", "ENV", "KYBD . VCA"]
    for k, n in enumerate(names):
        here = (k == page.fn)
        d.text(sc(30, y), "F%d  %s" % (k + 1, n), font=font("bold" if here else "reg", 16),
               fill=(SILK if here else (130, 130, 134)) + (255,), anchor="ls")
        y += 26
    d.text(sc(30, 600), "Each row: the four Q-Links.", font=font("reg", 14), fill=(130, 130, 134, 255), anchor="ls")


# ------------------------------------------------------------------------------------------------ previews
def make_previews(previews, params):
    for n, (bg_name, items) in enumerate(previews):
        img = Image.open(os.path.join(OUT, bg_name)).convert("RGBA")
        d = ImageDraw.Draw(img)
        for it in items:
            kind, p, rect = it[0], it[1], it[2]
            x, y, w, h = [int(round(v)) for v in rect]
            v = params[p]["default"] if p in params else 0
            if kind == "knob":
                s = Image.open(os.path.join(OUT, it[3]))
                f = int(round(v * (KNOB_FRAMES - 1)))
                img.alpha_composite(s.crop((0, f * w, w, f * w + w)), (x, y))
            elif kind == "fader":
                s = Image.open(os.path.join(OUT, it[3]))
                frames = it[4]
                fh = s.size[1] // frames
                f = int(round(v * (frames - 1)))
                img.alpha_composite(s.crop((0, f * fh, s.size[0], f * fh + fh)), (x, y))
            elif kind == "plug":
                s_ = Image.open(os.path.join(OUT, it[3]))
                f = int(round(v * (it[4] - 1)))
                img.alpha_composite(s_.crop((0, f * w, w, f * w + w)), (x, y))
            elif kind == "lever":
                choice, nn = it[3], it[4]
                if int(round(v * (nn - 1))) == choice:
                    img.alpha_composite(Image.open(os.path.join(OUT, it[5])), (x, y))
            elif kind == "image":
                img.alpha_composite(Image.open(os.path.join(OUT, p)), (x, y))
            elif kind == "smalltext":
                d.text((x + w / 2, y + h / 2), params[p]["display"].upper(), font=ImageFont.truetype(font_path("bold"), 13), fill=(255, 90, 60), anchor="mm")
            elif kind == "display":
                d.text((x, y + h / 2), params[p]["display"], font=ImageFont.truetype(font_path("bold"), 20), fill=(255, 90, 60), anchor="lm")
        img.convert("RGB").save(os.path.join(PREVIEW, "%02d_%s" % (n + 1, bg_name[5:])))


if __name__ == "__main__":
    main()
