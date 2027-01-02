#!/usr/bin/env python3
"""Convert a DashboardProbe .vcan recording to CSV (same columns as /capture.csv).

.vcan = concatenation of 24-byte little-endian records from vw_golf_dash:
    u32 seq, u32 time_ms, u32 id, u8 len, u8 flags, u8 data[8], pad[2]
    flags: bit0 = extended, bit1 = RTR

Usage:
    python tools/vcan_to_csv.py rec-20270103-081500.vcan > rec.csv
    python tools/vcan_to_csv.py rec.vcan -o rec.csv
"""
import argparse
import sys

REC = 24


def convert(path, out):
    buf = open(path, "rb").read()
    n = len(buf) // REC
    out.write("seq,time_ms,id,ext,rtr,len,data,note\r\n")
    for i in range(n):
        o = i * REC
        seq = int.from_bytes(buf[o:o + 4], "little")
        ms = int.from_bytes(buf[o + 4:o + 8], "little")
        cid = int.from_bytes(buf[o + 8:o + 12], "little")
        dlc = buf[o + 12]
        flags = buf[o + 13]
        data = buf[o + 14:o + 14 + min(dlc, 8)]
        out.write("%d,%d,%d,%d,%d,%d,%s,\r\n" % (
            seq, ms, cid, 1 if flags & 1 else 0, 1 if flags & 2 else 0,
            dlc, data.hex().upper()))
    if len(buf) % REC:
        print("warning: %d trailing bytes ignored" % (len(buf) % REC), file=sys.stderr)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("vcan")
    ap.add_argument("-o", "--output", default=None)
    args = ap.parse_args()
    if args.output:
        with open(args.output, "w", encoding="utf-8", newline="") as f:
            convert(args.vcan, f)
    else:
        try:
            sys.stdout.reconfigure(encoding="utf-8")
        except Exception:
            pass
        convert(args.vcan, sys.stdout)


if __name__ == "__main__":
    main()
