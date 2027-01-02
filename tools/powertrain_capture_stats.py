#!/usr/bin/env python3
"""Summarise a T-2Can-FD powertrain capture CSV (fw: examples/vw_golf_sniffer).

Usage:
    python tools/powertrain_capture_stats.py captures/20270102_powertrain_capture.csv

Pure standard library - no third-party packages needed.

Decodes the turn-signal status message 0x531 discovered on 2027-01-02
(see docs/POWERTRAIN_CAPTURE_20270102.md).
"""
import argparse
import csv
import statistics
import sys
from collections import defaultdict


def load(path):
    frames = []
    marks = []
    with open(path, encoding="utf-8-sig", newline="") as f:
        for row in csv.DictReader(f):
            if row.get("note"):
                marks.append((int(row["time_ms"]), row["note"]))
            elif row.get("seq"):
                frames.append((int(row["time_ms"]), int(row["id"]),
                               int(row["len"]), bytes.fromhex(row["data"])))
    return frames, marks


def id_stats(frames):
    by = defaultdict(list)
    for t, cid, dlc, data in frames:
        by[cid].append((t, dlc))
    out = []
    for cid, seq in by.items():
        ts = sorted(t for t, _ in seq)
        gaps = [b - a for a, b in zip(ts, ts[1:])]
        out.append({
            "id": cid,
            "dlc": sorted(set(d for _, d in seq))[0],
            "frames": len(seq),
            "median_ms": int(statistics.median(gaps)) if gaps else 0,
            "min_ms": min(gaps) if gaps else 0,
            "max_ms": max(gaps) if gaps else 0,
        })
    return sorted(out, key=lambda x: x["id"])


def intervals(times, flags, max_gap_ms=300):
    """Group consecutive TRUE samples into (start, end) intervals."""
    out = []
    start = last = None
    for t, on in zip(times, flags):
        if not on:
            if start is not None:
                out.append((start, last))
                start = None
            continue
        if start is None:
            start = t
        elif t - last > max_gap_ms:   # new pulse after a long gap
            out.append((start, last))
            start = t
        last = t
    if start is not None:
        out.append((start, last))
    return out


def turn_signal_report(frames, marks):
    seq = [(t, d) for t, cid, dlc, d in frames if cid == 0x531]
    if not seq:
        print("\n0x531 not present - cannot decode turn signals")
        return
    print("\n== 0x531 Blink_Status: %d frames, DLC %s, ~%d ms cycle ==" % (
        len(seq), sorted(set(len(d) for _, d in seq)),
        int(statistics.median([b[0] - a[0] for a, b in zip(seq, seq[1:])]))))
    t0 = seq[0][0]
    for name, bit in (("LEFT", 0x01), ("RIGHT", 0x02)):
        iv = intervals([t for t, _ in seq], [bool(d[1] & bit) for _, d in seq])
        if not iv:
            print("  %s: no pulses" % name)
            continue
        print("  %s: %d pulses, %d..%d ms" % (name, len(iv), iv[0][0], iv[-1][1]))
        starts = [s for s, _ in iv]
        if len(starts) > 1:
            print("      pulse period ms: %s" % (", ".join(
                str(b - a) for a, b in zip(starts, starts[1:]))))
        for s, e in iv:
            print("      ON %d .. %d  (%d ms)" % (s, e, e - s))
    if marks:
        print("  markers:")
        for t, label in marks:
            near = min(seq, key=lambda x: abs(x[0] - t))[0]
            print("      %6d  %-8s (nearest 0x531 frame %d ms away)" % (t, label, near - t))


def main():
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except Exception:
        pass
    ap = argparse.ArgumentParser()
    ap.add_argument("csv_path")
    ap.add_argument("--table", choices=("md", "csv"), default="md")
    args = ap.parse_args()
    frames, marks = load(args.csv_path)
    if not frames:
        print("no frames", file=sys.stderr)
        return 2
    t0 = min(f[0] for f in frames)
    t1 = max(f[0] for f in frames)
    print("frames: %d   unique IDs: %d   span: %.1f s (%d..%d ms)   markers: %d" % (
        len(frames), len(set(f[1] for f in frames)), (t1 - t0) / 1000.0, t0, t1, len(marks)))
    rows = id_stats(frames)
    if args.table == "csv":
        w = csv.writer(sys.stdout, lineterminator="\n")
        w.writerow(["id_hex", "id_dec", "dlc", "frames", "median_ms", "min_ms", "max_ms"])
        for r in rows:
            w.writerow(["0x%03X" % r["id"], r["id"], r["dlc"], r["frames"],
                        r["median_ms"], r["min_ms"], r["max_ms"]])
    else:
        print("| ID | DLC | 帧数 | 中位周期 ms | 最小 ms | 最大 ms |")
        print("|---|---|---:|---:|---:|---:|")
        for r in rows:
            print("| 0x%03X | %d | %d | %d | %d | %d |" % (
                r["id"], r["dlc"], r["frames"], r["median_ms"], r["min_ms"], r["max_ms"]))
    turn_signal_report(frames, marks)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
