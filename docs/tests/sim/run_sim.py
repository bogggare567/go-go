#!/usr/bin/env python3
"""End-to-end host simulation runner for GO-GO firmware (production .ino/.cpp under ASan/UBSan).

Examples:
  python3 docs/tests/sim/run_sim.py --src . --work /tmp/gogo-sim-single
  python3 docs/tests/sim/run_sim.py --src . --baseline /tmp/go-go-baseline-src --work /tmp/gogo-sim-pair

All build outputs, .so modules, driver binaries, raw logs and JSON summaries are written ONLY
to <work> (outside the repository). No firmware files are modified by this script.
"""
import argparse
import json
import math
import os
import pathlib
import subprocess
import time

SIM_DIR = pathlib.Path(__file__).resolve().parent


def run_cmd(cmd, cwd=None, env=None, timeout=240):
    t0 = time.time()
    p = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True, timeout=timeout)
    wall = round(time.time() - t0, 3)
    return p.returncode, p.stdout, p.stderr, wall


def build_tree(src_root, out_dir, want_driver):
    out_dir.mkdir(parents=True, exist_ok=True)
    cmd = ["python3", str(SIM_DIR / "build_sim.py"), str(src_root), str(out_dir)]
    if want_driver:
        cmd.append("--driver")
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=240)
    (out_dir / "build_stdout.log").write_text(p.stdout + "\n" + p.stderr, encoding="utf-8")
    if p.returncode != 0:
        raise SystemExit(f"build_sim failed for {src_root}:\n{p.stdout[-3000:]}\n{p.stderr[-2000:]}")


def parse_osc_strict(data: bytes):
    if len(data) < 8 or len(data) > 65535:
        return None
    nul1 = data.find(b"\x00")
    if nul1 < 2 or data[0:1] != b"/":
        return None
    for c in data[:nul1]:
        if c < 0x20 or c > 0x7E:
            return None
    o1 = (nul1 + 1 + 3) & ~3
    if o1 > len(data) or any(data[nul1:o1]):
        return None
    nul2 = data.find(b"\x00", o1)
    if nul2 < 0 or data[o1:o1 + 1] != b",":
        return None
    o2 = o1 + ((nul2 - o1 + 1 + 3) & ~3)
    if o2 > len(data) or any(data[nul2:o2]):
        return None
    tags = data[o1:nul2].decode("latin1")
    pos = o2
    for t in tags[1:]:
        if t in "if":
            if pos + 4 > len(data):
                return None
            pos += 4
        elif t == "s":
            ns = data.find(b"\x00", pos)
            if ns < 0:
                return None
            nxt = pos + ((ns - pos + 1 + 3) & ~3)
            if nxt > len(data) or any(data[ns:nxt]):
                return None
            pos = nxt
        elif t == "b":
            if pos + 4 > len(data):
                return None
            bs = int.from_bytes(data[pos:pos + 4], "big")
            pos += 4
            nxt = pos + ((bs + 3) & ~3)
            if nxt > len(data) or any(data[pos + bs:nxt]):
                return None
            pos = nxt
        else:
            return None
    if pos != len(data):
        return None
    return (data[:nul1].decode("ascii"), tags)


def verify_capture(hex_path: pathlib.Path, lora_json: dict):
    if not hex_path.exists():
        return {"captureMissing": True}
    go = pan = invalid = valid = go_expected_wire = pan_expected_wire = 0
    for ln in hex_path.read_text(encoding="utf-8").splitlines():
        if not ln.strip():
            continue
        b = bytes.fromhex(ln)
        r = parse_osc_strict(b)
        if r is None:
            invalid += 1
            continue
        valid += 1
        addr, tags = r
        exp_size = ((len(addr.encode("ascii")) + 1 + 3) & ~3) + 4  # addr padded + typetag "," padded (4 bytes)
        if addr == "/go" and tags == ",":
            go += 1
            if len(b) == exp_size:
                go_expected_wire += 1
        elif addr == "/panic" and tags == ",":
            pan += 1
            if len(b) == exp_size:
                pan_expected_wire += 1
    return {
        "captureMissing": False,
        "checkedDatagrams": valid + invalid,
        "strictValidOsc1": valid,
        "strictInvalidOsc1": invalid,
        "goCount": go,
        "panicCount": pan,
        "goExactZeroArgWireBytes": go_expected_wire,
        "panicExactZeroArgWireBytes": pan_expected_wire,
        "goWireAllExact": go == go_expected_wire,
        "panicWireAllExact": pan == pan_expected_wire,
        "matchesSimBoardGoTotal": go == lora_json.get("bTotalGoOscActions"),
        "matchesSimBoardPanicTotal": pan == lora_json.get("bTotalPanicOscActions"),
    }


def run_side(src_root, work_dir, label, drv_dir, want_driver, quick, prebuilt_dir=None):
    build_dir = prebuilt_dir if prebuilt_dir is not None else (work_dir / f"build-{label}")
    if prebuilt_dir is None:
        build_tree(src_root, build_dir, want_driver)
    # Always use the driver binary built from the SAME work_dir's branch driver source:
    driver = drv_dir / "sim_driver"
    lib_a = build_dir / "libfw_a.so"
    lib_b = build_dir / "libfw_b.so"
    out = work_dir / f"out-{label}"
    if out.exists():
        for f in out.glob("*"):
            if f.is_file():
                f.unlink()
    out.mkdir(parents=True, exist_ok=True)

    env = dict(os.environ)
    env["ASAN_OPTIONS"] = "detect_leaks=0:abort_on_error=1:quarantine_size_mb=16:thread_local_quarantine_size_kb=1024"
    env["UBSAN_OPTIONS"] = "print_stacktrace=1"

    results = {}
    run_records = []

    def run_one(scen_name, args_list, timeout=200, out_key=None):
        key = out_key or scen_name
        out_json = out / f"{key}.json"
        cmd = [str(driver), "--lib-a", str(lib_a), "--lib-b", str(lib_b),
               "--scenario", scen_name] + list(args_list) + ["--out", str(out_json)]
        rc, so, se, wall = run_cmd(cmd, env=env, timeout=timeout)
        sanitizer_lines = [ln for ln in se.splitlines() if ("AddressSanitizer" in ln or "UndefinedBehaviorSanitizer" in ln or "runtime error:" in ln)]
        rec = {"rc": rc, "wallSec": wall, "sanitizerErrors": len(sanitizer_lines), "sanitizerStderrTail": sanitizer_lines[-5:]}
        run_records.append({"name": key, **rec})
        if rc != 0 or not out_json.exists():
            results[key] = {"error": f"rc={rc}", "stderrTail": se[-1200:]}
            return
        data = json.loads(out_json.read_text(encoding="utf-8"))
        data["_run"] = rec
        results[key] = data

    b_n = 5000 if not quick else 500
    l_n = 2000 if not quick else 120
    iters = 30000 if not quick else 2000
    fseq = 2000 if not quick else 200

    run_one("button", ["--count", str(b_n)])
    run_one("menu", [])
    run_one("dedupe", [])
    run_one("rollover", [])
    run_one("rollover_search", [])
    run_one("stress", ["--iterations", str(iters)])
    run_one("fuzz", ["--sequences", str(fseq)])
    run_one("stress_web", ["--minutes", str(30 if not quick else 2), "--low-ms", "60", "--period-ms", "600"], timeout=120)
    run_one("stress_web", ["--minutes", str(30 if not quick else 2), "--low-ms", "100", "--period-ms", "650"], timeout=120, out_key="stress_web_100")
    run_one("stress_web", ["--minutes", str(10 if not quick else 1), "--low-ms", "35", "--period-ms", "365"], timeout=120, out_key="stress_web_jab35")
    oled_dir = out / "oled-frames"
    # OLED needs its own output dir path; run via run_one and pass scenario name explicitly below.
    out_json = out / "oled.json"
    rc, so, se, wall = run_cmd([str(driver), "--lib-a", str(lib_a), "--lib-b", str(lib_b),
                                "--scenario", "oled", "--oled-dir", str(oled_dir), "--out", str(out_json)], env=env, timeout=60)
    run_records.append({"name": "oled", "rc": rc, "wallSec": wall,
                        "sanitizerErrors": len([l for l in se.splitlines() if "AddressSanitizer" in l or "runtime error:" in l])})
    results["oled"] = json.loads(out_json.read_text(encoding="utf-8")) if rc == 0 and out_json.exists() else {"error": rc}
    if isinstance(results["oled"], dict):
        results["oled"]["_run"] = run_records[-1]

    for mode in ("indep", "burst"):
        for loss in (0, 5, 15, 25):
            name = f"lora-{mode}-{loss}"
            out_json = out / f"{name}.json"
            cap_path = out / f"{name}.hex"
            rc, so, se, wall = run_cmd([str(driver), "--lib-a", str(lib_a), "--lib-b", str(lib_b),
                                        "--scenario", "lora", "--loss", str(loss), "--loss-mode", mode,
                                        "--count", str(l_n), "--kind", "go", "--out", str(out_json),
                                        "--capture", str(cap_path)], env=env, timeout=180)
            san = [l for l in se.splitlines() if "AddressSanitizer" in l or "runtime error:" in l]
            run_records.append({"name": name, "rc": rc, "wallSec": wall, "sanitizerErrors": len(san)})
            if rc == 0 and out_json.exists():
                data = json.loads(out_json.read_text(encoding="utf-8"))
                data["_run"] = run_records[-1]
                data["pythonOscStrictVerification"] = verify_capture(cap_path, data)
                results[name] = data
            else:
                results[name] = {"error": f"rc={rc}", "stderrTail": se[-1000:]}

    name = "lora-panic15"
    out_json = out / f"{name}.json"
    cap_path = out / f"{name}.hex"
    rc, so, se, wall = run_cmd([str(driver), "--lib-a", str(lib_a), "--lib-b", str(lib_b),
                                "--scenario", "lora", "--loss", "15", "--loss-mode", "indep",
                                "--count", "300" if not quick else "60", "--kind", "panic", "--out", str(out_json),
                                "--capture", str(cap_path)], env=env, timeout=120)
    san = [l for l in se.splitlines() if "AddressSanitizer" in l or "runtime error:" in l]
    run_records.append({"name": name, "rc": rc, "wallSec": wall, "sanitizerErrors": len(san)})
    if rc == 0 and out_json.exists():
        data = json.loads(out_json.read_text(encoding="utf-8"))
        data["_run"] = run_records[-1]
        data["pythonOscStrictVerification"] = verify_capture(cap_path, data)
        results[name] = data
    else:
        results[name] = {"error": f"rc={rc}", "stderrTail": se[-1000:]}

    total_san = sum(r["sanitizerErrors"] for r in run_records)
    non_zero = sum(1 for r in run_records if r["rc"] != 0)
    return {
        "srcRoot": str(src_root),
        "scenarioResults": results,
        "runRecords": run_records,
        "totals": {
            "scenarioProcesses": len(run_records),
            "processesNonZeroExit": non_zero,
            "sanitizerErrorLines": total_san,
            "sanitizerClean": (non_zero == 0 and total_san == 0),
            "allOscPythonVerified": all(
                results[k].get("pythonOscStrictVerification", {}).get("strictInvalidOsc1") == 0
                and results[k].get("pythonOscStrictVerification", {}).get("goWireAllExact", True)
                and results[k].get("pythonOscStrictVerification", {}).get("panicWireAllExact", True)
                and results[k].get("pythonOscStrictVerification", {}).get("matchesSimBoardGoTotal", True)
                and results[k].get("pythonOscStrictVerification", {}).get("matchesSimBoardPanicTotal", True)
                for k in results if k.startswith("lora-") and "pythonOscStrictVerification" in results[k]
            ),
        },
        "params": {"buttonPresses": b_n, "loraGoPerRate": l_n, "stressLoopTarget": iters, "fuzzSequences": fseq},
    }


def compact_side(side):
    r = side["scenarioResults"]
    b = r["button"]
    l_ind = {str(k): r[f"lora-indep-{k}"] for k in (0, 5, 15, 25) if f"lora-indep-{k}" in r and "deliveryPct" in r[f"lora-indep-{k}"]}
    l_bur = {str(k): r[f"lora-burst-{k}"] for k in (0, 5, 15, 25) if f"lora-burst-{k}" in r and "deliveryPct" in r[f"lora-burst-{k}"]}

    def lat_sub(d):
        keys = ["attempts", "deliveredPresses", "deliveryPct", "deliveryPctExcludingScreenBlocked",
                "duplicatePct", "duplicateGivenDeliveredPct", "extraDuplicateCommands",
                "minLatencyMs", "medianLatencyMs", "p95LatencyMs", "maxLatencyMs",
                "medianLatencyFromReleaseMs", "retransmissionsTotal", "retransmissionsPerCommand",
                "commandAirCopiesTotal", "cmdCopiesDeliveredToRxFifo",
                "dropsIndependent", "dropsBurst", "dropsCollision", "dropsHalfDuplex",
                "screenBlockedAtPressCount", "overlappingWindowsCount", "bEventsOutsidePressWindows",
                "udpSocketExactMultisetMatch", "oscStrictInvalidOnB", "bTotalGoOscActions", "bTotalPanicOscActions",
                "realizedBurstDutyPct", "pythonOscStrictVerification", "pressScreenHist", "pressKind",
                "lostPresses", "duplicatePresses", "duplicatePct",
                "buttonToFirstLoraTxPacketMs", "releaseToFirstLoraTxPacketMs",
                "panicHoldThresholdToFirstLoraTxPacketMs", "pendingLeftAtEnd"]
        out = {k: d[k] for k in keys if k in d}
        sent_bursts = (d.get("commandAirCopiesTotal", 0) - d.get("retransmissionsTotal", 0)) / 3.0
        out["commandTxBurstsSent"] = sent_bursts
        if sent_bursts > 0:
            acted = d.get("bTotalPanicOscActions") if d.get("pressKind") == "panic" else d.get("bTotalGoOscActions")
            if acted is None:
                acted = d.get("deliveredPresses", 0)
            out["deliveryGivenCommandTxPct"] = round(100.0 * acted / sent_bursts, 3)
        return out

    by_ind15 = l_ind.get("15", {})
    by_ind15_del = by_ind15.get("deliveryPct", 0)
    by_ind15_dup = by_ind15.get("duplicatePct", 0)

    oled_sum = {k: v for k, v in r.get("oled", {}).items() if k not in ("screens", "framesDir")} if "oled" in r else {}

    btn_keys = ["physicalPresses", "expectedGoPresses", "expectedPanicPresses", "falseCommands",
                "falseCommandTrials", "missedPresses", "missedGo", "missedPanics", "doubleCommands",
                "extraRepeatedCommandEvents", "panicsWithExtraGo", "falsePanicOnGo", "menuInsteadOfCommand",
                "cleanControlTrials", "cleanControlFalseTrials", "cleanControlMissed",
                "bounceExtraTogglesInjected", "cleanPanicTriggerMedianOverrunAfter1400Ms",
                "cleanShortGoLatencyMedianMs", "cleanGoLatencyFromReleaseMs", "cleanShortButtonToOscPacketMs",
                "releaseToOscPacketMs", "cleanShortReleaseToOscPacketMs", "cleanGoLatencyFromPressStart",
                "cleanGoLatencyFromReleaseMs", "byCategory"]
    btn_out = {k: b[k] for k in btn_keys if k in b}

    roll = r.get("rollover", {})
    roll_out = dict(roll)
    rs = r.get("rollover_search", {})
    roll_out["gridSearchPart"] = rs

    return {
        "button": btn_out,
        "menu": {k: v for k, v in r.get("menu", {}).items() if k != "_run"},
        "dedupeProtocol": r.get("dedupe", {}),
        "loraLoss": {
            "lossRatesPct": [0, 5, 15, 25],
            "deliveryPctAt15Loss": by_ind15_del,
            "duplicatePctAt15Loss": by_ind15_dup,
            "medianLatencyMs": by_ind15.get("medianLatencyMs", 0),
            "p95LatencyMs": by_ind15.get("p95LatencyMs", 0),
            "maxLatencyMs": by_ind15.get("maxLatencyMs", 0),
            "minLatencyMs": by_ind15.get("minLatencyMs", 0),
            "retransmissionsTotalAt15": by_ind15.get("retransmissionsTotal", 0),
            "burstDeliveryPctAt15Loss": l_bur.get("15", {}).get("deliveryPct", 0),
            "burstDuplicatePctAt15Loss": l_bur.get("15", {}).get("duplicatePct", 0),
            "independent": {k: lat_sub(v) for k, v in l_ind.items()},
            "burst": {k: lat_sub(v) for k, v in l_bur.items()},
            "panic15Indep": lat_sub(r.get("lora-panic15", {})) if "lora-panic15" in r else {},
        },
        "rollover": roll_out,
        "stress": r.get("stress", {}),
        "stressWeb": r.get("stress_web", {}),
        "stressWeb100": r.get("stress_web_100", {}),
        "stressWebJab35": r.get("stress_web_jab35", {}),
        "fuzz": r.get("fuzz", {}),
        "oledLayout": oled_sum,
        "verificationTotals": side["totals"],
        "params": side["params"],
    }


def run_mixed_interop(before_dir, after_dir, driver, work_dir, quick):
    """Cross-version LoRa pairs: deployed v16.20 gateway vs candidate remote and vice versa."""
    out = work_dir / "out-mixed"
    out.mkdir(parents=True, exist_ok=True)
    env = dict(os.environ)
    env["ASAN_OPTIONS"] = "detect_leaks=0:abort_on_error=1:quarantine_size_mb=16:thread_local_quarantine_size_kb=1024"
    env["UBSAN_OPTIONS"] = "print_stacktrace=1"
    combos = {
        "oldTx_newRx": (before_dir / "libfw_a.so", after_dir / "libfw_b.so"),
        "newTx_oldRx": (after_dir / "libfw_a.so", before_dir / "libfw_b.so"),
    }
    cases = [(m, l, "go") for m in ("indep", "burst") for l in (0, 5, 15, 25)]
    cases.append(("indep", 15, "panic"))
    res = {}
    san_total = 0
    rc_bad = 0
    for cname, (la, lb) in combos.items():
        res[cname] = {}
        for mode, loss, kind in cases:
            tag = f"{cname}-{kind}-{mode}-{loss}"
            oj = out / f"{tag}.json"
            cap = out / f"{tag}.hex"
            n = (300 if not quick else 60) if kind == "panic" else (1500 if not quick else 120)
            cmd = [str(driver), "--lib-a", str(la), "--lib-b", str(lb), "--scenario", "lora",
                   "--loss", str(loss), "--loss-mode", mode, "--count", str(n), "--kind", kind,
                   "--out", str(oj), "--capture", str(cap)]
            rc, so, se, wall = run_cmd(cmd, env=env, timeout=180)
            san = [l for l in se.splitlines() if "AddressSanitizer" in l or "runtime error:" in l]
            san_total += len(san)
            if rc != 0:
                rc_bad += 1
            entry = {"rc": rc, "sanitizerErrors": len(san)}
            if rc == 0 and oj.exists():
                d = json.loads(oj.read_text(encoding="utf-8"))
                ver = verify_capture(cap, d)
                b_first = d.get("buttonToFirstLoraTxPacketMs", {})
                r_first = d.get("releaseToFirstLoraTxPacketMs", {})
                entry.update({
                    "attempts": d.get("attempts"),
                    "deliveredPresses": d.get("deliveredPresses"),
                    "deliveryPct": d.get("deliveryPct"),
                    "lostPresses": d.get("lostPresses"),
                    "duplicatePresses": d.get("duplicatePresses"),
                    "duplicatePct": d.get("duplicatePct"),
                    "extraDuplicateCommands": d.get("extraDuplicateCommands"),
                    "bTotalGoOscActions": d.get("bTotalGoOscActions"),
                    "bTotalPanicOscActions": d.get("bTotalPanicOscActions"),
                    "falsePanicOnGo": (d.get("bTotalPanicOscActions", 0) if kind == "go" else 0),
                    "goActionsVsDeliveredDelta": (d.get("bTotalGoOscActions", 0) - d.get("deliveredPresses", 0) if kind == "go" else 0),
                    "retransmissionsTotal": d.get("retransmissionsTotal"),
                    "medianLatencyMs": d.get("medianLatencyMs"),
                    "p95LatencyMs": d.get("p95LatencyMs"),
                    "maxLatencyMs": d.get("maxLatencyMs"),
                    "buttonToFirstLoraTxPacketMs": b_first,
                    "releaseToFirstLoraTxPacketMs": r_first,
                    "pendingLeftAtEnd": d.get("pendingLeftAtEnd"),
                    "oscStrictInvalidOnB": d.get("oscStrictInvalidOnB"),
                    "pythonOscStrictInvalid": ver.get("strictInvalidOsc1"),
                    "pythonWireExact": bool(ver.get("goWireAllExact", True) and ver.get("panicWireAllExact", True)),
                })
            res[cname][f"{kind}-{mode}-{loss}"] = entry
    return {
        "combos": res,
        "totals": {
            "runs": len(combos) * len(cases),
            "nonZeroRc": rc_bad,
            "sanitizerErrorLines": san_total,
            "sanitizerClean": rc_bad == 0 and san_total == 0,
        },
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True, help="source tree of branch firmware")
    ap.add_argument("--baseline", default="", help="optional baseline source tree (v16.20 6c7e802)")
    ap.add_argument("--work", required=True, help="external work dir under /tmp")
    ap.add_argument("--quick", action="store_true", help="smaller smoke sample sizes (self-test)")
    args = ap.parse_args()

    work = pathlib.Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)

    branch_dir = work / "driver-build"
    build_tree(args.src, branch_dir, want_driver=True)
    # One driver binary for every run, copied to separate role build dirs by run_side via path.
    pair = {"generatedBy": "docs/tests/sim/run_sim.py", "quick": args.quick}
    if args.baseline:
        pair["before"] = compact_side(run_side(pathlib.Path(args.baseline).resolve(), work, "before", branch_dir, False, args.quick))
        pair["after"] = compact_side(run_side(pathlib.Path(args.src).resolve(), work, "after", branch_dir, False, args.quick, prebuilt_dir=branch_dir))
        pair["mixedInterop"] = run_mixed_interop(work / "build-before", branch_dir, branch_dir / "sim_driver", work, args.quick)
        out_file = work / "sim-pair.json"
    else:
        pair["after"] = compact_side(run_side(pathlib.Path(args.src).resolve(), work, "after", branch_dir, False, args.quick, prebuilt_dir=branch_dir))
        out_file = work / "sim-single.json"

    out_file.write_text(json.dumps(pair, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"wrote {out_file}")
    for side in ("before", "after"):
        if side in pair:
            s = pair[side]
            print(side, "totals:", s["verificationTotals"])
            print("  button false/missed:", s["button"].get("falseCommands"), s["button"].get("missedPresses"),
                  "lora15 del/dup:", s["loraLoss"]["deliveryPctAt15Loss"], s["loraLoss"]["duplicatePctAt15Loss"],
                  "burst15:", s["loraLoss"]["burstDeliveryPctAt15Loss"],
                  "oled defects:", s["oledLayout"].get("screensWithAnyDefect"))
            sw = s.get("stressWeb", {})
            print("  stressWeb 60/600 30min lost/dup/maxLat/maxAdv:",
                  sw.get("lostPresses"), sw.get("duplicatePresses"), sw.get("maxLatencyMs"), sw.get("maxSingleLoopAdvanceMs"))
    if "mixedInterop" in pair:
        print("mixedInterop totals:", pair["mixedInterop"]["totals"])


if __name__ == "__main__":
    main()
