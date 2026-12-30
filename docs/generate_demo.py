#!/usr/bin/env python3
"""GO-GO hero SVG (OSC / WiFi): clear, unhurried 14s story on a 960x600 canvas.

Shows the real v16.20 firmware screens and settings:
  - drawGoScreen(): top ru("OSC ОК"), filled GO box, soundkorb.ru (ui_screens.cpp:299-351, top at 309)
  - drawGoSent(): outline GO + "SENT OSC" on performGO (ui_screens.cpp:353-378, modes.cpp:316-333)
  - drawPanicSent(): "PANIC" + "SENT OSC" on 1.4s hold (ui_screens.cpp:380-405, config.h:166, modes.cpp:337-363)
  - drawHoldProgress(): bottom bar while button is held (ui_screens.cpp:349, 661-667)
  - OSC defaults: address "/go", panic "/panic", port 53000 (settings.cpp:23-25).

Every OLED layer is a mutually exclusive CSS step-end partition of [0, D) at
identical boundary percentages, so there is never a moment where all layers are
transparent and never two screens exposed together — including 100% -> 0% wrap.

Usage: python3 docs/generate_demo.py  (writes only img/gogo-demo.svg)
"""

import os
from demo_lib import (
    REPO, CARD_BG, SANS_FONT, StyleBuilder, screen_go, screen_go_sent, screen_panic_sent,
    board_geometry, board_svg, press_ring_svg, press_ring_cls, flight_cls, packet_svg,
    laptop_frame, qlab_simple, step_pills, arrow_line, excl_texts, esc, attr,
)

DUR_MS = 14000


def build_hero():
    sb = StyleBuilder(DUR_MS)

    # Shared boundary sets (all partition [0, 14000) cleanly).
    iv_go = [(0, 2700), (5600, 9000), (12000, DUR_MS)]
    iv_gosent = [(2700, 5600)]
    iv_panicsent = [(9000, 12000)]

    oled_svg = sb.exclusive(
        "hero-oled",
        [
            (f'<path d="{screen_go("OSC ОК", "wifi", True)}" fill="#e6f3ff"/>', iv_go,
             "Рабочий экран OLED: OSC ОК и кнопка GO"),
            (f'<path d="{screen_go_sent("SENT OSC", "wifi", True)}" fill="#e6f3ff"/>', iv_gosent,
             "Подтверждение GO на OLED: SENT OSC"),
            (f'<path d="{screen_panic_sent("SENT OSC", "wifi", True)}" fill="#e6f3ff"/>', iv_panicsent,
             "Экран PANIC на OLED: PANIC и SENT OSC"),
        ],
        oled=True,
    )

    # Real 1.4s hold (config.h PANIC_HOLD_MS = 1400) at 7.6s -> 9.0s.
    hold_vis_cls = sb.opacity_windows([(7600, 9000)])
    hold_scale_cls = sb.motion(
        [(0, "transform:scaleX(0)"), (7600, "transform:scaleX(0)"),
         (9000, "transform:scaleX(1)"), (DUR_MS, "transform:scaleX(0)")],
        timing="linear", extra_css="transform-origin:0px 0px; transform-box:view-box;",
    )

    # Button cap motion: GO click at 2.7s, PANIC hold 7.6s -> release 9.3s (fires while held).
    cap_cls = sb.motion(
        [
            (0, "transform:translateY(0px)"),
            (2600, "transform:translateY(0px)"),
            (2700, "transform:translateY(5px)"),
            (2900, "transform:translateY(5px)"),
            (3020, "transform:translateY(0px)"),
            (7600, "transform:translateY(0px)"),
            (7720, "transform:translateY(5px)"),
            (9200, "transform:translateY(5px)"),
            (9340, "transform:translateY(0px)"),
            (DUR_MS, "transform:translateY(0px)"),
        ],
        timing="linear", extra_css="transform-box:view-box;",
    )

    geo = board_geometry(32, 140, 280)
    bx, by = geo["btn_center"]
    ring_go_cls = press_ring_cls(sb, [(2620, 3120)], bx, by)
    ring_panic_cls = press_ring_cls(sb, [(7600, 9200)], bx, by)
    led_cls = sb.opacity_windows([(2700, 2920), (9000, 9220)])

    board = board_svg(
        32, 140, 280, oled_svg, cap_cls=cap_cls, led_cls=led_cls,
        holdbar_vis_cls=hold_vis_cls, holdbar_scale_cls=hold_scale_cls,
    )

    # Packet flights along the WiFi/OSC lane at y=236 (from board to laptop lid at x=520).
    pkt_go_cls = flight_cls(sb, 2850, 3850, 332, 236, 508, 236, fade_ms=100)
    pkt_panic_cls = flight_cls(sb, 9100, 9900, 332, 236, 508, 236, fade_ms=100)
    pkts = (
        packet_svg(pkt_go_cls, "#2fbf5b", aria="OSC-пакет /go летит в ноутбук", nonoverlap="hero-air")
        + packet_svg(pkt_panic_cls, "#f05a5a", aria="OSC-пакет /panic летит в ноутбук", nonoverlap="hero-air")
    )

    # Lane address badge: exact firmware defaults (settings.cpp:23-25).
    addr_badge = excl_texts(
        sb, "hero-osc-addr",
        [
            ("OSC :53000", [(0, 2700), (5600, 9000), (12000, DUR_MS)], "#cbd9ee"),
            ("/go", [(2700, 5600)], "#7ee2a0"),
            ("/panic", [(9000, 12000)], "#ff9d8f"),
        ],
        x=418, y=298, size=21, weight=700,
    )

    # QLab window state (same hl class on rect + triangle moves them together).
    hl_standby_cls = sb.opacity_windows([(0, 3850), (12000, DUR_MS)])
    hl_play_cls = sb.opacity_windows([(3850, 9900)])
    hl_stop_cls = sb.opacity_windows([(9900, 12000)])
    go_flash_cls = sb.opacity_windows([(2700, 2960)])

    def hero_top_right(tx, by_, tw, bh):
        pad_txt = 38
        rows = [
            ("Готов к запуску", [(0, 3850), (12000, DUR_MS)], "#9fb0c8", "#e8eef7"),
            ("Звук играет", [(3850, 9900)], "#2fbf5b", "#7ee2a0"),
            ("Звук остановлен", [(9900, 12000)], "#e5484d", "#ff9d8f"),
        ]
        items = []
        for label, ivs, dot_c, txt_c in rows:
            inner = (
                f'<rect x="{tx}" y="{by_}" width="{tw}" height="{bh}" rx="8" fill="#262d38"/>'
                f'<circle cx="{tx + 20}" cy="{by_ + bh / 2}" r="6" fill="{dot_c}"/>'
                f'<text x="{tx + pad_txt}" y="{by_ + bh / 2 + 7}" font-size="21" font-weight="700" fill="{txt_c}">{esc(label)}</text>'
            )
            items.append((inner, ivs, label))
        return sb.exclusive("hero-qlab-state", items)

    def hero_bottom_status(bx0, by0, bw0, bh0):
        return (f'<text x="{bx0 + bw0 / 2}" y="{by0 + 22}" text-anchor="middle" font-size="18" '
                f'fill="#b4c2d8">OSC через WiFi · порт 53000</text>')

    l_start, l_end, (sx, sy, sw, sh) = laptop_frame(520, 100, 416, 322, pad=14, aria="Ноутбук с окном QLab")
    qlab = qlab_simple(
        sx, sy, sw, sh,
        hl_classes={"standby": hl_standby_cls, "play": hl_play_cls, "stop": hl_stop_cls},
        go_flash_cls=go_flash_cls, top_right_svg=hero_top_right, bottom_svg=hero_bottom_status,
        row_font=19,
    )
    laptop = l_start + qlab + l_end

    # Mirrored readable OLED status under the board (same partition as hero-oled).
    oled_mirror = excl_texts(
        sb, "hero-oled-mirror",
        [
            ("Экран: OSC ОК", iv_go, "#d8f3ff"),
            ("Экран: SENT OSC", iv_gosent, "#7ee2a0"),
            ("Экран: PANIC · SENT OSC", iv_panicsent, "#ff9d8f"),
        ],
        x=172, y=415, size=19, weight=700,
    )

    # Caption strip above step pills: adjacent intervals, seamless across wrap.
    captions = excl_texts(
        sb, "hero-caption",
        [
            ("1 клик = GO · удержать 1.4 с = PANIC · 3 клика = меню",
             [(0, 2700), (12000, DUR_MS)], "#dce8f8"),
            ("1. Пульт отправил OSC /go на порт 53000", [(2700, 5600)], "#7ee2a0"),
            ("Теперь PANIC: нужно удержать кнопку, а не кликнуть", [(5600, 7600)], "#dce8f8"),
            ("Держим кнопку 1.4 с — снизу OLED бежит полоса", [(7600, 9000)], "#ffd08a"),
            ("PANIC отправлен: /panic останавливает звук в QLab", [(9000, 12000)], "#ff9d8f"),
        ],
        x=480, y=469, size=20, weight=700,
    )

    pills = step_pills(
        sb,
        [
            ("1. Нажал GO", "GO — 1 клик", [(2700, 5600)], "blue"),
            ("2. Команда по WiFi", "OSC /go · UDP 53000", [(2850, 5600)], "cyan"),
            ("3. QLab запускает звук", "кью играет до PANIC", [(3850, 9000)], "green"),
        ],
        y=486, h=90,
    )

    svg = f'''<svg xmlns="http://www.w3.org/2000/svg" width="960" height="600" viewBox="0 0 960 600" role="img" aria-labelledby="hero-svg-title hero-svg-desc" font-family="{SANS_FONT}">
<title id="hero-svg-title">GO-GO в режиме OSC / WiFi: один клик — GO, удержание 1.4 с — PANIC</title>
<desc id="hero-svg-desc">Пульт Heltec GO-GO отправляет OSC-команды /go и /panic на UDP-порт 53000 в QLab на ноутбуке. Экран OLED соответствует прошивке v16.20. Анимация зациклена без чёрных кадров.</desc>
<style>
{sb.css()}
</style>
<rect width="960" height="600" rx="24" fill="{CARD_BG}"/>
<text x="28" y="46" font-size="28" font-weight="700" fill="#eef4fc">GO-GO · режим OSC / WiFi</text>
<text x="28" y="76" font-size="18" fill="#a9b9d0">Пульт и компьютер в одной WiFi-сети: клик шлёт OSC-команду в QLab</text>

<rect x="20" y="96" width="304" height="344" rx="18" fill="#152033" stroke="#253650" stroke-width="2"/>
<text x="172" y="126" text-anchor="middle" font-size="21" font-weight="700" fill="#eef4fc">Пульт GO-GO</text>
{board}
{press_ring_svg(ring_go_cls, geo["btn_box"], "#58a6ff")}
{press_ring_svg(ring_panic_cls, geo["btn_box"], "#f06a5e")}
<text x="172" y="304" text-anchor="middle" font-size="20" font-weight="700" fill="#7ee2a0">GO — 1 клик</text>
<text x="172" y="332" text-anchor="middle" font-size="19" font-weight="600" fill="#ffb0a3">PANIC — удержать 1.4 с</text>
<text x="172" y="358" text-anchor="middle" font-size="18" fill="#a9b9d0">Меню — 3 быстрых клика</text>
<rect x="32" y="388" width="280" height="38" rx="10" fill="#0b121c" stroke="#263650" stroke-width="1.5"/>
{oled_mirror}

<text x="418" y="166" text-anchor="middle" font-size="22" font-weight="700" fill="#bcd2f5">WiFi · OSC</text>
<text x="418" y="192" text-anchor="middle" font-size="18" fill="#8fa3c0">прямо по сети</text>
{arrow_line(326, 236, 518, 236, color="#4f76b3", width=3.5, head=13)}
{pkts}
<rect x="334" y="268" width="168" height="44" rx="11" fill="#0d1624" stroke="#2b4166" stroke-width="1.5"/>
{addr_badge}
<text x="418" y="342" text-anchor="middle" font-size="18" fill="#9fb0c8">UDP порт 53000</text>

{laptop}

<rect x="24" y="446" width="912" height="32" rx="9" fill="#0d1522"/>
{captions}
{pills}
</svg>
'''
    return svg


def main():
    svg = build_hero()
    out = os.path.join(REPO, "img", "gogo-demo.svg")
    with open(out, "w", encoding="utf-8") as f:
        f.write(svg)
    print(f"wrote {out}: {len(svg.encode('utf-8')) / 1024:.1f} KB")


if __name__ == "__main__":
    main()
