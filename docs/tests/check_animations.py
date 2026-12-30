#!/usr/bin/env python3
"""Frame-by-frame sanity check for the animated SVGs in img/.

Usage:
  python3 docs/tests/check_animations.py                 # checks repo img/*.svg
  python3 docs/tests/check_animations.py --dir <folder>  # checks 4 SVGs in <folder>

What is checked (all four SVGs are required; missing file = FAIL):
  1. Structure: unique IDs, resolved url(#id)/href="#id", no <script> or external
     URLs, every CSS `animation` references an existing @keyframes, viewBox width
     <= 960, effective <text> font-size >= 13 px (ancestor scale included).
  2. Exclusive screen/label groups (`data-excl="<name>"` on every .oled-layer or
     mutually exclusive label group) and legacy `GROUPS` (used when a file has
     no `data-excl` attributes, e.g. pre-redesign SVGs):
       - no two incompatible layers visible together (OVERLAP, op > 0.01);
       - NO BLACK/GAP frames: legacy 0.1% grid AND dense millisecond sampling
         (every 5 ms over the whole cycle, +/-0.6% around every keyframe at 1 ms
         steps, +/-2 ms and +/-0.5 ms around keyframes, and +/-0.6% around the
         100% -> 0% loop seam of an `infinite` animation). In exclusive groups
         every sample must have exactly one layer with opacity >= 0.99.
  3. Transient overlay groups (`data-nonoverlap="<name>"`, e.g. packets flying
     at different times): never visible on top of each other (gaps are fine
     because the base scene stays visible).

Timing model matches CSS for `step-end` (right-continuous hold: value specified
at offset t applies from t inclusive until the next offset) and `linear`
(piecewise interpolation), taking animation-duration, timing function, base
`opacity` and implicit 0%/100% offsets from CSS. Exclusive groups must use
`step-end` or `linear`, `infinite`, identical duration and no extra animation-*
longhands, so browser and this checker cannot diverge.

The generator uses paired `step-end` cuts at identical percentages for screen
layers, so crossfade overlap relaxation is not needed: exact 0/1 partitions pass
both OVERLAP and BLACK/GAP checks at every instant, including loop seams.
"""
import argparse
import bisect
import math
import os
import re
import sys
import xml.etree.ElementTree as ET

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

FILES = [
    "gogo-demo.svg",
    "scenario-ble.svg",
    "scenario-lora.svg",
    "scenario-lora-rx.svg",
]

# Legacy keyframe groups from pre-redesign SVGs (also used by external callers).
# Tuple: (label, [keyframe names], allow_gaps)
GROUPS = {
    "img/gogo-demo.svg": [("main", ["k-boot", "k-go", "k-gosent", "k-panic"], False)],
    "img/scenario-ble.svg": [("main", ["k-boot", "k-go", "k-gosent", "k-panic"], False)],
    "img/scenario-lora.svg": [
        ("TX", ["k-boot", "k-go", "k-gosent", "k-panic"], False),
        ("RX", ["k-go-rx", "k-gosent-rx", "k-panic-rx"], True),
    ],
    "img/scenario-lora-rx.svg": [],
}

MIN_VIEWBOX_WIDTH = 960.0
MIN_TEXT_FONT_PX = 13.0
FULL_OPACITY = 0.99
VISIBLE_EPS = 0.01
SAMPLE_STEP_MS = 5.0
KEYFRAME_WINDOW_FRAC = 0.006  # +/-0.6% of cycle around every keyframe and seam


def local_name(tag):
    return tag.rsplit("}", 1)[-1] if "}" in tag else tag


def extract_style(path):
    s = open(path, encoding="utf-8").read()
    return "\n".join(re.findall(r"<style[^>]*>(.*?)</style>", s, re.S))


def parse_keyframes(css):
    """Balanced-brace parse of @keyframes blocks."""
    kfs = {}
    kf_spans = []
    for m in re.finditer(r"@keyframes\s+([\w-]+)\s*\{", css):
        name = m.group(1)
        start = m.end()
        depth = 1
        j = start
        while depth > 0 and j < len(css):
            if css[j] == "{":
                depth += 1
            elif css[j] == "}":
                depth -= 1
            j += 1
        body = css[start:j - 1]
        kf_spans.append((m.start(), j))
        steps = []
        for sm in re.finditer(r"([^{}]+)\{([^{}]*)\}", body):
            raw_pcts = sm.group(1).strip()
            props = sm.group(2).strip()
            pcts = []
            for token in raw_pcts.split(","):
                token = token.strip()
                if token == "from":
                    pcts.append(0.0)
                elif token == "to":
                    pcts.append(100.0)
                elif token.endswith("%"):
                    pcts.append(float(token[:-1]))
            if pcts:
                steps.append((pcts, props))
        kfs[name] = steps

    rest = list(css)
    for a, b in kf_spans:
        for i in range(a, b):
            rest[i] = " "
    plain_css = "".join(rest)
    return kfs, plain_css


def parse_declarations(props):
    decls = {}
    for item in props.split(";"):
        if ":" not in item:
            continue
        k, v = item.split(":", 1)
        decls[k.strip().lower()] = v.strip()
    return decls


def parse_css_rules(plain_css):
    css = re.sub(r"/\*.*?\*/", "", plain_css, flags=re.S)
    rules = []
    for m in re.finditer(r"([^{}]+)\{([^{}]*)\}", css):
        selectors = [s.strip() for s in m.group(1).split(",") if s.strip()]
        decls = parse_declarations(m.group(2))
        for sel in selectors:
            rules.append((sel, decls))
    return rules


def parse_time_ms(token):
    if token.endswith("ms"):
        return float(token[:-2])
    if token.endswith("s"):
        return float(token[:-1]) * 1000.0
    raise ValueError(f"bad time token {token!r}")


def parse_animation_shorthand(value):
    tokens = re.findall(r"[^\s()]+(?:\([^)]*\))?|\([^)]*\)", value.strip())
    name = None
    dur_ms = None
    timing = None
    iteration = "1"
    timing_words = {"linear", "step-end", "step-start", "ease", "ease-in", "ease-out", "ease-in-out"}
    for tok in tokens:
        tl = tok.lower()
        if tl.endswith("ms") or (tl.endswith("s") and tl[:-1].replace(".", "", 1).isdigit()):
            if dur_ms is None:
                dur_ms = parse_time_ms(tl)
            continue
        if tl in timing_words or tl.startswith("cubic-bezier(") or tl.startswith("steps("):
            if timing is None:
                timing = tok
            continue
        if tl == "infinite":
            iteration = "infinite"
            continue
        if tl in ("normal", "reverse", "alternate", "alternate-reverse",
                  "none", "forwards", "backwards", "both", "running", "paused"):
            continue
        if name is None:
            name = tok
    if name is None or dur_ms is None:
        raise ValueError(f"cannot parse animation shorthand {value!r}")
    return {
        "name": name,
        "duration_ms": dur_ms,
        "timing": timing or "ease",
        "iteration": iteration,
    }


def selector_matches(elem, ancestors, selector):
    """Match simple/descendant selectors used in these SVGs (.a, .a.b, .a .b, tag)."""
    parts = selector.split()
    if not parts:
        return False

    def compound_ok(el, comp):
        m = re.match(r"^[a-zA-Z][\w-]*|^\*", comp)
        tag = m.group(0) if m else None
        if tag and tag != "*" and local_name(el.tag) != tag:
            return False
        classes = set((el.get("class") or "").split())
        for c in re.findall(r"\.([\w-]+)", comp):
            if c not in classes:
                return False
        return True

    if not compound_ok(elem, parts[-1]):
        return False
    remaining_anc = list(ancestors)
    for comp in reversed(parts[:-1]):
        found = False
        while remaining_anc:
            cand = remaining_anc.pop()
            if compound_ok(cand, comp):
                found = True
                break
        if not found:
            return False
    return True


def element_computed_style(elem, ancestors, rules):
    style = {}
    for sel, decls in rules:
        if selector_matches(elem, ancestors, sel):
            for k, v in decls.items():
                if not k.startswith("@"):
                    style[k] = v
    inline = elem.get("style")
    if inline:
        style.update(parse_declarations(inline))
    return style


def opacity_series(steps, base_op):
    by_pct = {}
    for pcts, props in steps:
        m = re.search(r"(?:^|;)\s*opacity\s*:\s*([-0-9.]+)", ";" + props)
        if m:
            op = float(m.group(1))
            for p in pcts:
                by_pct[float(p)] = op
    if not by_pct:
        return [], []
    by_pct.setdefault(0.0, base_op)
    by_pct.setdefault(100.0, base_op)
    items = sorted(by_pct.items())
    return [p for p, _ in items], [op for _, op in items]


def normalize_timing(timing):
    t = timing.strip().lower()
    if t == "steps(1, end)" or t == "steps(1,end)":
        return "step-end"
    return t


def opacity_at(pcts, ops, pct, timing, base_op):
    if not pcts:
        return base_op
    pct = pct % 100.0
    timing = normalize_timing(timing)
    if timing == "step-end":
        i = bisect.bisect_right(pcts, pct + 1e-7) - 1
        return ops[max(0, i)]
    if timing == "linear":
        i = bisect.bisect_right(pcts, pct) - 1
        if i < 0:
            return ops[0]
        if i >= len(pcts) - 1:
            return ops[-1]
        p0, p1 = pcts[i], pcts[i + 1]
        if p1 <= p0:
            return ops[i + 1]
        f = (pct - p0) / (p1 - p0)
        return ops[i] + (ops[i + 1] - ops[i]) * f
    raise ValueError(f"unsupported timing {timing!r} in checked group")


def fmt_op(op):
    return f"{op:.2f}"


def collapse_runs(fail_samples, max_gap_ms=1.6):
    """fail_samples: sorted list of (t_ms, kind, ops) -> [(start, end, [items])]."""
    if not fail_samples:
        return []
    runs = []
    t0 = fail_samples[0][0]
    cur = [t0, t0, [fail_samples[0]]]
    for item in fail_samples[1:]:
        t = item[0]
        if t - cur[1] <= max_gap_ms:
            cur[1] = t
            cur[2].append(item)
        else:
            runs.append(cur)
            cur = [t, t, [item]]
    runs.append(cur)
    return runs


def run_group_checks(label, layer_specs, allow_gaps, full_coverage):
    """layer_specs: list of (name, pcts, ops, timing, base_op, duration_ms)."""
    problems = []
    durations = {round(s[5], 6) for s in layer_specs}
    if len(durations) != 1:
        problems.append(f"[{label}]: mismatched animation durations: {sorted(durations)}")
        return problems, 0
    duration_ms = layer_specs[0][5]
    if duration_ms <= 0:
        return [f"[{label}]: non-positive duration {duration_ms}"], 0

    n_legacy_fail = 0
    legacy_issues = []
    for tenth in range(0, 1001):
        pct = tenth / 10.0
        ops = [opacity_at(s[1], s[2], pct, s[3], s[4]) for s in layer_specs]
        on = sum(1 for op in ops if op > VISIBLE_EPS)
        if on > 1:
            kind = "OVERLAP"
        elif on == 0 and not allow_gaps:
            kind = "GAP"
        else:
            kind = None
        if kind:
            legacy_issues.append((pct, kind, ops))

    collapsed = []
    for pct, kind, ops in legacy_issues:
        if collapsed and collapsed[-1][1] == kind and pct - collapsed[-1][2] <= 0.15:
            collapsed[-1][2] = pct
        else:
            collapsed.append([pct, kind, pct, ops])
    for start, kind, end, ops in collapsed[:8]:
        problems.append(
            f"{label} 0.1% {kind} {start:.1f}%-{end:.1f}% "
            f"(ops={[fmt_op(o) for o in ops]})"
        )
    n_legacy_fail = len(collapsed)
    if len(collapsed) > 8:
        problems.append(f"{label} 0.1% ... and {len(collapsed) - 8} more interval(s)")

    sample_set = {float(ms) for ms in range(0, int(math.ceil(duration_ms)), int(SAMPLE_STEP_MS))}
    sample_set.add(0.0)
    seam_half = duration_ms * KEYFRAME_WINDOW_FRAC
    for k in range(int(-seam_half), int(seam_half) + 1):
        sample_set.add(float(k) % duration_ms)
    anchor_pcts = sorted({p for s in layer_specs for p in s[1] if 0.0 < p < 100.0})
    for p in anchor_pcts:
        t = p / 100.0 * duration_ms
        for d in (-2.0, -1.0, -0.5, -0.25, 0.0, 0.25, 0.5, 1.0, 2.0):
            sample_set.add(t + d)
        lo = int(math.floor(t - seam_half))
        hi = int(math.ceil(t + seam_half))
        for ms in range(lo, hi + 1):
            sample_set.add(float(ms) % duration_ms)
    sample_set.add(duration_ms - 0.001)

    times = sorted(t for t in sample_set if -1e-6 <= t <= duration_ms)
    dense_fails = []
    for t in times:
        local_t = t % duration_ms
        pct = local_t / duration_ms * 100.0
        ops = [opacity_at(s[1], s[2], pct, s[3], s[4]) for s in layer_specs]
        on_vis = sum(1 for op in ops if op > VISIBLE_EPS)
        on_full = sum(1 for op in ops if op >= FULL_OPACITY)
        bad = False
        if full_coverage:
            bad = not (on_vis == 1 and on_full == 1)
        else:
            bad = on_vis > 1
        if bad:
            kind = "OVERLAP" if on_vis > 1 else ("BLACK/GAP" if max(ops) < FULL_OPACITY else "OVERLAP/DIM")
            dense_fails.append((t % duration_ms, kind, ops))

    runs = collapse_runs(dense_fails)
    for start, end, infos in runs[:10]:
        worst_kind, worst_ops = min(
            ((it[1], it[2]) for it in infos),
            key=lambda pair: (max(pair[1]) if pair[0] != "OVERLAP" else -sum(pair[1])),
        )
        mid_t = (start + end) / 2.0
        if worst_kind == "OVERLAP":
            problems.append(
                f"{label} {worst_kind} {start:.2f}-{end:.2f} ms "
                f"(e.g. t={mid_t:.1f} ms ops={[fmt_op(o) for o in worst_ops]})"
            )
        else:
            problems.append(
                f"{label} OLED {worst_kind}: no single layer >=0.99 during "
                f"{start:.2f}-{end:.2f} ms (window {end - start:.2f} ms; "
                f"e.g. ops={[fmt_op(o) for o in worst_ops]})"
            )
    if len(runs) > 10:
        problems.append(f"{label} ... and {len(runs) - 10} more dense failure interval(s)")
    return problems, len(times)


def check_svg_file(path, relpath, legacy_groups):
    problems = []
    try:
        raw = open(path, encoding="utf-8").read()
        root = ET.fromstring(raw)
    except Exception as exc:
        return [f"{relpath}: cannot read/parse SVG XML: {exc}"], {}

    stats = {"excl_groups": 0, "ms_samples": 0, "legacy_samples": 0}

    # ---- Static structure / IDs / external refs / scripts ----
    ids = {}
    for el in root.iter():
        el_id = el.get("id")
        if el_id:
            if el_id in ids:
                problems.append(f"{relpath}: duplicate id {el_id!r}")
            ids[el_id] = True
        if local_name(el.tag) == "script":
            problems.append(f"{relpath}: <script> is forbidden inside animated SVG")
        for attr in ("href", "{http://www.w3.org/1999/xlink}href", "src"):
            val = el.get(attr)
            if val and (val.startswith("http://") or val.startswith("https://") or val.startswith("//")):
                problems.append(f"{relpath}: external reference {val!r} is forbidden")

    for ref in re.findall(r"url\(#([^)]+)\)", raw):
        if ref not in ids:
            problems.append(f"{relpath}: unresolved url(#{ref})")
    for el in root.iter():
        for attr in ("href", "{http://www.w3.org/1999/xlink}href"):
            val = el.get(attr)
            if val and val.startswith("#") and val[1:] not in ids:
                problems.append(f"{relpath}: unresolved {val}")
    if re.search(r"@import|url\(\s*['\"]?https?://", raw, re.I):
        problems.append(f"{relpath}: external CSS url/@import is forbidden")

    vb = root.get("viewBox", "")
    vb_parts = vb.replace(",", " ").split()
    if len(vb_parts) != 4:
        problems.append(f"{relpath}: missing/invalid viewBox {vb!r}")
        vb_w = 0.0
    else:
        vb_w = float(vb_parts[2])
        vb_h = float(vb_parts[3])
        if vb_w > MIN_VIEWBOX_WIDTH + 1e-6:
            problems.append(f"{relpath}: viewBox width {vb_w} > {MIN_VIEWBOX_WIDTH:.0f} (mobile readability)")
        if vb_w <= 0 or vb_h <= 0:
            problems.append(f"{relpath}: non-positive viewBox size {vb}")

    # ---- CSS parsing ----
    css = "\n".join(
        "".join(el.itertext()) for el in root.iter() if local_name(el.tag) == "style"
    )
    kfs, plain_css = parse_keyframes(css)
    rules = parse_css_rules(plain_css)
    if not kfs:
        problems.append(f"{relpath}: no @keyframes found (expected animated SVG)")
    for name, steps in kfs.items():
        if not steps:
            problems.append(f"{relpath}: @keyframes {name} has no keyframe steps")

    # Every animation shorthand in CSS must reference a known @keyframes.
    for sel, decls in rules:
        anim = decls.get("animation")
        if anim:
            for chunk in anim.split(","):
                try:
                    info = parse_animation_shorthand(chunk)
                    if info["name"] not in kfs:
                        problems.append(f"{relpath}: animation {info['name']!r} on {sel!r} has no @keyframes")
                except ValueError as exc:
                    problems.append(f"{relpath}: {sel!r}: {exc}")

    # Map parent pointers for ancestor class checks and scale accumulation.
    parent_map = {c: p for p in root.iter() for c in list(p)}

    def ancestors_of(el):
        out = []
        cur = parent_map.get(el)
        while cur is not None:
            out.append(cur)
            cur = parent_map.get(cur)
        return out

    # Effective <text> font-size with ancestor scales (transform scale + nested svg viewBox).
    def ancestor_scale(el):
        sx = sy = 1.0
        chain = [el] + ancestors_of(el)
        for node in chain:
            tr = node.get("transform") or ""
            for sm in re.finditer(r"scale\(\s*([-0-9.]+)(?:[,\s]+([-0-9.]+))?\s*\)", tr):
                fx = float(sm.group(1))
                fy = float(sm.group(2)) if sm.group(2) is not None else fx
                sx *= abs(fx)
                sy *= abs(fy)
            if local_name(node.tag) == "svg":
                nvb = (node.get("viewBox") or "").replace(",", " ").split()
                nw = node.get("width")
                nh = node.get("height")
                if len(nvb) == 4 and nw and nh:
                    try:
                        sx *= abs(float(nw) / float(nvb[2]))
                        sy *= abs(float(nh) / float(nvb[3]))
                    except ValueError:
                        pass
        return (sx + sy) / 2.0

    for el in root.iter():
        if local_name(el.tag) != "text":
            continue
        fs = None
        cur = el
        while cur is not None:
            st = element_computed_style(cur, ancestors_of(cur), rules)
            if "font-size" in st:
                try:
                    fs = float(re.sub(r"px$", "", st["font-size"].strip()))
                except ValueError:
                    fs = None
                break
            cur = parent_map.get(cur)
        if fs is None:
            fs = 16.0
        eff = fs * ancestor_scale(el)
        if eff < MIN_TEXT_FONT_PX - 1e-6:
            text_preview = ("".join(el.itertext())).strip()[:32]
            problems.append(
                f"{relpath}: <text> {text_preview!r} effective font-size {eff:.2f}px < {MIN_TEXT_FONT_PX:.0f}px"
            )

    def layer_spec_from_elem(el, label):
        anc = ancestors_of(el)
        st = element_computed_style(el, anc, rules)
        base_op = float(st.get("opacity", "1"))
        for key in st:
            if key.startswith("animation-") and key != "animation":
                # Shorthand already resets longhands in our CSS; forbid explicit overrides
                # so CSS cascade and our model cannot disagree.
                problems.append(f"{label}: extra CSS property {key} on {st.get('animation', '')!r}")
        if "animation" not in st:
            problems.append(f"{label}: element {el.tag} class={el.get('class')!r} has no CSS animation")
            return None
        try:
            info = parse_animation_shorthand(st["animation"])
        except ValueError as exc:
            problems.append(f"{label}: {exc}")
            return None
        name = info["name"]
        if name not in kfs:
            problems.append(f"{label}: keyframes {name!r} not found")
            return None
        if info["iteration"] != "infinite":
            problems.append(f"{label}: animation {name!r} must be infinite, got {info['iteration']}")
        timing = normalize_timing(info["timing"])
        if timing not in ("step-end", "linear"):
            problems.append(f"{label}: timing {info['timing']!r} unsupported (use step-end or linear)")
            return None
        pcts, ops = opacity_series(kfs[name], base_op)
        if not pcts:
            problems.append(f"{label}: @keyframes {name} animates no opacity")
            return None
        if abs(pcts[0] - 0.0) > 1e-6 or abs(pcts[-1] - 100.0) > 1e-6:
            problems.append(f"{label}: @keyframes {name} must explicitly span 0%..100%")
        return (name, pcts, ops, timing, base_op, info["duration_ms"])

    # ---- Auto-discovered groups via data-excl / data-nonoverlap ----
    excl_groups = {}
    nonoverlap_groups = {}
    all_oled_tagged = True
    for el in root.iter():
        classes = (el.get("class") or "").split()
        is_oled_layer = "oled-layer" in classes
        excl = el.get("data-excl")
        nonovl = el.get("data-nonoverlap")
        if is_oled_layer and not excl:
            all_oled_tagged = False
        if excl:
            excl_groups.setdefault(excl, []).append(el)
        if nonovl:
            nonoverlap_groups.setdefault(nonovl, []).append(el)

    if not all_oled_tagged:
        problems.append(f"{relpath}: every .oled-layer element must carry data-excl group name")

    if excl_groups:
        oled_group_count = 0
        for gname in sorted(excl_groups):
            els = excl_groups[gname]
            label = f"{relpath} [{gname}]"
            if len(els) < 2:
                problems.append(f"{label}: exclusive group needs >=2 layers, got {len(els)}")
            specs = []
            for i, el in enumerate(els):
                spec = layer_spec_from_elem(el, f"{label} layer#{i}")
                if spec is not None:
                    specs.append(spec)
            if len(specs) != len(els) or len(specs) < 2:
                continue
            if "oled" in gname.lower():
                oled_group_count += 1
            probs, nsamp = run_group_checks(label, specs, allow_gaps=False, full_coverage=True)
            problems.extend(probs)
            stats["excl_groups"] += 1
            stats["ms_samples"] += nsamp
            stats["legacy_samples"] += 1001
        if oled_group_count == 0:
            problems.append(f"{relpath}: data-excl groups found, but none is an OLED group (name contains 'oled')")
        for gname in sorted(nonoverlap_groups):
            els = nonoverlap_groups[gname]
            label = f"{relpath} [nonoverlap:{gname}]"
            specs = []
            for i, el in enumerate(els):
                spec = layer_spec_from_elem(el, f"{label} layer#{i}")
                if spec is not None:
                    specs.append(spec)
            if len(specs) != len(els) or not specs:
                continue
            probs, nsamp = run_group_checks(label, specs, allow_gaps=True, full_coverage=False)
            problems.extend(probs)
            stats["ms_samples"] += nsamp
    else:
        # Legacy pre-redesign SVGs (no data-excl attributes): use explicit GROUPS.
        legacy_label = "img/" + os.path.basename(path)
        groups = legacy_groups if legacy_groups is not None else GROUPS.get(legacy_label, [])
        if not groups:
            problems.append(f"{relpath}: no data-excl groups and no legacy GROUPS entry (refusing empty PASS)")
        for glabel, names, allow_gaps in groups:
            label = f"{relpath} [{glabel}]"
            missing = [n for n in names if n not in kfs]
            if missing:
                problems.append(f"{label}: keyframes not found: {missing}")
                continue
            specs = []
            for name in names:
                matched_rule_anim = None
                matched_base = 1.0
                matched_elems = []
                for el in root.iter():
                    anc = ancestors_of(el)
                    st = element_computed_style(el, anc, rules)
                    anim = st.get("animation")
                    if anim:
                        try:
                            info = parse_animation_shorthand(anim)
                        except ValueError:
                            continue
                        if info["name"] == name:
                            matched_elems.append(el)
                            if matched_rule_anim is None:
                                matched_rule_anim = info
                                matched_base = float(st.get("opacity", "1"))
                if matched_rule_anim is None or not matched_elems:
                    problems.append(f"{label}: no element/CSS rule animates {name!r}")
                    continue
                info = matched_rule_anim
                timing = normalize_timing(info["timing"])
                if timing not in ("step-end", "linear"):
                    problems.append(f"{label}: unsupported timing {info['timing']!r} on {name}")
                    continue
                if info["iteration"] != "infinite":
                    problems.append(f"{label}: {name} is not infinite")
                pcts, ops = opacity_series(kfs[name], matched_base)
                specs.append((name, pcts, ops, timing, matched_base, info["duration_ms"]))
            if len(specs) != len(names):
                continue
            probs, nsamp = run_group_checks(label, specs, allow_gaps=allow_gaps, full_coverage=not allow_gaps)
            problems.extend(probs)
            stats["excl_groups"] += 0 if allow_gaps else 1
            stats["ms_samples"] += nsamp
            stats["legacy_samples"] += 1001

    return problems, stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dir", default=os.path.join(REPO, "img"),
                        help="folder containing the four SVG files (default: repo img/)")
    args = parser.parse_args()

    target_dir = os.path.abspath(args.dir)
    all_problems = []
    totals = {"files": 0, "excl_groups": 0, "ms_samples": 0, "legacy_samples": 0}
    for fname in FILES:
        path = os.path.join(target_dir, fname)
        relpath = os.path.relpath(path, REPO) if target_dir == os.path.join(REPO, "img") else path
        if not os.path.isfile(path):
            all_problems.append(f"{fname}: MISSING required file in {target_dir}")
            continue
        totals["files"] += 1
        probs, st = check_svg_file(path, relpath, GROUPS.get("img/" + fname))
        all_problems.extend(probs)
        for k in ("excl_groups", "ms_samples", "legacy_samples"):
            totals[k] += st[k]

    if all_problems:
        print(f"FAIL - {len(all_problems)} issue(s) in {target_dir} ({totals['files']}/{len(FILES)} files found):")
        for p in all_problems:
            print("  " + p)
        sys.exit(1)

    print(
        f"OK - checked {totals['files']}/{len(FILES)} SVGs in {target_dir}: "
        f"{totals['excl_groups']} exclusive OLED/screen groups, "
        f"{totals['ms_samples']} dense ms samples + {totals['legacy_samples']} 0.1% samples; "
        f"no overlaps, no black OLED frames (incl. keyframe boundaries and 100%->0% loop seam); "
        f"IDs/url(#)/fonts/@keyframes checks passed."
    )


if __name__ == "__main__":
    main()
