#!/usr/bin/env python3
"""Extracts the exact raw bytes of WEB_PAGE (and optionally FONT_CSS) from firmware headers.

Usage:
  python3 docs/tests/sim/extract_web_html.py <web_html.h> <out.html>
  python3 docs/tests/sim/extract_web_html.py --font <web_font.h> <out.css>
"""
import ast
import re
import sys


def extract_web_page(path):
    src = open(path, encoding="utf-8").read()
    m = re.search(r'const char WEB_PAGE\[\] PROGMEM = R"rawliteral\(([\s\S]*?)\)rawliteral";', src)
    if not m:
        raise SystemExit("WEB_PAGE raw literal not found")
    html = m.group(1)
    assert html.startswith("<!DOCTYPE html>") and html.endswith("</html>"), "unexpected HTML wrapper bytes"
    return html


def extract_font_css(path):
    src = open(path, encoding="utf-8").read()
    m = re.search(r"const char FONT_CSS\[\] PROGMEM = (.*?);\n", src, re.S)
    if not m:
        raise SystemExit("FONT_CSS literal not found")
    parts = re.findall(r'"(?:[^"\\]|\\.)*"', m.group(1))
    css = "".join(ast.literal_eval(p) for p in parts)
    assert css.startswith("@font-face"), "unexpected FONT_CSS start"
    return css


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--font":
        css = extract_font_css(sys.argv[2])
        open(sys.argv[3], "w", encoding="utf-8").write(css)
        print(f"wrote {sys.argv[3]} ({len(css.encode('utf-8'))} bytes)")
    elif len(sys.argv) == 3:
        html = extract_web_page(sys.argv[1])
        open(sys.argv[2], "w", encoding="utf-8", newline="").write(html)
        print(f"wrote {sys.argv[2]} ({len(html.encode('utf-8'))} bytes)")
    else:
        raise SystemExit(__doc__)
