"""Summary of a tools/soak.py overnight run: link from the log, Hampel spikes per hour from the CSV.

Log: totals lines "...: commands= ok= errors= reopens= reconnects= PORT_LOST=" (hourly and
overall) and error lines. CSV: the ref_spikes/t5_spikes counters accumulate since firmware start;
the hourly increase is taken (a counter reset, e.g. after a restart, is handled: increase from 0).

python tools/soak_summary.py --log test/reports/0.9.1/soak_night.log --csv test/reports/0.9.1/adc.csv
"""
import argparse
import csv
import re
import statistics
from collections import OrderedDict


def log_summary(path):
    totals, errors = [], []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if "PORT_LOST=" in line:
                totals.append(line)
            elif "error" in line.lower() or "PORT_LOST" in line:
                errors.append(line)
    return totals, errors


def spikes_per_hour(path):
    hours = OrderedDict()
    prev = {}
    rows = 0
    q = {"ref": [], "t5": []}
    with open(path, encoding="utf-8") as f:
        for r in csv.DictReader(f):
            rows += 1
            hour = r["time"][:13]                 # «YYYY-MM-DD HH»
            h = hours.setdefault(hour, {"ref": 0, "t5": 0, "rows": 0})
            h["rows"] += 1
            for ch in ("ref", "t5"):
                v = r.get(f"{ch}_spikes", "")
                if not v:
                    continue
                v = int(v)
                p = prev.get(ch)
                if p is not None:
                    h[ch] += v - p if v >= p else v
                prev[ch] = v
                try:
                    q[ch].append(float(r[f"{ch}_q"]))
                except (KeyError, ValueError):
                    pass
    return hours, rows, q


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--log")
    ap.add_argument("--csv")
    a = ap.parse_args()
    if a.log:
        totals, errors = log_summary(a.log)
        print("## Link")
        for t in totals:
            print(t)
        print(f"lines with errors: {len(errors)}")
        for e in errors[:20]:
            print("  " + e)
    if a.csv:
        hours, rows, q = spikes_per_hour(a.csv)
        print(f"\n## Hampel spikes per hour ({rows} rows)")
        print("hour           rows   REF  T5")
        tot = {"ref": 0, "t5": 0}
        for hour, h in hours.items():
            print(f"{hour}  {h['rows']:5d} {h['ref']:4d} {h['t5']:4d}")
            tot["ref"] += h["ref"]
            tot["t5"] += h["t5"]
        n = max(len(hours), 1)
        print(f"total REF {tot['ref']} ({tot['ref'] / n:.1f}/h), T5 {tot['t5']} ({tot['t5'] / n:.1f}/h)")
        for ch in ("ref", "t5"):
            if len(q[ch]) > 2:
                print(f"{ch.upper()} q: mean {statistics.mean(q[ch]):.7f}, "
                      f"SD {statistics.stdev(q[ch]) * 1e6:.2f} ppm")


if __name__ == "__main__":
    main()
