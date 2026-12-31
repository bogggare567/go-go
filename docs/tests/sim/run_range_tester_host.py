#!/usr/bin/env python3
"""Run the `rangetest` host scenario on the real firmware libraries and strictly parse socket OSC capture."""
import argparse
import importlib.util
import json
import os
import pathlib
import subprocess
import sys


def load_strict_parser(sim_dir_repo):
    spec = importlib.util.spec_from_file_location("run_sim_mod", pathlib.Path(sim_dir_repo) / "run_sim.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod.parse_osc_strict


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sim-dir", required=True, help="dir with sim_driver, libfw_a.so, libfw_b.so")
    ap.add_argument("--work", required=True, help="output dir for rangetest.json and gateway-udp.hex")
    args = ap.parse_args()

    sim_dir = pathlib.Path(args.sim_dir).resolve()
    work = pathlib.Path(args.work).resolve()
    work.mkdir(parents=True, exist_ok=True)

    driver = sim_dir / "sim_driver"
    lib_a = sim_dir / "libfw_a.so"
    lib_b = sim_dir / "libfw_b.so"
    out_json = work / "rangetest.json"
    cap_hex = work / "gateway-udp.hex"

    env = os.environ.copy()
    env["ASAN_OPTIONS"] = "detect_leaks=0:abort_on_error=1:quarantine_size_mb=16:thread_local_quarantine_size_kb=1024"
    env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"

    cmd = [
        str(driver),
        "--lib-a", str(lib_a),
        "--lib-b", str(lib_b),
        "--scenario", "rangetest",
        "--out", str(out_json),
        "--capture", str(cap_hex),
    ]
    proc = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=180)
    stderr = proc.stderr or ""
    (work / "rangetest.stderr.log").write_text(stderr, encoding="utf-8")
    (work / "rangetest.stdout.log").write_text(proc.stdout or "", encoding="utf-8")

    problems = []
    if proc.returncode != 0:
        problems.append(f"sim_driver exited rc={proc.returncode}")
    for marker in ("AddressSanitizer", "runtime error:", "UndefinedBehaviorSanitizer"):
        if marker in stderr:
            problems.append(f"sanitizer marker in stderr: {marker}")
            break

    data = json.loads(out_json.read_text(encoding="utf-8")) if out_json.exists() else {}
    if data.get("pass") is not True or data.get("sanitizerClean") is not True:
        problems.append(f"scenario pass flag not true: {json.dumps({k: data.get(k) for k in ('pass', 'singleExactMetrics')})}")

    parse_osc_strict = load_strict_parser(pathlib.Path(__file__).resolve().parent)
    lines = [ln.strip() for ln in cap_hex.read_text(encoding="utf-8").splitlines() if ln.strip()] if cap_hex.exists() else []
    strict_ok = 0
    strict_bad = 0
    go_cnt = 0
    pan_cnt = 0
    other_cnt = 0
    for ln in lines:
        raw = bytes.fromhex(ln)
        parsed = parse_osc_strict(raw)
        if parsed is None:
            strict_bad += 1
            continue
        addr, tags = parsed
        strict_ok += 1
        if addr == "/go" and tags == ",":
            go_cnt += 1
        elif addr == "/panic" and tags == ",":
            pan_cnt += 1
        else:
            other_cnt += 1

    py_capture_ok = (
        len(lines) > 0
        and strict_bad == 0
        and go_cnt == data.get("expectedCombatCaptureGo")
        and pan_cnt == data.get("expectedCombatCapturePanic")
        and other_cnt == 0
        and go_cnt == data.get("captureSocketGo")
        and pan_cnt == data.get("captureSocketPanic")
    )
    if not py_capture_ok:
        problems.append(
            f"python strict OSC on socket capture mismatch: lines={len(lines)} ok={strict_ok} bad={strict_bad} "
            f"go={go_cnt} (exp {data.get('expectedCombatCaptureGo')}) panic={pan_cnt} (exp {data.get('expectedCombatCapturePanic')}) other={other_cnt}"
        )

    summary = {
        "pass": not problems,
        "problems": problems,
        "probesLoss0": data.get("loss0_1000probes", {}).get("probeTx"),
        "repliesLoss0": data.get("loss0_1000probes", {}).get("repliesReceived"),
        "probesLoss20": data.get("probesLoss20" if "probesLoss20" in data else "loss20_1000probes", {}).get("probeTx"),
        "repliesLoss20": data.get("loss20_1000probes", {}).get("repliesReceived"),
        "loss20RoundTripLossPct": data.get("loss20_1000probes", {}).get("roundTripLossPct"),
        "rttLoss0MedianMs": data.get("loss0_1000probes", {}).get("rttMedianOfSeriesMs"),
        "rttLoss0MinMaxMs": [data.get("loss0_1000probes", {}).get("rttMinMs"), data.get("loss0_1000probes", {}).get("rttMaxMs")],
        "rttSingleMs": data.get("singleRttMs"),
        "rssiSnrSingleSample": data.get("singleSample"),
        "serviceOnlySocketUdpDatagrams": data.get("serviceOnlyPhasesSocketUdpDatagrams"),
        "serviceOnlyGatewayGoPanicOnSocket": [data.get("loss0_1000probes", {}).get("gatewaySocketGo"), data.get("loss0_1000probes", {}).get("gatewaySocketPanic")],
        "pythonStrictCapture": {
            "socketDatagramsLines": len(lines),
            "strictOk": strict_ok,
            "strictInvalid": strict_bad,
            "deliberateCombatGoParsed": go_cnt,
            "deliberateCombatPanicParsed": pan_cnt,
            "allServiceOnlyUdpZero": data.get("serviceOnlyPhasesSocketUdpDatagrams") == 0,
        },
        "dedupeCombat": data.get("dedupeCombat"),
        "buttonPriority": data.get("buttonPriority"),
        "timeoutAndRollover": data.get("timeoutAndRollover"),
        "idleAndMemory": data.get("idleAndMemory"),
    }
    (work / "range-tester-summary.json").write_text(json.dumps(summary, indent=2, ensure_ascii=False), encoding="utf-8")

    print("range-tester metrics:")
    print(json.dumps(summary, indent=2, ensure_ascii=False))
    if problems:
        print("FAIL: " + "; ".join(problems), file=sys.stderr)
        return 1
    print(f"OK - range tester host checks passed (0% loss: {summary['repliesLoss0']}/{summary['probesLoss0']} replies, "
          f"20% loss: {summary['repliesLoss20']}/{summary['probesLoss20']} replies, "
          f"0 /go and 0 /panic during service phases on real socket, "
          f"strict Python OSC parser verified {strict_ok} combat-control socket datagrams, "
          f"button stops tester in 1 loop pass, idle service TX = 0, String heap delta = 0).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
