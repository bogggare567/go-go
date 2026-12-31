#!/usr/bin/env python3
"""Collect built ESP32 .bin files and write candidate manifest and summary for CI publishing."""
import argparse
import glob
import hashlib
import json
import os
import pathlib
import re
import shutil


def find_boot_app0(extra_dirs):
    candidates = []
    for d in extra_dirs:
        if not d:
            continue
        p = pathlib.Path(d) / "boot_app0.bin"
        if p.is_file():
            candidates.append(p)
    patterns = [
        os.path.expanduser("~/.arduino15/packages/Heltec-esp32/hardware/esp32/*/tools/partitions/boot_app0.bin"),
        "/opt/arduino/data/packages/Heltec-esp32/hardware/esp32/*/tools/partitions/boot_app0.bin",
    ]
    for pat in patterns:
        for hit in sorted(glob.glob(pat)):
            candidates.append(pathlib.Path(hit))
    return candidates[0] if candidates else None


def sha256_hex(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ci-out", default="ci-out")
    ap.add_argument("--raw-dir", default="")
    ap.add_argument("--build-path", default="/tmp/sketch-build-cache")
    ap.add_argument("--repo-root", default=".")
    ap.add_argument("--sha", default=os.environ.get("GITHUB_SHA", ""))
    ap.add_argument("--run-id", default=os.environ.get("GITHUB_RUN_ID", ""))
    args = ap.parse_args()

    ci_out = pathlib.Path(args.ci_out)
    raw_dir = pathlib.Path(args.raw_dir) if args.raw_dir else (ci_out / "raw-build")
    build_dir = pathlib.Path(args.build_path)
    ci_out.mkdir(parents=True, exist_ok=True)
    bins_dir = ci_out / "bins"
    if bins_dir.exists():
        shutil.rmtree(bins_dir)
    bins_dir.mkdir(parents=True, exist_ok=True)

    version = "unknown"
    cfg = pathlib.Path(args.repo_root) / "config.h"
    try:
        m = re.search(r'#define\s+GOGO_VERSION\s+"([^"]+)"', cfg.read_text(encoding="utf-8"))
        if m:
            version = m.group(1)
    except OSError:
        pass

    wanted = [
        ("LoRa_soundkorb.ino.bin", [raw_dir / "LoRa_soundkorb.ino.bin", build_dir / "LoRa_soundkorb.ino.bin"]),
        ("LoRa_soundkorb.ino.bootloader.bin", [raw_dir / "LoRa_soundkorb.ino.bootloader.bin", build_dir / "LoRa_soundkorb.ino.bootloader.bin"]),
        ("LoRa_soundkorb.ino.partitions.bin", [raw_dir / "LoRa_soundkorb.ino.partitions.bin", build_dir / "LoRa_soundkorb.ino.partitions.bin"]),
        ("boot_app0.bin", []),
    ]

    files_meta = []
    for name, paths in wanted:
        src = None
        if name == "boot_app0.bin":
            src = find_boot_app0([raw_dir, build_dir])
        else:
            for p in paths:
                if p.is_file():
                    src = p
                    break
        if src is None or not src.is_file():
            print(f"bin missing (skipped): {name}")
            continue
        dst = bins_dir / name
        shutil.copyfile(src, dst)
        size = dst.stat().st_size
        digest = sha256_hex(dst)
        files_meta.append({"file": name, "size": size, "sha256": digest})
        print(f"packed {name}: size={size} sha256={digest}")

    run_id = int(args.run_id) if str(args.run_id).isdigit() else args.run_id
    manifest = {
        "version": version,
        "candidate": True,
        "gitSha": args.sha,
        "runId": run_id,
        "files": files_meta,
    }
    (ci_out / "manifest-candidate.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    lines = [
        f"sha={args.sha}",
        f"version={version}",
        "candidate=true",
        f"runId={args.run_id}",
    ]
    logs_dir = ci_out / "logs"
    if logs_dir.is_dir():
        for p in sorted(logs_dir.glob("*.exit")):
            val = p.read_text(encoding="utf-8", errors="replace").strip()
            lines.append(f"{p.name}={val}")
    for fm in files_meta:
        lines.append(f"bin {fm['file']} size={fm['size']} sha256={fm['sha256']}")
    (ci_out / "summary.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"wrote {ci_out / 'manifest-candidate.json'} and {ci_out / 'summary.txt'} ({len(files_meta)} bins)")


if __name__ == "__main__":
    main()
