#!/usr/bin/env python3
"""Builds host firmware simulation libraries (.so per board instance) and optional driver.

Usage:
  python3 docs/tests/sim/build_sim.py <src_root> <out_dir> [--driver]

Production firmware sources are compiled unmodified from <src_root> (plus LoRa_soundkorb.ino
via a generated translation unit). Only Arduino/RadioLib/NimBLE/Adafruit/WiFi/HTTP-server
peripherals are replaced by host shims in docs/tests/sim/. Firmware .cpp/.ino files are never
edited by this script. Output artifacts go strictly to <out_dir> (outside the repo).
"""
import argparse
import os
import hashlib
import subprocess
import sys

SIM_DIR = os.path.dirname(os.path.abspath(__file__))
SHIMS = os.path.join(SIM_DIR, "sim_shims")

FW_CPP = [
    "util.cpp",
    "settings.cpp",
    "battery.cpp",
    "osc_wifi.cpp",
    "ble_hid.cpp",
    "radio.cpp",
    "modes.cpp",
    "ui_screens.cpp",
]

HARNESS_CPP = [
    os.path.join(SIM_DIR, "sim_runtime.cpp"),
    os.path.join(SIM_DIR, "sim_web_stub.cpp"),
    os.path.join(SIM_DIR, "sim_board_exports.cpp"),
]


def run(cmd, log_path):
    with open(log_path, "w", encoding="utf-8") as lf:
        p = subprocess.run(cmd, stdout=lf, stderr=subprocess.STDOUT)
    return p.returncode, open(log_path, encoding="utf-8").read()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src_root")
    ap.add_argument("out_dir")
    ap.add_argument("--driver", action="store_true")
    args = ap.parse_args()

    src = os.path.abspath(args.src_root)
    out = os.path.abspath(args.out_dir)
    os.makedirs(out, exist_ok=True)

    common_flags = [
        "-std=c++17", "-O1", "-g", "-fPIC",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer",
        "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-unused-variable",
        "-I" + SHIMS, "-I" + src,
    ]

    ino_wrapper = os.path.join(out, "fw_sketch_unit.cpp")
    with open(ino_wrapper, "w", encoding="utf-8") as f:
        f.write('#include "' + os.path.join(src, "LoRa_soundkorb.ino") + '"\n')

    all_sources = HARNESS_CPP + [os.path.join(src, c) for c in FW_CPP] + [ino_wrapper]

    # Build each board .so in one compiler invocation (fast link, isolated statics & globals per .so).
    # Compiling TUs to .o in parallel via make is unnecessary at 13 TUs with -O1 (~15-25s per .so);
    # do per-TU compile with deterministic object names so both .so reuse the same flag structure.
    obj_dir = os.path.join(out, "obj")
    os.makedirs(obj_dir, exist_ok=True)

    stamp_path = os.path.join(out, ".flags_stamp")
    harness_hashes = []
    hpaths = []
    for root_d, _dirs, files in os.walk(SIM_DIR):
        for fn in files:
            if fn.endswith(".h") or (root_d == SIM_DIR and fn.endswith(".cpp")):
                hpaths.append(os.path.join(root_d, fn))
    for hp in sorted(hpaths):
        with open(hp, "rb") as hf:
            harness_hashes.append(hp + ":" + hashlib.sha256(hf.read()).hexdigest()[:16])
    stamp_text = "\n".join(common_flags) + "\n" + "\n".join(harness_hashes)
    if (not os.path.exists(stamp_path)) or open(stamp_path, encoding="utf-8").read() != stamp_text:
        for fn in os.listdir(obj_dir):
            os.remove(os.path.join(obj_dir, fn))
        with open(stamp_path, "w", encoding="utf-8") as sf:
            sf.write(stamp_text)

    objs = []
    logs = []
    for idx, s in enumerate(all_sources):
        base = os.path.basename(s).replace(".cpp", "").replace(".", "_")
        o = os.path.join(obj_dir, f"{idx:02d}_{base}.o")
        depfile = o + ".d"
        cmd = ["g++"] + common_flags + ["-MMD", "-MF", depfile, "-c", s, "-o", o]
        need = True
        if os.path.exists(o) and os.path.exists(depfile):
            dep_text = open(depfile, encoding="utf-8").read().replace("\\\n", " ")
            deps = dep_text.split(":", 1)[1].split()
            o_m = os.path.getmtime(o)
            if all(os.path.exists(d) and os.path.getmtime(d) <= o_m for d in deps):
                need = False
        if need:
            rc, text = run(cmd, os.path.join(out, f"compile_{idx:02d}_{base}.log"))
            logs.append(text)
            if rc != 0:
                print(f"FAIL compiling {s}:\n{text[-6000:]}")
                return 1
        objs.append(o)

    combined_log = "\n".join(logs)
    with open(os.path.join(out, "build_warnings.log"), "w", encoding="utf-8") as f:
        f.write(combined_log)

    for role in ("a", "b"):
        so = os.path.join(out, f"libfw_{role}.so")
        cmd = ["g++", "-shared", "-fsanitize=address,undefined"] + objs + ["-o", so]
        rc, text = run(cmd, os.path.join(out, f"link_{role}.log"))
        if rc != 0:
            print(f"FAIL linking {so}:\n{text[-6000:]}")
            return 1
        print(f"built {so}")

    if args.driver:
        drv_src = os.path.join(SIM_DIR, "sim_driver.cpp")
        drv_out = os.path.join(out, "sim_driver")
        cmd = [
            "g++", "-std=c++17", "-O1", "-g",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer",
            "-Wall", "-Wextra", "-Wno-unused-parameter",
            "-I" + SIM_DIR, drv_src, "-ldl", "-o", drv_out,
        ]
        rc, text = run(cmd, os.path.join(out, "compile_driver.log"))
        if rc != 0:
            print(f"FAIL compiling driver:\n{text[-6000:]}")
            return 1
        print(f"built {drv_out}")

    warn_lines = [ln for ln in combined_log.splitlines() if "warning:" in ln]
    print(f"compile warnings: {len(warn_lines)}")
    for ln in warn_lines[:15]:
        print("  " + ln[:220])
    return 0


if __name__ == "__main__":
    sys.exit(main())
