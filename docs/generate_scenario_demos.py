#!/usr/bin/env python3
"""GO-GO scenario SVGs: BLE HID, LoRa TX path and LoRa RX gateway focus.

All three share the 960x600 dark-card style of the hero (#101826) and use pure
vector art + pixel-exact v16.20 firmware OLED framebuffers (ui_screens.cpp).
Only CSS @keyframes; no raster base64, no external fonts, no SMIL/<script>.

Screens & facts verified in firmware v16.20:
  - BLE keys: GO -> Space (0x2C), PANIC -> Esc (0x29) (settings.cpp:73-74, ble_hid.cpp:28-31)
  - BLE OLED top: ru("BLE ЖДЕМ") / ru("BLE ОК") (ui_screens.cpp:311, exact literal ЖДЕМ)
  - BLE sent: "SENT BLE" (ui_screens.cpp:372, 399); PANIC_HOLD_MS = 1400 (config.h:166)
  - LoRa TX OLED top: "TX ОК" (ui_screens.cpp:313); performGO on TX: sendCommand(PKT_GO),
    ackOk = transmit result (fire-and-forget, no ACK wait: modes.cpp:322-326, 333)
  - LoRa command copies: 3 copies with the SAME counter, delay 8ms (radio.cpp:211-223)
  - RX packet checks: CRC16, version==1, targetId broadcast/deviceId, counter newer
    than last from this sender (radio.cpp:279-282, acceptNewPacket radio.cpp:225-244)
  - Gateway action on PKT_GO: emitGatewayAction -> sendOSC(config.osc_address) when
    OUT_OSC and WiFi connected, or sendKeyPress(goKeyCode) when OUT_BLE and BLE connected
    (radio.cpp:246-266, 296-301); gateway OLED drawGoSent line = "RX OUT" (ui_screens.cpp:374)
  - Gateway output mode: OUT_BLE / OUT_OSC (config.h:104-105), default OUT_BLE (settings.cpp:72),
    labels "BLE HID" / "OSC WiFi" and menu "RX OUTPUT" (ui_screens.cpp:89-90, 253)
  - OSC defaults: /go, /panic, port 53000 (settings.cpp:23-25, sendOSC osc_wifi.cpp:188-191)
  - LoRa frequency plan: EU868 default region 0, RU864 selectable; on RX card label is
    neutral "LoRa" without a made-up fixed channel.

Usage: python3 docs/generate_scenario_demos.py
Writes ONLY img/scenario-ble.svg, img/scenario-lora.svg, img/scenario-lora-rx.svg.
"""

import os
from demo_lib import (
    REPO, OLED, CARD_BG, SANS_FONT, StyleBuilder, screen_go, screen_go_sent, screen_panic_sent,
    board_geometry, board_svg, press_ring_svg, press_ring_cls, flight_cls, packet_svg,
    laptop_frame, qlab_simple, step_pills, arrow_line, excl_texts, esc, attr,
)

DUR_MS = 14000


def _holdbar(sb, t0, t1):
    vis_cls = sb.opacity_windows([(t0, t1)])
    scale_cls = sb.motion(
        [(0, "transform:scaleX(0)"), (t0, "transform:scaleX(0)"),
         (t1, "transform:scaleX(1)"), (sb.dur_ms, "transform:scaleX(0)")],
        timing="linear", extra_css="transform-origin:0px 0px; transform-box:view-box;",
    )
    return vis_cls, scale_cls


def _cap_press(sb, events):
    """events: list of (down_start, down_full, up_start, up_full) in ms."""
    pts = {0.0: "transform:translateY(0px)", float(sb.dur_ms): "transform:translateY(0px)"}
    for a0, a1, b0, b1 in events:
        pts[float(a0)] = "transform:translateY(0px)"
        pts[float(a1)] = "transform:translateY(5px)"
        pts[float(b0)] = "transform:translateY(5px)"
        pts[float(b1)] = "transform:translateY(0px)"
    return sb.motion(sorted(pts.items()), timing="linear", extra_css="transform-box:view-box;")


def _wrap_svg(sb, title_id, desc_id, title, desc, body):
    return f'''<svg xmlns="http://www.w3.org/2000/svg" width="960" height="600" viewBox="0 0 960 600" role="img" aria-labelledby="{title_id} {desc_id}" font-family="{SANS_FONT}">
<title id="{title_id}">{esc(title)}</title>
<desc id="{desc_id}">{esc(desc)}</desc>
<style>
{sb.css()}
</style>
{body}
</svg>
'''


# ============================================================================
# 1. BLE HID keyboard scenario
# ============================================================================
def build_ble():
    sb = StyleBuilder(DUR_MS)

    iv_wait = [(0, 2800)]
    iv_ok = [(2800, 5000), (7400, 9600), (12600, DUR_MS)]
    iv_go = [(5000, 7400)]
    iv_panic = [(9600, 12600)]

    oled_svg = sb.exclusive(
        "ble-oled",
        [
            (f'<path d="{screen_go("BLE ЖДЕМ", "ble", False)}" fill="{OLED}"/>', iv_wait,
             "Экран ожидания Bluetooth: BLE ЖДЕМ"),
            (f'<path d="{screen_go("BLE ОК", "ble", True)}" fill="{OLED}"/>', iv_ok,
             "Bluetooth подключён: BLE ОК"),
            (f'<path d="{screen_go_sent("SENT BLE", "ble", True)}" fill="{OLED}"/>', iv_go,
             "Отправлена клавиша по BLE: GO и SENT BLE"),
            (f'<path d="{screen_panic_sent("SENT BLE", "ble", True)}" fill="{OLED}"/>', iv_panic,
             "Отправлен PANIC по BLE: PANIC и SENT BLE"),
        ],
        oled=True,
    )

    hold_vis_cls, hold_scale_cls = _holdbar(sb, 8200, 9600)
    cap_cls = _cap_press(sb, [
        (4940, 5020, 5120, 5240),   # GO click at 5.0s
        (8200, 8320, 9720, 9840),   # PANIC hold 8.2..9.6s, release after firing
    ])
    geo = board_geometry(32, 142, 272)
    bx, by = geo["btn_center"]
    ring_go_cls = press_ring_cls(sb, [(4940, 5400)], bx, by)
    ring_panic_cls = press_ring_cls(sb, [(8200, 9600)], bx, by)
    led_cls = sb.opacity_windows([(5000, 5220), (9600, 9820)])

    board = board_svg(
        32, 142, 272, oled_svg, cap_cls=cap_cls, led_cls=led_cls,
        holdbar_vis_cls=hold_vis_cls, holdbar_scale_cls=hold_scale_cls,
        aria="Пульт GO-GO в режиме Bluetooth-клавиатуры",
    )

    oled_mirror = excl_texts(
        sb, "ble-oled-mirror",
        [
            ("Экран: BLE ЖДЕМ", iv_wait, "#cbd9ee"),
            ("Экран: BLE ОК", iv_ok, "#7ee2a0"),
            ("Экран: SENT BLE", iv_go, "#7ee2a0"),
            ("Экран: PANIC · SENT BLE", iv_panic, "#ff9d8f"),
        ],
        x=168, y=397, size=18, weight=700,
    )

    # Bluetooth lane between board card (ends x=316) and laptop (starts x=508).
    ble_air_cls = flight_cls(sb, 5050, 5850, 330, 242, 494, 242, fade_ms=90)
    esc_air_cls = flight_cls(sb, 9650, 10450, 330, 242, 494, 242, fade_ms=90)
    pkts = (
        packet_svg(ble_air_cls, "#2fbf5b", aria="Клавиша SPACE летит по Bluetooth", nonoverlap="ble-air")
        + packet_svg(esc_air_cls, "#f05a5a", aria="Клавиша ESC летит по Bluetooth", nonoverlap="ble-air")
    )

    conn_pill = excl_texts(
        sb, "ble-conn-pill",
        [
            ("Подключение…", [(0, 2800)], "#cbd9ee"),
            ("Подключено", [(2800, DUR_MS)], "#7ee2a0"),
        ],
        x=408, y=318, size=19, weight=700,
    )

    # Laptop with one large keycap.
    l_start, l_end, (sx, sy, sw, sh) = laptop_frame(508, 98, 428, 326, pad=14, aria="Ноутбук, принимающий клавиши Bluetooth")
    cx = sx + sw / 2  # 722
    title_y = sy + 22
    readout_y = sy + 78
    win = [l_start]
    win.append(f'<rect x="{sx}" y="{sy}" width="{sw}" height="{sh}" rx="4" fill="#1c2028"/>')
    win.append(f'<rect x="{sx}" y="{sy}" width="{sw}" height="32" fill="#353a44"/>')
    for i, col in enumerate(("#ff5f57", "#febc2e", "#28c840")):
        win.append(f'<circle cx="{sx + 16 + i * 15}" cy="{sy + 16}" r="4.5" fill="{col}"/>')
    win.append(f'<text x="{sx + 62}" y="{title_y}" font-size="18" font-weight="700" fill="#e8ecf2">Bluetooth HID · клавиатура</text>')

    win.append(f'<rect x="{sx + 24}" y="{sy + 44}" width="{sw - 48}" height="50" rx="10" fill="#0f141d" stroke="#2b3b55" stroke-width="1.5"/>')
    win.append(excl_texts(
        sb, "ble-readout",
        [
            ("Ждём подключения…", [(0, 2800)], "#cbd9ee"),
            ("Клавиатура подключена", [(2800, 5850), (7400, 10450), (12600, DUR_MS)], "#e8f5ee"),
            ("Получена: SPACE", [(5850, 7400)], "#7ee2a0"),
            ("Получена: ESC", [(10450, 12600)], "#ff9d8f"),
        ],
        x=cx, y=readout_y, size=21, weight=700,
    ))

    # Recessed key well + soft borders around ONE keycap.
    well_x, well_y, well_w, well_h = cx - 142, sy + 108, 284, 128
    win.append(f'<rect x="{well_x}" y="{well_y}" width="{well_w}" height="{well_h}" rx="18" fill="#0d1118" stroke="#263246" stroke-width="2"/>')

    key_b_go = sb.motion(
        [(0, "opacity:0"), (5850, "opacity:0"), (6020, "opacity:1"), (6540, "opacity:1"),
         (6740, "opacity:0"), (DUR_MS, "opacity:0")], timing="linear",
    )
    key_b_p = sb.motion(
        [(0, "opacity:0"), (10450, "opacity:0"), (10620, "opacity:1"), (11140, "opacity:1"),
         (11340, "opacity:0"), (DUR_MS, "opacity:0")], timing="linear",
    )

    keymove_cls = sb.motion(
        sorted((t, f"transform:translateY({v}px)") for t, v in [
            (0, 0), (DUR_MS, 0), (5820, 0), (5920, 5), (6420, 5), (6540, 0),
            (10420, 0), (10520, 5), (11120, 5), (11240, 0),
        ]),
        timing="linear", extra_css="transform-box:view-box;",
    )

    top_x, top_y, top_w, top_h = cx - 128, sy + 116, 256, 104
    lbl_y = top_y + 67  # baseline centered in 104px keycap for 38px bold text
    lbl_space = sb.exclusive(
        "keycap-label",
        [
            (f'<text x="{cx}" y="{lbl_y}" text-anchor="middle" font-size="38" font-weight="700" fill="#101826">SPACE</text>',
             [(0, 10450), (12600, DUR_MS)], "Клавиша SPACE на клавиатуре"),
            (f'<text x="{cx}" y="{lbl_y}" text-anchor="middle" font-size="38" font-weight="700" fill="#101826">ESC</text>',
             [(10450, 12600)], "Клавиша ESC на клавиатуре"),
        ],
    )

    win.append(
        f'<g class="{keymove_cls}" aria-label="Одна большая клавиша на экране">'
        f'<rect x="{top_x}" y="{top_y + 8}" width="{top_w}" height="{top_h}" rx="14" fill="#b4bfcd"/>'
        f'<rect x="{top_x}" y="{top_y}" width="{top_w}" height="{top_h}" rx="14" fill="#f4f6fa" stroke="#cfd6e0" stroke-width="2"/>'
        f'<rect class="{key_b_go}" x="{top_x - 2}" y="{top_y - 2}" width="{top_w + 4}" height="{top_h + 4}" rx="15" fill="none" stroke="#2fbf5b" stroke-width="5" opacity="0"/>'
        f'<rect class="{key_b_p}" x="{top_x - 2}" y="{top_y - 2}" width="{top_w + 4}" height="{top_h + 4}" rx="15" fill="none" stroke="#e5484d" stroke-width="5" opacity="0"/>'
        f'{lbl_space}'
        f'</g>'
    )

    # Two always-readable mapping chips below keycap, highlight rect behind text.
    go_chip_hl = sb.opacity_windows([(5850, 7400)])
    p_chip_hl = sb.opacity_windows([(9600, 12600)])
    ch_y = sy + 254
    win.append(f'<rect x="{sx + 24}" y="{ch_y}" width="168" height="38" rx="10" fill="#141b26" stroke="#2b3b55" stroke-width="1.5"/>')
    win.append(f'<rect class="{go_chip_hl}" x="{sx + 24}" y="{ch_y}" width="168" height="38" rx="10" fill="#153a27" stroke="#2fbf5b" stroke-width="2.5" opacity="0"/>')
    win.append(f'<text x="{sx + 108}" y="{ch_y + 26}" text-anchor="middle" font-size="19" font-weight="700" fill="#eef3fa">GO = SPACE</text>')
    win.append(f'<rect x="{sx + 208}" y="{ch_y}" width="168" height="38" rx="10" fill="#141b26" stroke="#2b3b55" stroke-width="1.5"/>')
    win.append(f'<rect class="{p_chip_hl}" x="{sx + 208}" y="{ch_y}" width="168" height="38" rx="10" fill="#3c2028" stroke="#e5484d" stroke-width="2.5" opacity="0"/>')
    win.append(f'<text x="{sx + 292}" y="{ch_y + 26}" text-anchor="middle" font-size="19" font-weight="700" fill="#eef3fa">PANIC = ESC</text>')

    win.append(l_end)
    laptop = "\n".join(win)

    captions = excl_texts(
        sb, "ble-caption",
        [
            ("Сопряжение: пульт подключается к компьютеру как Bluetooth-клавиатура", [(0, 2800)], "#cbd9ee"),
            ("Подключено: окно QLab (или другой программы) должно быть в фокусе", [(2800, 5000), (7400, 8200), (12600, DUR_MS)], "#dce8f8"),
            ("Один клик → пульт отправляет клавишу SPACE на компьютер", [(5000, 7400)], "#7ee2a0"),
            ("Держим кнопку 1.4 с — на OLED бежит полоса PANIC", [(8200, 9600)], "#ffd08a"),
            ("Удержание завершено → пульт отправляет клавишу ESC", [(9600, 12600)], "#ff9d8f"),
        ],
        x=480, y=469, size=20, weight=700,
    )

    pills = step_pills(
        sb,
        [
            ("1. Подключение BLE", "пульт как клавиатура", [(0, 5000)], "blue"),
            ("2. GO = SPACE", "1 клик на пульте", [(5000, 8200)], "green"),
            ("3. PANIC = ESC", "удержать 1.4 с", [(8200, 12600)], "red"),
        ],
        y=486, h=90,
    )

    body = f'''
<rect width="960" height="600" rx="24" fill="{CARD_BG}"/>
<text x="28" y="46" font-size="28" font-weight="700" fill="#eef4fc">GO-GO · Bluetooth-клавиатура (BLE HID)</text>
<text x="28" y="76" font-size="18" fill="#a9b9d0">Пульт подключается к компьютеру как клавиатура: GO — Space, PANIC — Esc</text>

<rect x="20" y="96" width="296" height="344" rx="18" fill="#152033" stroke="#253650" stroke-width="2"/>
<text x="168" y="126" text-anchor="middle" font-size="21" font-weight="700" fill="#eef4fc">Пульт GO-GO</text>
{board}
{press_ring_svg(ring_go_cls, geo["btn_box"], "#58a6ff")}
{press_ring_svg(ring_panic_cls, geo["btn_box"], "#f06a5e")}
<text x="168" y="300" text-anchor="middle" font-size="20" font-weight="700" fill="#7ee2a0">GO — 1 клик → SPACE</text>
<text x="168" y="329" text-anchor="middle" font-size="19" font-weight="700" fill="#ff9d8f">PANIC — 1.4 с → ESC</text>
<text x="168" y="354" text-anchor="middle" font-size="17" fill="#a9b9d0">по умолчанию: Space / Esc</text>
<rect x="34" y="368" width="268" height="44" rx="10" fill="#0b121c" stroke="#263650" stroke-width="1.5"/>
{oled_mirror}

<g transform="translate(408, 128)" aria-label="Значок Bluetooth">
  <path d="M0 -28 V28 M0 -28 L21 -14 L-21 14 M-21 -14 L21 14 L0 28" fill="none" stroke="#58a6ff" stroke-width="5" stroke-linecap="round" stroke-linejoin="round"/>
</g>
<text x="408" y="180" text-anchor="middle" font-size="22" font-weight="700" fill="#8ec5ff">Bluetooth</text>
<text x="408" y="206" text-anchor="middle" font-size="18" fill="#a9b9d0">клавиатура</text>
{arrow_line(322, 242, 500, 242, color="#4f76b3", width=3.5, head=12)}
{pkts}
<rect x="324" y="286" width="168" height="46" rx="12" fill="#0d1624" stroke="#2b4166" stroke-width="1.5"/>
{conn_pill}

{laptop}

<rect x="24" y="446" width="912" height="32" rx="9" fill="#0d1522"/>
{captions}
{pills}
'''
    return _wrap_svg(
        sb, "ble-svg-title", "ble-svg-desc",
        "GO-GO как Bluetooth-клавиатура: GO = Space, PANIC = Esc",
        "Пульт подключается по Bluetooth как клавиатура. Один клик передаёт клавишу Space, удержание 1.4 с — клавишу Esc. Подписи клавиш всегда контрастные.",
        body,
    )


# ============================================================================
# 2. LoRa TX path: remote -> LoRa -> gateway -> OSC -> QLab (GO journey)
# ============================================================================
def build_lora():
    sb = StyleBuilder(13000)
    dur = 13000

    iv_tx_ready = [(0, 3000), (5800, dur)]
    iv_tx_sent = [(3000, 5800)]
    tx_oled = sb.exclusive(
        "ltx-remote-oled",
        [
            (f'<path d="{screen_go("TX ОК", "lora-tx", True)}" fill="{OLED}"/>', iv_tx_ready,
             "Рабочий экран LoRa TX: TX ОК"),
            (f'<path d="{screen_go_sent("SENT LORA", "lora-tx", True)}" fill="{OLED}"/>', iv_tx_sent,
             "Подтверждение передачи LoRa: SENT LORA"),
        ],
        oled=True,
    )

    iv_gw_ready = [(0, 4600), (8600, dur)]
    iv_gw_sent = [(4600, 8600)]
    gw_oled = sb.exclusive(
        "ltx-gateway-oled",
        [
            (f'<path d="{screen_go("OSC ОК", "lora-rx", True)}" fill="{OLED}"/>', iv_gw_ready,
             "Гейтвей в режиме LoRa RX с выходом OSC: OSC ОК"),
            (f'<path d="{screen_go_sent("RX OUT", "lora-rx", True)}" fill="{OLED}"/>', iv_gw_sent,
             "Гейтвей принял команду и отдал её: RX OUT с контурным GO"),
        ],
        oled=True,
    )

    tx_cap_cls = _cap_press(sb, [(2760, 2860, 3020, 3140)])
    tx_geo = board_geometry(22, 140, 204)
    tx_bx, tx_by = tx_geo["btn_center"]
    tx_ring_cls = press_ring_cls(sb, [(2740, 3260)], tx_bx, tx_by)
    tx_led_cls = sb.opacity_windows([(3000, 3220)])
    tx_board = board_svg(22, 140, 204, tx_oled, cap_cls=tx_cap_cls, led_cls=tx_led_cls,
                         aria="Пульт LoRa TX (передатчик)")

    gw_board = board_svg(408, 140, 200, gw_oled, aria="Гейтвей LoRa RX у ноутбука")

    # Signal packets on the two hops.
    lora_fly_cls = flight_cls(sb, 3150, 4600, 250, 232, 388, 232, fade_ms=110)
    lora_pkt = packet_svg(lora_fly_cls, "#58a6ff", style="burst3",
                          aria="Пакет LoRa (3 копии с одним номером) летит к гейтвею")
    osc_fly_cls = flight_cls(sb, 4750, 5750, 626, 232, 714, 232, fade_ms=90)
    osc_pkt = packet_svg(osc_fly_cls, "#2fbf5b", aria="Пакет OSC /go летит от гейтвея в ноутбук")

    tx_mirror = excl_texts(
        sb, "ltx-tx-mirror",
        [
            ("OLED: TX ОК", iv_tx_ready, "#d8f3ff"),
            ("OLED: SENT LORA", iv_tx_sent, "#7ee2a0"),
        ],
        x=124, y=340, size=19, weight=700,
    )
    gw_mirror = excl_texts(
        sb, "ltx-gw-mirror",
        [
            ("OLED: OSC ОК", iv_gw_ready, "#d8f3ff"),
            ("OLED: RX OUT", iv_gw_sent, "#7ee2a0"),
        ],
        x=508, y=340, size=19, weight=700,
    )

    # Narrow laptop QLab window.
    l_start, l_end, (sx, sy, sw, sh) = laptop_frame(730, 138, 210, 224, pad=10, aria="Ноутбук с QLab рядом с гейтвеем")
    q_hl_standby = sb.opacity_windows([(0, 5750), (10600, dur)])
    q_hl_play = sb.opacity_windows([(5750, 10600)])

    def q_badge(bx0, by0, bw0, bh0):
        return excl_texts(
            sb, "ltx-q-badge",
            [
                ("Готов", [(0, 5750), (10600, dur)], "#cbd9ee"),
                ("/go запущен", [(5750, 10600)], "#7ee2a0"),
            ],
            x=bx0 + bw0 / 2, y=by0 + 21, size=17, weight=700,
        )

    qlab = qlab_simple(
        sx, sy, sw, sh,
        hl_classes={"standby": q_hl_standby, "play": q_hl_play},
        bottom_svg=q_badge, cues=[("1", "Intro"), ("2", "SFX"), ("3", "Loop")], row_font=17,
    )
    laptop = l_start + qlab + l_end

    pills = step_pills(
        sb,
        [
            ("1. Нажал GO", "на пульте (1 клик)", [(0, 3150)], "blue"),
            ("2. Пакет LoRa", "до гейтвея", [(3150, 4600)], "cyan"),
            ("3. Гейтвей шлёт /go", "в QLab по OSC", [(4600, 10600)], "green"),
        ],
        y=486, h=90,
    )

    body = f'''
<rect width="960" height="600" rx="24" fill="{CARD_BG}"/>
<text x="28" y="46" font-size="28" font-weight="700" fill="#eef4fc">LoRa TX · пульт, гейтвей и QLab</text>
<text x="28" y="76" font-size="18" fill="#a9b9d0">Путь команды GO: радиоканал LoRa до гейтвея, затем OSC по WiFi в QLab</text>

<rect x="14" y="96" width="220" height="342" rx="18" fill="#152033" stroke="#253650" stroke-width="2"/>
<text x="124" y="124" text-anchor="middle" font-size="20" font-weight="700" fill="#eef4fc">Пульт · LoRa TX</text>
{tx_board}
{press_ring_svg(tx_ring_cls, tx_geo["btn_box"], "#58a6ff")}
<text x="124" y="270" text-anchor="middle" font-size="20" font-weight="700" fill="#7ee2a0">GO — 1 клик</text>
<text x="124" y="297" text-anchor="middle" font-size="19" font-weight="600" fill="#ffb0a3">PANIC — 1.4 с</text>
<rect x="24" y="312" width="200" height="42" rx="10" fill="#0b121c" stroke="#263650" stroke-width="1.5"/>
{tx_mirror}
<text x="124" y="386" text-anchor="middle" font-size="17" fill="#a9b9d0">Передатчик в руках</text>
<text x="124" y="414" text-anchor="middle" font-size="17" fill="#a9b9d0">Меню — 3 клика</text>

<text x="317" y="156" text-anchor="middle" font-size="26" font-weight="700" fill="#8ec5ff">LoRa</text>
<text x="317" y="182" text-anchor="middle" font-size="18" fill="#a9b9d0">радиоканал</text>
{arrow_line(238, 232, 402, 232, color="#4f76b3", width=3.5, head=12)}
{lora_pkt}
<text x="317" y="276" text-anchor="middle" font-size="18" font-weight="600" fill="#d4e0f0">3 копии пакета</text>
<text x="317" y="301" text-anchor="middle" font-size="17" fill="#9fb0c8">для надёжности</text>

<rect x="400" y="96" width="216" height="342" rx="18" fill="#152033" stroke="#253650" stroke-width="2"/>
<text x="508" y="124" text-anchor="middle" font-size="20" font-weight="700" fill="#eef4fc">Гейтвей · LoRa RX</text>
{gw_board}
<text x="508" y="270" text-anchor="middle" font-size="19" font-weight="700" fill="#d4e0f0">Ловит пакет LoRa</text>
<text x="508" y="296" text-anchor="middle" font-size="17" fill="#a9b9d0">и шлёт OSC в ноутбук</text>
<rect x="410" y="312" width="196" height="42" rx="10" fill="#0b121c" stroke="#263650" stroke-width="1.5"/>
{gw_mirror}
<text x="508" y="386" text-anchor="middle" font-size="18" font-weight="600" fill="#7ee2a0">Выход: OSC WiFi</text>
<text x="508" y="414" text-anchor="middle" font-size="16" fill="#9fb0c8">выбор в меню RX OUTPUT</text>

<text x="670" y="160" text-anchor="middle" font-size="24" font-weight="700" fill="#7ee2a0">OSC</text>
<text x="670" y="190" text-anchor="middle" font-size="22" font-weight="700" fill="#7ee2a0">/go</text>
{arrow_line(620, 232, 720, 232, color="#39d353", width=3.5, head=12)}
{osc_pkt}
<text x="670" y="268" text-anchor="middle" font-size="17" font-weight="600" fill="#d4e0f0">UDP 53000</text>
<text x="670" y="294" text-anchor="middle" font-size="17" fill="#9fb0c8">по WiFi</text>

<rect x="724" y="96" width="222" height="342" rx="18" fill="#152033" stroke="#253650" stroke-width="2"/>
<text x="835" y="124" text-anchor="middle" font-size="20" font-weight="700" fill="#eef4fc">Ноутбук · QLab</text>
{laptop}
<text x="835" y="404" text-anchor="middle" font-size="18" fill="#a9b9d0">Порт QLab: 53000</text>

<rect x="24" y="446" width="912" height="32" rx="9" fill="#0d1522"/>
<text x="480" y="469" text-anchor="middle" font-size="18" font-weight="600" fill="#cbd9ee">Пульт шлёт команду сразу и не ждёт ответа; гейтвей сразу передаёт её в QLab</text>
{pills}
'''
    return _wrap_svg(
        sb, "lora-tx-svg-title", "lora-tx-svg-desc",
        "LoRa TX: пульт передаёт команду GO через гейтвей в QLab",
        "Пульт LoRa TX отправляет три копии пакета с одним счётчиком. Гейтвей LoRa RX принимает пакет и отправляет OSC /go на UDP-порт 53000 в QLab.",
        body,
    )


# ============================================================================
# 3. LoRa RX gateway focus: receive -> CRC/counter dedup -> forward (OSC or BLE)
# ============================================================================
def build_lora_rx():
    sb = StyleBuilder(13000)
    dur = 13000

    # Source compact remote on the left (always-visible OLED, press at ~2.1s).
    src_oled_inner = f'<g><path d="{screen_go("TX ОК", "lora-tx", True)}" fill="{OLED}"/></g>'
    src_cap_cls = _cap_press(sb, [(1980, 2080, 2280, 2400)])
    src_geo = board_geometry(20, 140, 150)
    src_bx, src_by = src_geo["btn_center"]
    src_ring_cls = press_ring_cls(sb, [(1960, 2500)], src_bx, src_by)
    src_led_cls = sb.opacity_windows([(2200, 2420)])
    src_board = board_svg(20, 140, 150, src_oled_inner, cap_cls=src_cap_cls, led_cls=src_led_cls,
                          aria="Компактный пульт-источник LoRa TX")

    # Big hero gateway board in center with exact v16.20 RX statuses.
    iv_rx_wait = [(0, 3800)]
    iv_rx_ready = [(3800, 7700), (10400, dur)]
    iv_rx_sent = [(7700, 10400)]
    gw_oled = sb.exclusive(
        "lrx-gateway-oled",
        [
            (f'<path d="{screen_go("RX ЖДЕМ", "lora-rx", True)}" fill="{OLED}"/>', iv_rx_wait,
             "Гейтвей ещё не видел пульт: экран RX ЖДЕМ"),
            (f'<path d="{screen_go("OSC ОК", "lora-rx", True)}" fill="{OLED}"/>', iv_rx_ready,
             "Гейтвей связан и настроен на OSC WiFi: OSC ОК"),
            (f'<path d="{screen_go_sent("RX OUT", "lora-rx", True)}" fill="{OLED}"/>', iv_rx_sent,
             "Гейтвей передал команду дальше: экран RX OUT с GO"),
        ],
        oled=True,
    )
    gw_board = board_svg(326, 138, 264, gw_oled, aria="Крупный гейтвей GO-GO в режиме LoRa RX")

    gw_mirror = excl_texts(
        sb, "lrx-gw-mirror",
        [
            ("Экран: RX ЖДЕМ", iv_rx_wait, "#cbd9ee"),
            ("Экран: OSC ОК", iv_rx_ready, "#7ee2a0"),
            ("Экран: RX OUT", iv_rx_sent, "#7ee2a0"),
        ],
        x=458, y=293, size=19, weight=700,
    )

    # What the gateway is doing right now (big readable 2-line states).
    action_states = [
        (["Слушает радиоэфир", "гейтвей ждёт пакет"], [(0, 2500), (11600, dur)], "#d8f3ff"),
        (["Приём по LoRa", "пакет PKT_GO (0x03)"], [(2500, 5000)], "#8ec5ff"),
        (["CRC OK · без дублей", "повторы отброшены"], [(5000, 7700)], "#ffd08a"),
        (["Отправлено в QLab", "OSC /go · UDP 53000"], [(7700, 11600)], "#7ee2a0"),
    ]
    action_items = []
    for (l1, l2), ivs, col in action_states:
        inner = (
            f'<text x="458" y="345" text-anchor="middle" font-size="20" font-weight="700" fill="{col}">{esc(l1)}</text>'
            f'<text x="458" y="372" text-anchor="middle" font-size="17" font-weight="600" fill="#cbd9ee">{esc(l2)}</text>'
        )
        action_items.append((inner, ivs, f"{l1} {l2}"))
    action_svg = sb.exclusive("lrx-gw-action", action_items)

    # Main LoRa burst (3 copies together) + two repeat copies rejected at the receiver.
    main_fly = flight_cls(sb, 2500, 3800, 192, 222, 302, 222, fade_ms=100)
    dup2_fly = flight_cls(sb, 5050, 5750, 192, 222, 302, 222, fade_ms=70)
    dup3_fly = flight_cls(sb, 5950, 6650, 192, 222, 302, 222, fade_ms=70)
    air_pkts = (
        packet_svg(main_fly, "#58a6ff", style="burst3", aria="Основной пакет LoRa с копиями", nonoverlap="lrx-air")
        + packet_svg(dup2_fly, "#a9b9d0", style="dot", aria="Повторная копия пакета 1 (дубликат)", nonoverlap="lrx-air")
        + packet_svg(dup3_fly, "#a9b9d0", style="dot", aria="Повторная копия пакета 2 (дубликат)", nonoverlap="lrx-air")
    )

    def reject_cross(t0, t1):
        cls = sb.motion(
            [(0, "opacity:0"), (t0, "opacity:0"), (t0 + 60, "opacity:1"),
             (t1 - 80, "opacity:1"), (t1, "opacity:0"), (dur, "opacity:0")],
            timing="linear",
        )
        return (f'<g class="{cls}" opacity="0" aria-label="Дубликат отброшен">'
                f'<circle cx="300" cy="222" r="15" fill="#101826" stroke="#f0a24b" stroke-width="2.5"/>'
                f'<line x1="293" y1="215" x2="307" y2="229" stroke="#f0a24b" stroke-width="3" stroke-linecap="round"/>'
                f'<line x1="307" y1="215" x2="293" y2="229" stroke="#f0a24b" stroke-width="3" stroke-linecap="round"/>'
                f'</g>')

    rejects = reject_cross(5750, 6280) + reject_cross(6650, 7180)

    # OSC path from gateway to QLab laptop.
    osc_fly = flight_cls(sb, 7700, 8700, 608, 214, 674, 214, fade_ms=80)
    osc_pkt = packet_svg(osc_fly, "#2fbf5b", aria="OSC /go от гейтвея к ноутбуку")

    l_start, l_end, (sx, sy, sw, sh) = laptop_frame(688, 140, 250, 232, pad=11, aria="Ноутбук с QLab справа от гейтвея")
    q_standby_iv = [(0, 8700), (11600, dur)]
    q_play_iv = [(8700, 11600)]
    q_hl_standby = sb.opacity_windows(q_standby_iv)
    q_hl_play = sb.opacity_windows(q_play_iv)

    def q_badge(bx0, by0, bw0, bh0):
        return excl_texts(
            sb, "lrx-q-badge",
            [
                ("Готов · /go", q_standby_iv, "#cbd9ee"),
                ("Звук играет", q_play_iv, "#7ee2a0"),
            ],
            x=bx0 + bw0 / 2, y=by0 + 21, size=17, weight=700,
        )

    qlab = qlab_simple(
        sx, sy, sw, sh,
        hl_classes={"standby": q_hl_standby, "play": q_hl_play},
        bottom_svg=q_badge, row_font=17,
    )
    laptop = l_start + qlab + l_end

    pills = step_pills(
        sb,
        [
            ("1. Принял LoRa-пакет", "от пульта по радио", [(2500, 5000)], "blue"),
            ("2. Отбросил дубликаты", "CRC16 + счётчик", [(5000, 7700)], "cyan"),
            ("3. Отправил в QLab", "/go · UDP 53000", [(7700, 11600)], "green"),
        ],
        y=486, h=90,
    )

    body = f'''
<rect width="960" height="600" rx="24" fill="{CARD_BG}"/>
<text x="28" y="46" font-size="28" font-weight="700" fill="#eef4fc">LoRa RX · как работает гейтвей</text>
<text x="28" y="76" font-size="18" fill="#a9b9d0">Принимает LoRa от пульта, отсеивает повторы и отдаёт команду в QLab</text>

<rect x="14" y="96" width="162" height="346" rx="18" fill="#152033" stroke="#253650" stroke-width="2"/>
<text x="95" y="124" text-anchor="middle" font-size="20" font-weight="700" fill="#eef4fc">Пульт TX</text>
{src_board}
{press_ring_svg(src_ring_cls, src_geo["btn_box"], "#58a6ff")}
<text x="95" y="248" text-anchor="middle" font-size="21" font-weight="700" fill="#7ee2a0">шлёт GO</text>
<text x="95" y="276" text-anchor="middle" font-size="18" fill="#cbd9ee">1 клик</text>
<text x="95" y="322" text-anchor="middle" font-size="20" font-weight="700" fill="#8ec5ff">PKT_GO</text>
<text x="95" y="348" text-anchor="middle" font-size="17" fill="#a9b9d0">тип 0x03</text>
<text x="95" y="396" text-anchor="middle" font-size="17" font-weight="600" fill="#9fb0c8">режим LoRa TX</text>

<text x="246" y="160" text-anchor="middle" font-size="24" font-weight="700" fill="#8ec5ff">LoRa</text>
{arrow_line(180, 222, 314, 222, color="#4f76b3", width=3.5, head=12)}
{air_pkts}
{rejects}
<text x="246" y="270" text-anchor="middle" font-size="20" font-weight="700" fill="#d4e0f0">3 копии</text>
<text x="246" y="297" text-anchor="middle" font-size="18" fill="#a9b9d0">подряд</text>

<rect x="316" y="96" width="284" height="346" rx="18" fill="#152033" stroke="#2f4d78" stroke-width="2.5"/>
<text x="458" y="124" text-anchor="middle" font-size="22" font-weight="700" fill="#eef4fc">Гейтвей · LoRa RX</text>
{gw_board}
<rect x="330" y="266" width="256" height="40" rx="10" fill="#0b121c" stroke="#263650" stroke-width="1.5"/>
{gw_mirror}
<rect x="328" y="314" width="260" height="88" rx="12" fill="#121c2b" stroke="#263a58" stroke-width="1.5"/>
{action_svg}
<text x="458" y="428" text-anchor="middle" font-size="17" font-weight="600" fill="#7ee2a0">RX OUTPUT: OSC WiFi</text>

<text x="640" y="158" text-anchor="middle" font-size="20" font-weight="700" fill="#7ee2a0">OSC</text>
<text x="640" y="184" text-anchor="middle" font-size="21" font-weight="700" fill="#7ee2a0">/go</text>
{arrow_line(604, 214, 676, 214, color="#39d353", width=3, head=11)}
{osc_pkt}
<text x="640" y="244" text-anchor="middle" font-size="16" fill="#9fb0c8">UDP</text>
<text x="640" y="267" text-anchor="middle" font-size="18" font-weight="600" fill="#d4e0f0">53000</text>

<line x1="600" y1="319" x2="608" y2="319" stroke="#9fb0c8" stroke-width="2" stroke-dasharray="3 3"/>
<rect x="608" y="300" width="64" height="38" rx="8" fill="#f4f6fa" stroke="#9fb0c8" stroke-width="2"/>
<text x="640" y="325" text-anchor="middle" font-size="16" font-weight="700" fill="#101826">SPACE</text>
<text x="640" y="362" text-anchor="middle" font-size="16" font-weight="600" fill="#a9b9d0">BLE HID</text>

<rect x="680" y="96" width="266" height="346" rx="18" fill="#152033" stroke="#253650" stroke-width="2"/>
<text x="813" y="124" text-anchor="middle" font-size="20" font-weight="700" fill="#eef4fc">Ноутбук · QLab</text>
{laptop}
<text x="813" y="418" text-anchor="middle" font-size="18" fill="#a9b9d0">Адрес команды: /go</text>

<rect x="24" y="448" width="912" height="32" rx="9" fill="#0d1522"/>
<text x="480" y="470" text-anchor="middle" font-size="18" font-weight="600" fill="#cbd9ee">Выход гейтвея (RX OUTPUT): OSC по WiFi или клавиши по Bluetooth</text>
{pills}
'''
    return _wrap_svg(
        sb, "lora-rx-svg-title", "lora-rx-svg-desc",
        "LoRa RX: что делает гейтвей с принятым пакетом",
        "Гейтвей принимает пакет LoRa (PKT_GO), проверяет CRC16, версию, адрес назначения и счётчик (дубликаты отбрасываются) и по выбранному выходу шлёт OSC /go на UDP 53000 в QLab или клавишу по Bluetooth.",
        body,
    )


def main():
    outputs = [
        ("scenario-ble.svg", build_ble()),
        ("scenario-lora.svg", build_lora()),
        ("scenario-lora-rx.svg", build_lora_rx()),
    ]
    for name, svg in outputs:
        out = os.path.join(REPO, "img", name)
        with open(out, "w", encoding="utf-8") as f:
            f.write(svg)
        print(f"wrote {out}: {len(svg.encode('utf-8')) / 1024:.1f} KB")


if __name__ == "__main__":
    main()
