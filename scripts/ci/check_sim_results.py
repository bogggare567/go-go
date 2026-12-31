#!/usr/bin/env python3
"""Check invariants of docs/tests/sim/run_sim.py JSON output for CI gating."""
import json
import sys


def main():
    path = sys.argv[1]
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    side = data.get("after", data)
    totals = side.get("verificationTotals", {})
    errors = []

    if totals.get("processesNonZeroExit") != 0:
        errors.append(f"processesNonZeroExit={totals.get('processesNonZeroExit')}")
    if totals.get("sanitizerErrorLines") != 0 or totals.get("sanitizerClean") is not True:
        errors.append(f"sanitizerErrors={totals.get('sanitizerErrorLines')} clean={totals.get('sanitizerClean')}")
    if totals.get("allOscPythonVerified") is not True:
        errors.append("allOscPythonVerified is not true")

    oled = side.get("oledLayout", {})
    if oled.get("screensWithAnyDefect") != 0 or oled.get("missingGlyphCount") != 0:
        errors.append(f"oledDefects screens={oled.get('screensWithAnyDefect')} missingGlyph={oled.get('missingGlyphCount')}")

    ll = side.get("loraLoss", {})
    for grp in ("independent", "burst"):
        for rate, v in ll.get(grp, {}).items():
            if v.get("duplicatePct") != 0 or v.get("extraDuplicateCommands") != 0:
                errors.append(f"LoRa {grp} {rate}% duplicatePct={v.get('duplicatePct')} extra={v.get('extraDuplicateCommands')}")
            if v.get("oscStrictInvalidOnB") != 0:
                errors.append(f"LoRa {grp} {rate}% oscStrictInvalidOnB={v.get('oscStrictInvalidOnB')}")

    b = side.get("button", {})
    print(
        "sim-check summary:",
        f"button false={b.get('falseCommands')} double={b.get('doubleCommands')} missed={b.get('missedPresses')}",
        f"lora15 del={ll.get('deliveryPctAt15Loss')} burst15 del={ll.get('burstDeliveryPctAt15Loss')}",
        f"oledDefects={oled.get('screensWithAnyDefect')}",
        f"sanitizerClean={totals.get('sanitizerClean')}",
    )
    if errors:
        for e in errors:
            print(f"SIM_CHECK_FAILED: {e}")
        sys.exit(1)
    print("SIM_CHECK_OK")


if __name__ == "__main__":
    main()
