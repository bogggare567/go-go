#!/usr/bin/env python3
"""Checks GO-GO OLED text bounds against the real font_cyr.h metrics.

Catches the v16.19 class of bugs that code review missed:
- Cyrillic GFXfont drawn with baseline=y (letters clipped above screen edge)
  when y is meant as the visual top.
- Long status strings overlapping the battery icon (x<=13) or link icon (x>=104).
"""
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

font_src = open(os.path.join(REPO, "font_cyr.h"), encoding="utf-8").read()
ui_src = open(os.path.join(REPO, "ui_screens.cpp"), encoding="utf-8").read()
util_src = open(os.path.join(REPO, "util.cpp"), encoding="utf-8").read()

failures = []


def check(name, cond, detail=""):
    print(("  ok   " if cond else "  FAIL ") + name + (f"  {detail}" if detail and not cond else ""))
    if not cond:
        failures.append(name)


m = re.search(r"CourierCyr7pt8bBitmaps\[\][^=]*=\s*\{(.*?)\};", font_src, re.S)
bitmaps = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]+)", m.group(1))] if m else []
m2 = re.search(r"CourierCyr7pt8bGlyphs\[\][^=]*=\s*\{(.*?)\};", font_src, re.S)
body = re.sub(r"//[^\n]*", "", m2.group(1)) if m2 else ""
glyphs = [tuple(int(x.strip()) for x in g.split(",")) for g in re.findall(r"\{([^{}]+)\}", body)]
check("parsed CourierCyr7pt8b bitmaps and 162 glyphs", len(bitmaps) > 1000 and len(glyphs) == 162,
      f"bitmaps={len(bitmaps)} glyphs={len(glyphs)}")


def ru_codes(text):
    out = []
    for ch in text:
        o = ord(ch)
        if o < 0x80:
            out.append(o)
        elif 0x0410 <= o <= 0x042F:  # А-Я
            out.append(0x90 + (o - 0x0410))
        elif 0x0430 <= o <= 0x043F:  # а-п
            out.append(0xB0 + (o - 0x0430))
        elif 0x0440 <= o <= 0x044F:  # р-я
            out.append(0x80 + (o - 0x0440))
        elif ch == "Ё":
            out.append(0xC0)
        elif ch == "ё":
            out.append(0xC1)
    return out


check("util.cpp ru() mapping matches documented c2-byte table",
      "else buf[j++] = (char)c2;" in util_src and "0xC0" in util_src and "0xC1" in util_src)


def text_bounds(codes, size):
    """Mirrors Adafruit_GFX::charBounds (wrap=true, width=128) at cursor (0,0)."""
    minx, miny, maxx, maxy = 0x7FFF, 0x7FFF, -1, -1
    x = 0
    for c in codes:
        gw, gh, xa, xo, yo = glyphs[c - 0x20][1:6]
        if x + (xo + gw) * size > 128:
            x = 0
        x1, y1 = x + xo * size, yo * size
        x2, y2 = x1 + gw * size - 1, y1 + gh * size - 1
        minx, miny = min(minx, x1), min(miny, y1)
        maxx, maxy = max(maxx, x2), max(maxy, y2)
        x += xa * size
    if maxx < minx or maxy < miny:
        return 0, 0, 0, 0
    return minx, miny, maxx - minx + 1, maxy - miny + 1


check("drawCenteredText compensates x1/y1 so y is visual top (GFXfont baseline fix)",
      "(SCREEN_WIDTH - w) / 2 - x1, y - y1" in ui_src)

m_draw = re.search(r"void drawGoScreen\(\)\s*\{(.*?)\n\}", ui_src, re.S)
check("found drawGoScreen body", m_draw is not None)
top_strings = []
if m_draw:
    body_go = m_draw.group(1)
    for expr in re.findall(r'top\s*=\s*([^;]+);', body_go):
        for lit in re.findall(r'"([^"]+)"', expr):
            if lit not in top_strings:
                top_strings.append(lit)
    # ternaries have two literals on one line, picked up by findall above
check("extracted status strings from drawGoScreen", len(top_strings) >= 6, f"got {top_strings}")

print("drawGoScreen status line fit (avail x: 15..102, y: 0..12):")
for s in top_strings:
    codes = ru_codes(s)
    x1, y1, w, h = text_bounds(codes, 1)
    cur_x = (128 - w) // 2 - x1
    cur_y = 2 - y1
    vis_l, vis_r = cur_x + x1, cur_x + x1 + w
    vis_t, vis_b = cur_y + y1, cur_y + y1 + h
    ok = (vis_l >= 15 and vis_r <= 103 and vis_t >= 0 and vis_b <= 13)
    check(f"{s!r} fits clear of icons and button", ok,
          f"vis_x=[{vis_l}..{vis_r}] vis_y=[{vis_t}..{vis_b}]")

m_nowifi = re.search(r'ru\("([^"]+)"\),\s*(\d+),\s*(\d+)', ui_src)
check("drawNoConnection Cyrillic status present", m_nowifi is not None)
if m_nowifi:
    txt, y, size = m_nowifi.group(1), int(m_nowifi.group(2)), int(m_nowifi.group(3))
    x1, y1, w, h = text_bounds(ru_codes(txt), size)
    cur_x, cur_y = (128 - w) // 2 - x1, y - y1
    vis_l, vis_r = cur_x + x1, cur_x + x1 + w
    vis_t, vis_b = cur_y + y1, cur_y + y1 + h
    check(f"{txt!r} size={size} fully visible above hint line",
          vis_l >= 0 and vis_r <= 128 and vis_t >= 12 and vis_b <= 38,
          f"vis_x=[{vis_l}..{vis_r}] vis_y=[{vis_t}..{vis_b}]")

if failures:
    print(f"\nFAIL - {len(failures)} check(s) failed: {failures}")
    sys.exit(1)
print("\nOK - all OLED layout checks passed.")
