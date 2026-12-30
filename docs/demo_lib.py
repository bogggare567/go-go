"""Shared rendering and CSS timeline helpers for GO-GO's demo SVGs.

Generators build pure vector SVG (plus pixel-exact 128x64 OLED framebuffers
matching firmware v16.20 ui_screens.cpp) with CSS @keyframes only — no base64
photos, no webfont downloads, no SMIL and no <script>, so files stay small,
work inside <img src="..."> on the site and render identically offline.

Legacy exports (FB, layer, qlab_window, cached_brand_font, ...) are kept so
docs/generate_manual_slides.py (which writes img/manual/**) still works and is
not invoked by our generators.
"""

import base64
import html
import os
import re
import subprocess
import urllib.request
from xml.sax.saxutils import escape as xml_escape

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TMP = os.path.join(REPO, "docs", ".demo_cache")

W, H = 128, 64
OLED = "#e6f3ff"
CARD_BG = "#101826"

SANS_FONT = "system-ui, -apple-system, 'Segoe UI', Roboto, sans-serif"
MONO_FONT = "ui-monospace, SFMono-Regular, Menlo, Consolas, monospace"

# Standard Adafruit_GFX 5x7 glcdfont, ASCII 0x20..0x7F (5 bytes per glyph).
# Embedded so generators never download anything or depend on docs/.demo_cache.
GLCDFONT_HEX = (
    "000000000000005f00000007000700147f147f14242a7f2a1223130864623649"
    "5620500008070300001c2241000041221c002a1c7f1c2a08083e080800807030"
    "000808080808000060600020100804023e5149453e00427f4000724949494621"
    "41494d331814127f1027454545393c4a49493141211109073649494936464949"
    "291e000014000000403400000008142241141414141400412214080201590906"
    "3e415d594e7c1211127c7f494949363e414141227f4141413e7f494949417f09"
    "0909013e414151737f0808087f00417f41002040413f017f081422417f404040"
    "407f021c027f7f0408107f3e4141413e7f090909063e4151215e7f0919294626"
    "4949493203017f01033f4040403f1f2040201f3f4038403f6314081463030478"
    "04036159494d43007f4141410204081020004141417f04020102044040404040"
    "000307080020545478407f284444383844444428384444287f38545454180008"
    "7e090218a4a49c787f0804047800447d40002040403d007f1028440000417f40"
    "007c047804787c080404783844444438fc1824241818242418fc7c0804040848"
    "5454542404043f44243c4040207c1c2040201c3c4030403c44281028444c9090"
    "907c4464544c4400083641000000770000004136080002010204023c2623263c"
)


def esc(text):
    return xml_escape(str(text))


def attr(text):
    return html.escape(str(text), quote=True)


def load_font():
    data = bytes.fromhex(GLCDFONT_HEX)
    out = [0] * (256 * 5)
    for code in range(0x20, 0x80):
        off = (code - 0x20) * 5
        for i in range(5):
            out[code * 5 + i] = data[off + i]
    return out


FONT = load_font()


def load_cyr_font():
    path = os.path.join(REPO, "font_cyr.h")
    src = open(path, encoding="utf-8").read()
    mb = re.search(r"CourierCyr7pt8bBitmaps\[\][^=]*=\s*\{(.*?)\};", src, re.S)
    mg = re.search(r"CourierCyr7pt8bGlyphs\[\][^=]*=\s*\{(.*?)\};", src, re.S)
    bitmaps = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]+)", mb.group(1))]
    body = re.sub(r"//[^\n]*", "", mg.group(1))
    glyphs = [tuple(int(v.strip()) for v in g.split(","))
              for g in re.findall(r"\{([^{}]+)\}", body)]
    return bitmaps, glyphs


CYR_BITMAPS, CYR_GLYPHS = load_cyr_font()


def ru_codes(text):
    """Mirror util.cpp ru(): UTF-8 continuation byte selects font_cyr.h glyph."""
    out = []
    for ch in text:
        o = ord(ch)
        if o < 0x80:
            out.append(o)
        elif 0x0410 <= o <= 0x042F:
            out.append(0x90 + (o - 0x0410))
        elif 0x0430 <= o <= 0x043F:
            out.append(0xB0 + (o - 0x0430))
        elif 0x0440 <= o <= 0x044F:
            out.append(0x80 + (o - 0x0440))
        elif ch == "Ё":
            out.append(0xC0)
        elif ch == "ё":
            out.append(0xC1)
    return out


def cached_macbook():
    os.makedirs(TMP, exist_ok=True)
    mac_small = os.path.join(TMP, "macbook_s.png")
    if not os.path.exists(mac_small):
        subprocess.run(["sips", "-Z", "1400", f"{REPO}/img/macbook.png", "--out", mac_small],
                       check=True, capture_output=True)
    return mac_small


def cached_brand_font():
    os.makedirs(TMP, exist_ok=True)
    brand_font = os.path.join(TMP, "unbounded-latin.woff2")
    if not os.path.exists(brand_font):
        urllib.request.urlretrieve(
            "https://fonts.gstatic.com/s/unbounded/v12/Yq6W-LOTXCb04q32xlpwu8ZfvRIkSQ.woff2",
            brand_font)
    return brand_font


def b64_file(path):
    return base64.b64encode(open(path, "rb").read()).decode()


class FB:
    def __init__(self, fill=0):
        self.px = [[fill] * W for _ in range(H)]

    def set(self, x, y, c=1):
        if 0 <= x < W and 0 <= y < H:
            self.px[y][x] = c

    def fill_rect(self, x, y, w, h, c=1):
        for yy in range(y, y + h):
            for xx in range(x, x + w):
                self.set(xx, yy, c)

    def draw_rect(self, x, y, w, h, c=1):
        for xx in range(x, x + w):
            self.set(xx, y, c); self.set(xx, y + h - 1, c)
        for yy in range(y, y + h):
            self.set(x, yy, c); self.set(x + w - 1, yy, c)

    def draw_line(self, x0, y0, x1, y1, c=1):
        dx, dy = abs(x1 - x0), abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx - dy
        x, y = x0, y0
        while True:
            self.set(x, y, c)
            if x == x1 and y == y1:
                break
            e2 = 2 * err
            if e2 > -dy:
                err -= dy; x += sx
            if e2 < dx:
                err += dx; y += sy

    def draw_circle(self, cx, cy, r, c=1):
        x, y, d = r, 0, 1 - r
        while x >= y:
            for (px, py) in [(x, y), (y, x), (-y, x), (-x, y), (-x, -y), (-y, -x), (y, -x), (x, -y)]:
                self.set(cx + px, cy + py, c)
            y += 1
            if d < 0:
                d += 2 * y + 1
            else:
                x -= 1
                d += 2 * (y - x) + 1

    def fill_circle(self, cx, cy, r, c=1):
        for dy in range(-r, r + 1):
            for dx in range(-r, r + 1):
                if dx * dx + dy * dy <= r * r:
                    self.set(cx + dx, cy + dy, c)

    def draw_char(self, x, y, ch, size, c):
        code = ord(ch)
        for i in range(5):
            line = FONT[code * 5 + i]
            for j in range(8):
                if line & 1:
                    if size == 1:
                        self.set(x + i, y + j, c)
                    else:
                        self.fill_rect(x + i * size, y + j * size, size, size, c)
                line >>= 1

    def text(self, x, y, s, size=1, c=1):
        for ch in s:
            self.draw_char(x, y, ch, size, c); x += 6 * size

    def centered(self, s, y, size=1, c=1):
        self.text((W - len(s) * 6 * size) // 2, y, s, size, c)

    def text_cyr_centered(self, s, top_y, size=1):
        """Exact CourierCyr7pt8b draw via fixed drawCenteredText (ui_screens.cpp:128-138)."""
        codes = ru_codes(s)
        minx = miny = 0x7FFF
        maxx = maxy = -1
        x = 0
        for code in codes:
            _off, gw, gh, xa, xo, yo = CYR_GLYPHS[code - 0x20]
            minx = min(minx, x + xo * size)
            miny = min(miny, yo * size)
            maxx = max(maxx, x + xo * size + gw * size - 1)
            maxy = max(maxy, yo * size + gh * size - 1)
            x += xa * size
        if maxx < minx or maxy < miny:
            return
        w = maxx - minx + 1
        cur_x = int((W - w) / 2) - minx
        cur_y = int(top_y - miny)
        cursor = 0
        for code in codes:
            off, gw, gh, xa, xo, yo = CYR_GLYPHS[code - 0x20]
            for yy in range(gh):
                for xx in range(gw):
                    bit = yy * gw + xx
                    if CYR_BITMAPS[off + bit // 8] & (0x80 >> (bit % 8)):
                        gx = cur_x + cursor + (xo + xx) * size
                        gy = cur_y + (yo + yy) * size
                        if size == 1:
                            self.set(gx, gy, 1)
                        else:
                            self.fill_rect(gx, gy, size, size, 1)
            cursor += xa * size

    def runs_path(self):
        parts = []
        for y in range(H):
            x = 0
            while x < W:
                if self.px[y][x]:
                    x0 = x
                    while x < W and self.px[y][x]:
                        x += 1
                    parts.append(f"M{x0} {y}h{x - x0}v1h-{x - x0}z")
                else:
                    x += 1
        return "".join(parts)


def layer(paths, name):
    return f'<g class="scr scr-{name}"><path d="{paths[name]}" fill="{OLED}"/></g>'


# ---------------------------------------------------------------------------
# Firmware-faithful 128x64 screens (ui_screens.cpp v16.20)
# ---------------------------------------------------------------------------
def power_icon(fb):
    fb.draw_rect(2, 2, 10, 5)
    fb.fill_rect(12, 3, 2, 3)
    fb.fill_rect(3, 3, 6, 3)


def connection_icon(fb, kind, state=True):
    if kind == "wifi":
        bars = 4 if state else 0
        for i in range(4):
            h = 2 + i * 2
            bx, by = 106 + i * 4, 8 - h
            if i < bars:
                fb.fill_rect(bx, by, 3, h)
            else:
                fb.draw_rect(bx, by, 3, h)
    elif kind == "ble":
        x, y = 110, 0  # drawConnectionIndicator(106,0) -> drawBLEIndicator(x+4=110, 0)
        if state:
            for (a, b, c, d) in [(3, 0, 3, 8), (3, 0, 6, 2), (6, 2, 0, 6),
                                 (0, 2, 6, 6), (6, 6, 3, 8)]:
                fb.draw_line(x + a, y + b, x + c, y + d)
        else:
            fb.draw_line(x + 3, y, x + 3, y + 8)
            fb.draw_line(x, y, x + 6, y + 8)
            fb.draw_line(x + 6, y, x, y + 8)
    elif kind in ("lora-tx", "lora-rx"):
        x, y = 104, 0  # drawLoRaIndicator(104, 0)
        fb.text(x, y + 1, "TX" if kind == "lora-tx" else "RX", 1, 1)
        if state:
            fb.fill_circle(x + 17, y + 5, 2)
        else:
            fb.draw_line(x + 14, y + 1, x + 20, y + 7)
            fb.draw_line(x + 20, y + 1, x + 14, y + 7)


def screen_go(top_text, kind="wifi", state=True):
    """drawGoScreen() — ui_screens.cpp:299-351."""
    fb = FB()
    power_icon(fb)
    connection_icon(fb, kind, state)
    fb.text_cyr_centered(top_text, 2)
    fb.fill_rect(34, 14, 60, 32, 1)
    fb.text(46, 18, "GO", 3, 0)
    fb.centered("soundkorb.ru", 54)
    return fb.runs_path()


def screen_go_sent(sent_line, kind="wifi", state=True):
    """drawGoSent() — ui_screens.cpp:353-378 (GO outline + SENT OSC/BLE/LORA or RX OUT)."""
    fb = FB()
    power_icon(fb)
    connection_icon(fb, kind, state)
    fb.draw_rect(34, 12, 60, 28, 1)
    fb.text(46, 14, "GO", 3, 1)
    fb.centered(sent_line, 50)
    return fb.runs_path()


def screen_panic_sent(sent_line, kind="wifi", state=True):
    """drawPanicSent() — ui_screens.cpp:380-405 (PANIC + sent line)."""
    fb = FB()
    power_icon(fb)
    connection_icon(fb, kind, state)
    fb.text(19, 12, "PANIC", 3, 1)
    fb.centered(sent_line, 48)
    return fb.runs_path()


def screen_link_ok(remote=True, peer_hex="4F9A2C", rssi=-61):
    """drawLoraLinkOK() — ui_screens.cpp:431-444."""
    fb = FB()
    power_icon(fb)
    connection_icon(fb, "lora-tx" if remote else "lora-rx", True)
    fb.centered("LINK OK", 10, 2)
    fb.centered(("RX " if remote else "TX ") + peer_hex, 32)
    fb.centered(f"RSSI {rssi} dBm", 45)
    fb.centered("GO / 3x MENU", 55)
    return fb.runs_path()


# ---------------------------------------------------------------------------
# CSS timeline builder: deterministic step-end partitions and linear motion
# ---------------------------------------------------------------------------
def _num(v):
    if isinstance(v, int):
        return str(v)
    s = f"{v:.2f}".rstrip("0").rstrip(".")
    return s if s else "0"


def _pct(t_ms, dur_ms):
    if abs(t_ms) < 1e-6:
        return "0%"
    if abs(t_ms - dur_ms) < 1e-6:
        return "100%"
    s = f"{t_ms * 100.0 / dur_ms:.6f}".rstrip("0").rstrip(".")
    return s + "%"


class StyleBuilder:
    def __init__(self, dur_ms):
        self.dur_ms = dur_ms
        self.kfs = []
        self.rules = [".oled-layer { opacity: 0; }"]
        self._seq = 0

    def _uid(self, prefix):
        self._seq += 1
        return f"{prefix}{self._seq}"

    def _add_anim(self, steps_css, timing="linear", extra_css=""):
        cls = self._uid("c")
        kf = self._uid("k")
        body = " ".join(f"{p} {{ {d} }}" for p, d in steps_css)
        self.kfs.append(f"@keyframes {kf} {{ {body} }}")
        dur_s = f"{self.dur_ms / 1000:g}s"
        tail = (" " + extra_css.strip()) if extra_css.strip() else ""
        self.rules.append(f".{cls} {{ animation: {kf} {dur_s} {timing} infinite;{tail} }}")
        return cls

    def motion(self, timed_decls, timing="linear", extra_css=""):
        """timed_decls: sorted list of (t_ms, 'prop: val; ...') covering cycle."""
        pts = dict(sorted((float(t), d) for t, d in timed_decls))
        items = sorted(pts.items())
        if items[0][0] > 0:
            items.insert(0, (0.0, items[0][1]))
        if items[-1][0] < self.dur_ms:
            items.append((self.dur_ms, items[-1][1]))
        steps = [(_pct(t, self.dur_ms), d) for t, d in items]
        if steps[-1][0] != "100%":
            steps.append(("100%", items[-1][1]))
        return self._add_anim(steps, timing, extra_css)

    def opacity_windows(self, windows, extra_css=""):
        wins = sorted((float(a), float(b)) for a, b in windows)
        for i in range(1, len(wins)):
            if wins[i][0] < wins[i - 1][1] - 1e-6:
                raise ValueError(f"overlapping opacity windows {wins}")
        bps = sorted({0.0} | {p for w in wins for p in w if 0.0 <= p < self.dur_ms})

        def val_at(t):
            return 1 if any(a - 1e-6 <= t < b - 1e-6 for a, b in wins) else 0

        steps = [(_pct(b, self.dur_ms), f"opacity:{val_at(b)}") for b in bps]
        steps.append(("100%", f"opacity:{val_at(0.0)}"))
        return self._add_anim(steps, "step-end", extra_css)

    def exclusive(self, group_id, items, oled=False):
        """items: list of (inner_svg, active_intervals_ms, aria_label).
        Asserts active intervals partition [0, dur_ms) exactly once at every instant.
        Emits paired step-end opacity layers at identical boundary percentages.
        """
        norm = []
        all_bps = {0.0}
        for inner, intervals, aria in items:
            ivs = sorted((float(a), float(b)) for a, b in intervals)
            if not ivs:
                raise ValueError(f"{group_id}: layer {aria!r} has no intervals")
            for a, b in ivs:
                if a < -1e-6 or b > self.dur_ms + 1e-6 or b <= a:
                    raise ValueError(f"{group_id}: bad interval {(a, b)}")
            merged = []
            for a, b in ivs:
                if merged and a <= merged[-1][1] + 1e-6:
                    merged[-1][1] = max(merged[-1][1], b)
                else:
                    merged.append([a, b])
            norm.append((inner, merged, aria))
            for a, b in merged:
                if a < self.dur_ms - 1e-6:
                    all_bps.add(round(a, 4))
                if b < self.dur_ms - 1e-6:
                    all_bps.add(round(b, 4))

        bps = sorted(all_bps)
        for i in range(len(bps)):
            lo = bps[i]
            hi = bps[i + 1] if i + 1 < len(bps) else float(self.dur_ms)
            mid = (lo + hi) / 2.0
            cnt = sum(1 for _, ivs, _ in norm if any(a - 1e-6 <= mid < b - 1e-6 for a, b in ivs))
            if cnt != 1:
                raise ValueError(
                    f"{group_id}: partition broken on [{lo}, {hi}) ms (active count={cnt}, want 1)"
                )

        out = []
        for inner, ivs, aria in norm:
            cls = self._uid("ex")
            kf = self._uid("k")

            def active(t):
                return 1 if any(a - 1e-6 <= t < b - 1e-6 for a, b in ivs) else 0

            steps = [(_pct(b, self.dur_ms), f"opacity:{active(b)}") for b in bps]
            steps.append(("100%", f"opacity:{active(0.0)}"))
            body = " ".join(f"{p} {{ {d} }}" for p, d in steps)
            self.kfs.append(f"@keyframes {kf} {{ {body} }}")
            dur_s = f"{self.dur_ms / 1000:g}s"
            self.rules.append(f".{cls} {{ animation: {kf} {dur_s} step-end infinite; }}")

            classes = f"oled-layer {cls}" if oled else cls
            out.append(
                f'<g class="{classes}" data-excl="{attr(group_id)}" aria-label="{attr(aria)}">'
                f"{inner}</g>"
            )
        return "\n".join(out)

    def css(self):
        return "\n".join(self.kfs + self.rules)


# ---------------------------------------------------------------------------
# Signal helpers
# ---------------------------------------------------------------------------
def flight_cls(sb, t0, t1, x0, y0, x1, y1, fade_ms=90.0, extra_decls=""):
    f = min(fade_ms, (t1 - t0) / 4.0)

    def pos(t):
        u = max(0.0, min(1.0, (t - t0) / (t1 - t0)))
        return x0 + (x1 - x0) * u, y0 + (y1 - y0) * u

    base_ts = [0.0, t0, t0 + f, t1 - f, t1, t1 + 60.0]
    ts = sorted({round(min(max(t, 0.0), float(sb.dur_ms)), 4) for t in base_ts})
    steps = []
    for t in ts:
        px, py = pos(min(t, t1))
        if t <= t0 or t >= t1:
            op = 0
        elif t < t0 + f:
            op = round((t - t0) / f, 3)
        elif t > t1 - f:
            op = round((t1 - t) / f, 3)
        else:
            op = 1
        decl = f"opacity:{_num(op)}; transform:translate({_num(round(px, 2))}px, {_num(round(py, 2))}px)"
        if extra_decls:
            decl += "; " + extra_decls
        steps.append((t, decl))
    # Start/end positions identical and invisible -> no wrap jump, no fly-back.
    steps[0] = (0.0, f"opacity:0; transform:translate({_num(round(x0, 2))}px, {_num(round(y0, 2))}px)" + (f"; {extra_decls}" if extra_decls else ""))
    steps[-1] = (float(sb.dur_ms), f"opacity:0; transform:translate({_num(round(x0, 2))}px, {_num(round(y0, 2))}px)" + (f"; {extra_decls}" if extra_decls else ""))
    return sb.motion(steps, timing="linear",
                     extra_css="transform-origin:0px 0px; transform-box:view-box;")


# ---------------------------------------------------------------------------
# Vector board silhouette (proportions of img/heltec.png: light PCB, USB-C left,
# PRG button = GPIO0, OLED module center-right, green block + LoRa antenna right)
# Local coordinate space u: 0..336, v: 0..170. OLED glass u=106..278, v=34..120.
# ---------------------------------------------------------------------------
BOARD_UW = 336.0
GLASS_U = (106.0, 34.0, 172.0, 86.0)  # 2:1 (128:64)
BTN_U = (44.0, 30.0, 36.0, 28.0)      # PRG tactile switch (BUTTON_PIN = GPIO0)


def board_geometry(x, y, w):
    s = w / BOARD_UW
    gx, gy, gw, gh = GLASS_U
    bx, by, bw, bh = BTN_U
    return {
        "s": s,
        "glass": (x + gx * s, y + gy * s, gw * s, gh * s),
        "btn_center": (x + (bx + bw / 2) * s, y + (by + bh / 2) * s),
        "btn_box": (x + (bx - 5) * s, y + (by - 5) * s, (bw + 10) * s, (bh + 10) * s),
        "antenna_tip": (x + 330 * s, y + 20 * s),
        "right": x + 336 * s,
        "center_y": y + 75 * s,
    }


def board_svg(x, y, w, oled_inner_svg, cap_cls=None, led_cls=None, holdbar_vis_cls=None,
              holdbar_scale_cls=None, aria="Пульт GO-GO на плате Heltec WiFi LoRa 32 V3"):
    s = w / BOARD_UW

    def r(u, v, uw, uh):
        return f'x="{x + u * s:.2f}" y="{y + v * s:.2f}" width="{uw * s:.2f}" height="{uh * s:.2f}"'

    def c(u, v, rad):
        return f'cx="{x + u * s:.2f}" cy="{y + v * s:.2f}" r="{rad * s:.2f}"'

    parts = [f'<g aria-label="{attr(aria)}">']
    # LoRa antenna (u.FL / SMA side on the right) and SMA nut
    parts.append(f'<line x1="{x + 313 * s:.2f}" y1="{y + 64 * s:.2f}" x2="{x + 331 * s:.2f}" y2="{y + 18 * s:.2f}" '
                 f'stroke="#232e3b" stroke-width="{9 * s:.2f}" stroke-linecap="round"/>')
    parts.append(f'<rect {r(306, 54, 10, 22)} rx="{2 * s:.2f}" fill="#d4af37" stroke="#9d7d1d" stroke-width="{1 * s:.2f}"/>')
    # Light PCB with rounded corners like img/heltec.png
    parts.append(f'<rect {r(32, 12, 276, 140)} rx="{10 * s:.2f}" fill="#d7dfe8" stroke="#97a7b7" stroke-width="{max(1.2, 1.6 * s):.2f}"/>')
    # Pin header holes along bottom row (below OLED module)
    for i in range(11):
        u = 112 + i * 16
        parts.append(f'<circle {c(u, 142, 3.2)} fill="#94a4b4"/>')
    for i in range(3):
        parts.append(f'<circle {c(40 + i * 14, 142, 3.0)} fill="#94a4b4"/>')
    # USB-C shell and port on the left
    parts.append(f'<rect {r(4, 62, 36, 34)} rx="{5 * s:.2f}" fill="#bcc7d2" stroke="#8796a5" stroke-width="{1.5 * s:.2f}"/>')
    parts.append(f'<rect {r(4, 69, 20, 20)} rx="{4 * s:.2f}" fill="#5b6875"/>')
    # RST button (small, muted) and PRG button (the single action button, GPIO0)
    parts.append(f'<rect {r(48, 106, 26, 20)} rx="{3 * s:.2f}" fill="#8b98a6"/>')
    parts.append(f'<rect {r(53, 110, 16, 12)} rx="{2 * s:.2f}" fill="#3d4854"/>')
    parts.append(f'<rect {r(*BTN_U)} rx="{4 * s:.2f}" fill="#8e9ba8" stroke="#6f7c89" stroke-width="{1.4 * s:.2f}"/>')
    cap = f'<rect {r(51, 35, 22, 18)} rx="{3 * s:.2f}" fill="#26313d"/>'
    parts.append(f'<g class="{cap_cls}">{cap}</g>' if cap_cls else cap)
    # Status LED (blinks on command in firmware: blinkLedOnce)
    parts.append(f'<circle {c(92, 122, 5)} fill="#2e3f38" stroke="#4b5d54" stroke-width="{1 * s:.2f}"/>')
    if led_cls:
        parts.append(f'<circle class="{led_cls}" {c(92, 122, 5.5)} fill="#ffd76a" opacity="0"/>')
    # Green terminal block on right side of PCB (visible in board photo)
    parts.append(f'<rect {r(289, 28, 19, 40)} rx="{3 * s:.2f}" fill="#159a80" stroke="#0e6f5c" stroke-width="{1.2 * s:.2f}"/>')
    # OLED module bezel + glass
    parts.append(f'<rect {r(96, 24, 192, 106)} rx="{7 * s:.2f}" fill="#1a222d" stroke="#5f6f80" stroke-width="{1.6 * s:.2f}"/>')
    gx, gy, gw, gh = board_geometry(x, y, w)["glass"]
    parts.append(f'<svg x="{gx:.2f}" y="{gy:.2f}" width="{gw:.2f}" height="{gh:.2f}" viewBox="0 0 128 64" overflow="hidden" aria-label="OLED 128×64">')
    parts.append('<rect x="0" y="0" width="128" height="64" fill="#020c12"/>')
    parts.append(oled_inner_svg)
    if holdbar_vis_cls and holdbar_scale_cls:
        parts.append(
            f'<g class="{holdbar_vis_cls}" opacity="0">'
            f'<rect class="{holdbar_scale_cls}" x="0" y="53" width="128" height="11" fill="{OLED}"/>'
            f'</g>'
        )
    parts.append('</svg>')
    parts.append('</g>')
    return "\n".join(parts)


def press_ring_svg(cls, btn_box, color="#58a6ff"):
    x, y, w, h = btn_box
    return (f'<rect class="{cls}" x="{x:.2f}" y="{y:.2f}" width="{w:.2f}" height="{h:.2f}" '
            f'rx="{h * 0.32:.2f}" fill="none" stroke="{color}" stroke-width="4" opacity="0"/>')


def press_ring_cls(sb, windows, cx, cy):
    """Expanding ring around button: fades in quickly, eases out, invisible at ends."""
    steps = [(0.0, "opacity:0; transform:scale(0.85)")]
    for a, b in sorted(windows):
        span = b - a
        steps.append((max(0.0, a - 20), f"opacity:0; transform:scale(0.85)"))
        steps.append((a + span * 0.18, f"opacity:0.95; transform:scale(1.0)"))
        steps.append((b, f"opacity:0; transform:scale(1.35)"))
    steps.append((float(sb.dur_ms), "opacity:0; transform:scale(0.85)"))
    clean = {}
    for t, d in steps:
        clean[min(max(float(t), 0.0), float(sb.dur_ms))] = d
    return sb.motion(sorted(clean.items()), timing="linear",
                     extra_css=f"transform-origin:{cx:.2f}px {cy:.2f}px; transform-box:view-box;")


# ---------------------------------------------------------------------------
# Vector laptop + simplified large QLab workspace
# ---------------------------------------------------------------------------
def laptop_frame(x, y, w, lid_h, pad=12, aria="Ноутбук с QLab"):
    sx, sy = x + pad, y + pad
    sw, sh = w - 2 * pad, lid_h - 2 * pad
    bx0, by0 = x - 12, y + lid_h
    start = (
        f'<g aria-label="{attr(aria)}">'
        f'<rect x="{x}" y="{y}" width="{w}" height="{lid_h}" rx="14" fill="#2d3746" stroke="#617188" stroke-width="2"/>'
        f'<rect x="{sx}" y="{sy}" width="{sw}" height="{sh}" rx="4" fill="#151a22"/>'
    )
    end = (
        f'<circle cx="{x + w / 2}" cy="{y + 6}" r="2.2" fill="#74849a"/>'
        f'<polygon points="{bx0:.1f},{by0:.1f} {x + w + 12:.1f},{by0:.1f} {x + w + 4:.1f},{by0 + 15:.1f} {x - 4:.1f},{by0 + 15:.1f}" fill="#aab7c7"/>'
        f'<rect x="{bx0 + 8:.1f}" y="{by0 + 12:.1f}" width="{w + 8:.1f}" height="4" rx="2" fill="#7c8a9d"/>'
        f'<rect x="{x + w / 2 - 26:.1f}" y="{by0:.1f}" width="52" height="4" rx="2" fill="#7a889a"/>'
        f'</g>'
    )
    return start, end, (sx, sy, sw, sh)


def qlab_simple(sx, sy, sw, sh, hl_classes=None, go_flash_cls=None, top_right_svg=None,
                bottom_svg=None, cues=None, show_go=None, row_font=19):
    """Large, uncluttered QLab-like workspace. Static cue texts stay above any
    animated highlight rect, so text contrast never depends on animation phase."""
    clip_id = f"qlclip_{int(round(sx))}_{int(round(sy))}"
    cues = cues or [("1", "Intro music"), ("2", "Thunder SFX"), ("3", "Rain loop")]
    compact = sw < 240 if show_go is None else not show_go

    s = [f'<g clip-path="url(#{clip_id})" aria-label="Окно QLab">']
    s.append(f'<defs><clipPath id="{clip_id}"><rect x="{sx}" y="{sy}" width="{sw}" height="{sh}" rx="4"/></clipPath></defs>')
    s.append(f'<rect x="{sx}" y="{sy}" width="{sw}" height="{sh}" fill="#1c2028"/>')

    if compact:
        th = 28
        bottom_h = 32
        s.append(f'<rect x="{sx}" y="{sy}" width="{sw}" height="{th}" fill="#353a44"/>')
        for i, col in enumerate(("#ff5f57", "#febc2e", "#28c840")):
            s.append(f'<circle cx="{sx + 12 + i * 12}" cy="{sy + th / 2}" r="3.6" fill="{col}"/>')
        s.append(f'<text x="{sx + 50}" y="{sy + 20}" font-size="16" font-weight="700" fill="#e8ecf2">QLab</text>')
        ry0 = sy + th + 8
        bottom_top = sy + sh - bottom_h - 2
    else:
        th = 30
        bh = 58 if sh >= 220 else 46
        bottom_h = 36
        s.append(f'<rect x="{sx}" y="{sy}" width="{sw}" height="{th}" fill="#353a44"/>')
        for i, col in enumerate(("#ff5f57", "#febc2e", "#28c840")):
            s.append(f'<circle cx="{sx + 16 + i * 15}" cy="{sy + th / 2}" r="4.5" fill="{col}"/>')
        s.append(f'<text x="{sx + 62}" y="{sy + 21}" font-size="17" font-weight="700" fill="#e8ecf2">QLab</text>')
        by = sy + th + 8
        gx = sx + 12
        gw = 68
        gh = bh
        s.append(f'<rect x="{gx}" y="{by}" width="{gw}" height="{gh}" rx="10" fill="#2e3440" stroke="#39d353" stroke-width="2.5"/>')
        if go_flash_cls:
            s.append(f'<rect class="{go_flash_cls}" x="{gx}" y="{by}" width="{gw}" height="{gh}" rx="10" fill="#2fbf5b" opacity="0"/>')
        s.append(f'<text x="{gx + gw / 2}" y="{by + gh * 0.5 + 11}" text-anchor="middle" '
                 f'font-size="32" font-weight="700" fill="#f2f7f4">GO</text>')
        tx = gx + gw + 12
        tw = (sx + sw - 12) - tx
        if top_right_svg is not None:
            s.append(top_right_svg(tx, by, tw, bh) if callable(top_right_svg) else top_right_svg)
        else:
            s.append(f'<rect x="{tx}" y="{by}" width="{tw}" height="{bh}" rx="8" fill="#282d37"/>')
        ry0 = by + bh + 10
        bottom_top = sy + sh - bottom_h - 4

    n = len(cues)
    gap = 4
    rh = (bottom_top - 6 - ry0 + gap) / n
    inner_rh = rh - gap
    row_font_eff = min(row_font, max(16, inner_rh * 0.44))
    row_x = sx + 12
    row_w = sw - 24
    num_x = row_x + (22 if not compact else 18)
    name_x = row_x + (50 if not compact else 38)
    for i, (num, name) in enumerate(cues):
        ry = ry0 + i * rh
        bg = "#151920" if i % 2 == 0 else "#12161d"
        s.append(f'<rect x="{row_x}" y="{ry:.1f}" width="{row_w}" height="{inner_rh:.1f}" rx="7" fill="{bg}"/>')
        if i == 0 and hl_classes:
            for key, spec in (("standby", ("#38301c", "#f2c53d", 2.0)),
                              ("play", ("#16452c", "#2fbf5b", 2.5)),
                              ("stop", ("#3d222b", "#e5484d", 2.5))):
                if hl_classes.get(key):
                    fill_c, str_c, sw_c = spec
                    cls = hl_classes[key]
                    s.append(f'<rect class="{cls}" x="{row_x}" y="{ry:.1f}" width="{row_w}" height="{inner_rh:.1f}" '
                             f'rx="7" fill="{fill_c}" stroke="{str_c}" stroke-width="{sw_c}" opacity="0"/>')
        ty = ry + inner_rh / 2 + row_font_eff * 0.35
        s.append(f'<text x="{num_x}" y="{ty:.1f}" text-anchor="middle" font-size="{_num(row_font_eff)}" '
                 f'font-weight="600" fill="#cdd8e6">{esc(num)}</text>')
        s.append(f'<text x="{name_x}" y="{ty:.1f}" font-size="{_num(row_font_eff)}" font-weight="600" fill="#eef3fa">{esc(name)}</text>')
        if i == 0 and hl_classes and hl_classes.get("play"):
            tri_x = row_x + row_w - (32 if compact else 26)
            tri_y = ry + inner_rh / 2 - 8
            s.append(f'<polygon class="{hl_classes["play"]}" data-play-tri="1" points="{tri_x},{tri_y:.1f} {tri_x + 15},{tri_y + 8:.1f} {tri_x},{tri_y + 16:.1f}" '
                     f'fill="#39d353" opacity="0"/>')

    strip_y = bottom_top
    strip_h = (sy + sh - 4) - strip_y
    s.append(f'<rect x="{row_x}" y="{strip_y:.1f}" width="{row_w}" height="{strip_h:.1f}" rx="7" fill="#11151c"/>')
    if bottom_svg is not None:
        s.append(bottom_svg(row_x, strip_y, row_w, strip_h) if callable(bottom_svg) else bottom_svg)
    s.append('</g>')
    return "\n".join(s)


# ---------------------------------------------------------------------------
# Step cards: static always-readable text above animated highlight rect
# ---------------------------------------------------------------------------
ACCENTS = {
    "blue": ("#58a6ff", "#1b2d48"),
    "cyan": ("#4cc3ff", "#153247"),
    "green": ("#2fbf5b", "#153a27"),
    "amber": ("#f0a24b", "#3a2b19"),
    "red": ("#e5484d", "#3c2028"),
}


def step_pills(sb, items, y=480, h=94, x0=24, total_w=912, gap=16):
    """items: list of (title, sub, active_windows, accent_key)."""
    n = len(items)
    pw = (total_w - gap * (n - 1)) / n
    out = ['<g aria-label="Шаги по порядку">']
    for i, (title, sub, wins, accent) in enumerate(items):
        px = x0 + i * (pw + gap)
        hl_cls = sb.opacity_windows(wins)
        stroke, fill = ACCENTS[accent]
        out.append(f'<rect x="{px:.2f}" y="{y}" width="{pw:.2f}" height="{h}" rx="16" fill="#172133" stroke="#2b3d59" stroke-width="2"/>')
        out.append(f'<rect class="{hl_cls}" x="{px:.2f}" y="{y}" width="{pw:.2f}" height="{h}" rx="16" '
                   f'fill="{fill}" stroke="{stroke}" stroke-width="3" opacity="0"/>')
        cx = px + pw / 2
        ty = y + (37 if sub else h / 2 + 7)
        out.append(f'<text x="{cx:.2f}" y="{ty}" text-anchor="middle" font-size="20" font-weight="700" fill="#f2f6fc">{esc(title)}</text>')
        if sub:
            out.append(f'<text x="{cx:.2f}" y="{y + 71}" text-anchor="middle" font-size="18" fill="#d4e0f0">{esc(sub)}</text>')
    out.append('</g>')
    return "\n".join(out)


def arrow_line(x0, y0, x1, y1, color="#4f76b3", width=3.5, dash=None, head=12):
    dx, dy = x1 - x0, y1 - y0
    length = (dx * dx + dy * dy) ** 0.5 or 1.0
    ux, uy = dx / length, dy / length
    px, py = -uy, ux
    bx, by = x1 - ux * head, y1 - uy * head
    p1 = (x1, y1)
    p2 = (bx + px * head * 0.58, by + py * head * 0.58)
    p3 = (bx - px * head * 0.58, by - py * head * 0.58)
    dash_attr = f' stroke-dasharray="{dash}"' if dash else ""
    end_x = x1 - ux * (head * 0.55)
    end_y = y1 - uy * (head * 0.55)
    return (
        f'<line x1="{x0:.1f}" y1="{y0:.1f}" x2="{end_x:.1f}" y2="{end_y:.1f}" stroke="{color}" '
        f'stroke-width="{width}" stroke-linecap="round"{dash_attr}/>'
        f'<polygon points="{p1[0]:.1f},{p1[1]:.1f} {p2[0]:.1f},{p2[1]:.1f} {p3[0]:.1f},{p3[1]:.1f}" fill="{color}"/>'
    )


def packet_svg(cls, color, style="dot", aria="Пакет сигнала", nonoverlap=None):
    if style == "burst3":
        body = (
            f'<circle cx="0" cy="0" r="19" fill="{color}" opacity="0.18"/>'
            f'<circle cx="-38" cy="0" r="5.5" fill="{color}" opacity="0.65"/>'
            f'<circle cx="-20" cy="0" r="7.5" fill="{color}" opacity="0.85"/>'
            f'<circle cx="0" cy="0" r="9.5" fill="{color}"/>'
        )
    else:
        body = f'<circle cx="0" cy="0" r="17" fill="{color}" opacity="0.2"/><circle cx="0" cy="0" r="10" fill="{color}"/>'
    dno = f' data-nonoverlap="{attr(nonoverlap)}"' if nonoverlap else ""
    return f'<g class="{cls}"{dno} aria-label="{attr(aria)}" opacity="0">{body}</g>'


def excl_texts(sb, group_id, entries, x, y, size=20, fill="#eef4fc", weight=700, anchor="middle", extra_attrs=""):
    """Mutually exclusive <text> captions; entries = (text, intervals[, fill_override])."""
    items = []
    for entry in entries:
        text, ivs = entry[0], entry[1]
        fill_c = entry[2] if len(entry) > 2 else fill
        inner = (f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" '
                 f'font-weight="{weight}" fill="{fill_c}" {extra_attrs}>{esc(text)}</text>')
        items.append((inner, ivs, text))
    return sb.exclusive(group_id, items, oled=False)


Q = {
    "win": "#2b2b2d", "title": "#3b3b3d", "titletxt": "#cfcfd2",
    "field": "#1c1c1e", "fieldtxt": "#e8e8ea", "muted": "#77777c",
    "hdr": "#39393b", "hdrtxt": "#d2d2d5",
    "row": "#181818", "rowalt": "#141414", "rowtxt": "#e4e4e6",
    "sel": "#f2c53d", "seltxt": "#141414",
    "gofill": "#98989d", "gostroke": "#39d353",
    "green": "#2fbf5b", "red": "#e5484d",
}

CUES = [
    ("1", "Intro music", "01:14.32"),
    ("2", "Thunder SFX", "00:16.43"),
    ("3", "Rain loop", "00:45.00"),
    ("4", "Lightning flash", "00:01.20"),
    ("5", "House to half", "00:05.00"),
    ("6", "Blackout", "00:03.00"),
]


def speaker_icon(x, y, cls):
    return (f'<g transform="translate({x},{y})" class="{cls}">'
            f'<path d="M0 4h4l5-4v14l-5-4H0z"/>'
            f'<path d="M11 3a5.5 5.5 0 0 1 0 8" fill="none" stroke="currentColor" stroke-width="1.6"/>'
            f'</g>')


def target_icon(x, y):
    return (f'<circle cx="{x}" cy="{y}" r="6" fill="none" stroke="currentColor" stroke-width="1.5"/>'
            f'<circle cx="{x}" cy="{y}" r="2.2" fill="currentColor"/>')


def qlab_window():
    """Legacy detailed QLab mockup kept for callers that still import it."""
    Wq = 780
    s = [f'<rect width="{Wq}" height="490" rx="10" fill="{Q["win"]}"/>']
    s.append(f'<path d="M0 10a10 10 0 0 1 10-10h{Wq-20}a10 10 0 0 1 10 10v16H0z" fill="{Q["title"]}"/>')
    s.append('<circle cx="18" cy="13" r="6" fill="#ff5f57"/><circle cx="38" cy="13" r="6" fill="#febc2e"/><circle cx="58" cy="13" r="6" fill="#28c840"/>')
    s.append(f'<text x="{Wq/2}" y="18" text-anchor="middle" fill="{Q["titletxt"]}" font-size="13" font-family="Helvetica, Arial, sans-serif">My Show.qlab5 &#8212; Cue Lists</text>')
    s.append(f'<rect x="14" y="38" width="92" height="74" rx="8" fill="{Q["gofill"]}" stroke="{Q["gostroke"]}" stroke-width="3"/>')
    s.append(f'<rect class="q-goflash" x="14" y="38" width="92" height="74" rx="8" fill="{Q["green"]}"/>')
    s.append(f'<rect class="q-panicflash" x="14" y="38" width="92" height="74" rx="8" fill="{Q["red"]}"/>')
    s.append('<text x="60" y="90" text-anchor="middle" fill="#fff" font-size="42" font-weight="600" font-family="Helvetica, Arial, sans-serif">GO</text>')
    s.append(f'<rect x="120" y="38" width="646" height="30" rx="6" fill="{Q["field"]}"/>')
    s.append(f'<text x="134" y="59" fill="{Q["fieldtxt"]}" font-size="16" font-family="Helvetica, Arial, sans-serif">1 &#183; Intro music</text>')
    s.append(f'<rect x="120" y="76" width="646" height="34" rx="6" fill="{Q["field"]}"/>')
    s.append(f'<text x="134" y="98" fill="{Q["muted"]}" font-size="15" font-family="Helvetica, Arial, sans-serif">Notes</text>')
    hy = 124
    s.append(f'<rect x="0" y="{hy}" width="{Wq}" height="22" fill="{Q["hdr"]}"/>')
    ry0, rh = hy + 22, 27
    for i, (num, name, dur) in enumerate(CUES):
        ry = ry0 + i * rh
        bg = Q["row"] if i % 2 == 0 else Q["rowalt"]
        s.append(f'<rect x="0" y="{ry}" width="{Wq}" height="{rh}" fill="{bg}"/>')
        s.append(f'<text x="64" y="{ry+19}" text-anchor="middle" font-size="14" fill="{Q["rowtxt"]}">{num}</text>'
                 f'<text x="110" y="{ry+19}" font-size="14" fill="{Q["rowtxt"]}">{name}</text>')
    table_end = ry0 + len(CUES) * rh
    s.append(f'<rect x="0" y="{table_end}" width="{Wq}" height="{460-table_end}" fill="#121212"/>')
    s.append(f'<rect x="0" y="460" width="{Wq}" height="30" fill="{Q["win"]}"/>')
    return "\n  ".join(s)
