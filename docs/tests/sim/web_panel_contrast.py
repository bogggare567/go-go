#!/usr/bin/env python3
"""Computes WCAG 2.x contrast ratios from real Chrome computed colors + summarizes web panel metrics."""
import json
import sys


def to_rgb(c):
    if isinstance(c, str) and c.startswith('#'):
        h = c[1:]
        return [int(h[0:2], 16), int(h[2:4], 16), int(h[4:6], 16)]
    if isinstance(c, str):
        import re
        m = re.search(r'rgba?\(([^)]+)\)', c)
        parts = [float(x.strip()) for x in m.group(1).split(',')[:3]] if m else [0, 0, 0]
        return parts
    return [float(x) for x in c[:3]]

def rel_lum(rgb):
    rgb = to_rgb(rgb)
    def ch(c):
        c = c / 255.0
        return c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4
    r, g, b = [ch(float(x)) for x in rgb[:3]]
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(c1, c2):
    l1, l2 = rel_lum(c1), rel_lum(c2)
    hi, lo = max(l1, l2), min(l1, l2)
    return (hi + 0.05) / (lo + 0.05)


def summarize(dom):
    out = {
        "tag": dom["tag"],
        "pageErrors": len(dom["pageErrors"]),
        "pageErrorsList": dom["pageErrors"],
        "externalRequests": len(dom["externalRequests"]),
        "externalRequestsList": dom["externalRequests"][:10],
        "saveFlow": dom.get("saveFlow"),
        "langCheck": dom.get("langCheck", {}).get("clean"),
        "langEnChecks": dom.get("langCheck", {}).get("enCheck"),
        "stages": {},
    }
    for k, st in dom["stages"].items():
        samples = st["textSamples"]
        scored = []
        for s in samples:
            r = contrast(s["color"], s["bg"])
            scored.append((r, s))
        scored.sort(key=lambda x: x[0])
        minRatio = scored[0][0] if scored else 0.0
        ph = [contrast(p["color"], p["bg"]) for p in st["placeholderSamples"]]
        s = {kk: vv for kk, vv in st.items() if kk not in ("textSamples", "placeholderSamples", "buttonsBelowList")}
        s["minContrastRatio"] = round(minRatio, 2)
        s["samplesBelow4_5"] = sum(1 for r, _ in scored if r < 4.5 - 1e-6)
        s["worstContrastSamples"] = [
            {"ratio": round(r, 2), "text": x["text"], "color": [round(c) for c in to_rgb(x["color"])], "bg": [round(c) for c in to_rgb(x["bg"])], "fontSize": x["fontSize"]}
            for r, x in scored[:8]
        ]
        s["minPlaceholderContrastRatio"] = round(min(ph), 2) if ph else None
        s["buttonsBelowList"] = st["buttonsBelowList"][:10]
        out["stages"][k] = s
    m = out["stages"]["mobile"]
    out["topSummary"] = {
        "minContrastRatio": m["minContrastRatio"],
        "minContrastRatioExpanded": out["stages"]["expanded"]["minContrastRatio"],
        "buttonsBelow44PxCount": m["buttonsBelow44PxCount"],
        "buttonsBelow44PxCountExpanded": out["stages"]["expanded"]["buttonsBelow44PxCount"],
        "inputsWithoutLabelCount": out["stages"]["expanded"]["inputsWithoutLabelCount"],
        "overflowX360": out["stages"]["mobile360"]["overflowX"],
        "overflowX390": m["overflowX"],
        "overflowXDesktop": out["stages"]["desktop"]["overflowX"],
        "overflowXAltLangEn": out["stages"]["altlangEn"]["overflowX"],
        "overflowXExpanded": out["stages"]["expanded"]["overflowX"],
        "tabsColumnCount": m["tabsColumnCount"],
        "uppercaseLabelCount": m["uppercaseLabelCount"],
        "minButtonHeightPx": out["stages"]["expanded"]["minButtonHeightPx"],
        "minVisibleInputHeightPx": out["stages"]["expanded"]["minVisibleInputHeightPx"],
        "focusVisibleOutlineOk": m["focusVisibleOutlineOk"],
        "pageErrors": out["pageErrors"],
        "externalRequests": out["externalRequests"],
    }
    return out


if __name__ == "__main__":
    dom = json.load(open(sys.argv[1], encoding="utf-8"))
    summary = summarize(dom)
    with open(sys.argv[2], "w", encoding="utf-8") as f:
        json.dump(summary, f, ensure_ascii=False, indent=2)
    print(json.dumps(summary["topSummary"], ensure_ascii=False))
    print("saveFlow keys:", summary["saveFlow"]["savePostKeysSorted"] if summary.get("saveFlow") else None)
    for k, st in summary["stages"].items():
        print(" ", k, "minContrast", st["minContrastRatio"], "below4.5", st["samplesBelow4_5"], "worst:", st["worstContrastSamples"][:3])
