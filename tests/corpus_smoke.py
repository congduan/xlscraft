#!/usr/bin/env python3
"""Smoke-test the Apache POI HSSF real-world .xls corpus.

The corpus lives outside the repo (see REPORT.md for the download recipe).
Point XLSCRAFT_CORPUS_DIR at the directory that holds the .xls files, or pass
it as the second argument. Skipped cleanly when the directory is absent so
upstream CI without the corpus still passes.

Usage:
    corpus_smoke.py <converter-binary> [corpus-dir]

The converter is invoked as `convert <in.xls> -o <out.xlsx>`, matching the
planned `xlscraft convert` command. Exit codes: 0 converted, 1 rejected,
anything else (signal, hang, usage error) is a crash.

Classification:
    success  converted with no warnings
    warning  converted, but the parser reported non-fatal conditions
    reject   clean error from CFB/XLS/XLSX layers
    crash    signal, timeout, or unexpected exit code

Hard gates: zero crashes, corpus >= 50 files, converted rate >= 60 %.
Rejections are enumerated per file in /tmp/xlscraft-corpus-report.md so a
human can triage them without re-running the gate.
"""
import os
import re
import signal
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

MIN_FILES = 50
MIN_CONVERTED_RATE = 0.60
TIMEOUT_SECONDS = 60
EXIT_SKIP = 77  # CTest SKIP_RETURN_CODE: corpus not downloaded
REPORT_PATH = Path("/tmp/xlscraft-corpus-report.md")

binary = Path(sys.argv[1]).resolve()
corpus = Path(
    sys.argv[2] if len(sys.argv) > 2 else os.environ.get(
        "XLSCRAFT_CORPUS_DIR", "/home/ubuntu/xlscraft-corpus/poi-hssf"))
if not corpus.is_dir():
    print(f"POI HSSF corpus not present - skipping (download to {corpus})")
    sys.exit(EXIT_SKIP)

files = sorted(corpus.glob("*.xls"))
# Defensive: verify the OLE2 signature before converting. A corpus directory
# assembled by hand can pick up a truncated or renamed non-CFB file, and the
# gate should not report that as a parser rejection. Magic bytes are used
# rather than `file(1)` text, which abbreviates the description to "CDFV2
# Microsoft Excel" for many valid workbooks.
OLE2_MAGIC = b"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1"
real = []
for f in files:
    with f.open("rb") as stream:
        if stream.read(8) == OLE2_MAGIC:
            real.append(f)
if len(real) != len(files):
    print(f"NOTE: skipped {len(files) - len(real)} non-OLE2 file(s)")
files = real
if len(files) < MIN_FILES:
    print(f"FAIL: corpus shrunk to {len(files)} files, expected >={MIN_FILES}")
    sys.exit(1)


def normalize(text):
    """Collapse volatile values so identical failure causes cluster."""
    text = re.sub(r"0x[0-9A-Fa-f]+", "0x#", text)
    text = re.sub(r"\d+", "#", text)
    return text.strip()


def classify(proc, stdout, stderr):
    if proc.returncode < 0:
        return "crash", f"signal {signal.Signals(-proc.returncode).name}"
    if proc.returncode > 2:
        return "crash", f"rc={proc.returncode}"
    if proc.returncode == 2:
        # Local I/O / usage failure: never a property of the document, so it
        # must fail the gate instead of hiding as a rejection.
        return "crash", "rc=2 " + (stderr.strip() or stdout.strip())
    warnings = [line for line in stdout.splitlines() if line.startswith("WARN ")]
    if proc.returncode == 1:
        reason = next(
            (line[len("REJECT "):] for line in stdout.splitlines()
             if line.startswith("REJECT ")),
            (stderr.strip().splitlines() or ["unknown"])[-1])
        return "reject", reason
    if warnings:
        return "warning", "; ".join(w[len("WARN "):] for w in warnings)
    return "success", ""


results = []
crash_count = 0
with tempfile.TemporaryDirectory(prefix="xlscraft-corpus-") as tmp:
    out = Path(tmp) / "out.xlsx"
    for index, path in enumerate(files, 1):
        start = time.monotonic()
        try:
            proc = subprocess.run(
                [str(binary), "convert", str(path), "-o", str(out)],
                capture_output=True, text=True, timeout=TIMEOUT_SECONDS)
            stdout, stderr = proc.stdout, proc.stderr
            status, detail = classify(proc, stdout, stderr)
        except subprocess.TimeoutExpired:
            status, detail = "crash", f"timeout >{TIMEOUT_SECONDS}s"
        elapsed = time.monotonic() - start
        if status == "crash":
            crash_count += 1
            print(f"CRASH {path.name}: {detail}")
        results.append({
            "name": path.name,
            "status": status,
            "detail": detail.strip(),
            "seconds": elapsed,
        })
        print(f"[{index:3d}/{len(files)}] {status:7s} {elapsed:6.2f}s "
              f"{path.name}")

counts = Counter(r["status"] for r in results)
converted = counts["success"] + counts["warning"]
rate = converted / len(files)

rejections = [r for r in results if r["status"] == "reject"]
clusters = Counter(normalize(r["detail"]) for r in rejections)
warning_clusters = Counter(
    normalize(w) for r in results if r["status"] == "warning"
    for w in r["detail"].split("; "))

lines = []
lines.append("# xlscraft POI HSSF corpus smoke — first baseline\n")
lines.append(f"- Corpus: `{corpus}`")
lines.append(f"- Files: {len(files)}")
lines.append(f"- Converter: `{binary}`")
lines.append(f"- Invocation: `convert <in.xls> -o <out.xlsx>`")
lines.append("")
lines.append("## Summary\n")
lines.append("| Result | Count | Share |")
lines.append("| --- | ---: | ---: |")
for key in ("success", "warning", "reject", "crash"):
    share = counts[key] / len(files) * 100
    lines.append(f"| {key} | {counts[key]} | {share:.1f}% |")
lines.append(f"| **converted (success+warning)** | **{converted}** | "
             f"**{rate * 100:.1f}%** |")
lines.append("")
lines.append("## Rejection clusters\n")
if clusters:
    lines.append("| Count | Reason |")
    lines.append("| ---: | --- |")
    for reason, count in clusters.most_common(10):
        lines.append(f"| {count} | `{reason}` |")
else:
    lines.append("None.")
lines.append("")
lines.append("## Warning clusters\n")
if warning_clusters:
    lines.append("| Count | Warning |")
    lines.append("| ---: | --- |")
    for reason, count in warning_clusters.most_common(10):
        lines.append(f"| {count} | `{reason}` |")
else:
    lines.append("None.")
lines.append("")
lines.append("## Per-file results\n")
lines.append("| File | Result | Seconds | Detail |")
lines.append("| --- | --- | ---: | --- |")
for r in results:
    detail = r["detail"].replace("|", "\\|")
    lines.append(
        f"| {r['name']} | {r['status']} | {r['seconds']:.2f} | {detail} |")
lines.append("")
REPORT_PATH.write_text("\n".join(lines), encoding="utf-8")

print()
print(f"Summary: {len(files)} files | success {counts['success']} | "
      f"warning {counts['warning']} | reject {counts['reject']} | "
      f"crash {counts['crash']}")
print(f"Converted: {converted}/{len(files)} ({rate * 100:.1f}%)")
print(f"Report: {REPORT_PATH}")

if crash_count:
    print(f"FAIL: {crash_count} crash(es) — hard gate is zero")
    sys.exit(1)
if rate < MIN_CONVERTED_RATE:
    print(f"FAIL: converted rate {rate * 100:.1f}% < "
          f"{MIN_CONVERTED_RATE * 100:.0f}%")
    sys.exit(1)
print("PASS: 0 crashes, converted rate above the floor")
