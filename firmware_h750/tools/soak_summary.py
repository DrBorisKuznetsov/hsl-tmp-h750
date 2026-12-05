"""Сводка ночного прогона tools/soak.py: связь по журналу, выбросы Хампеля по часам из CSV.

Журнал: итоговые строки «...: commands= ok= errors= reopens= reconnects= PORT_LOST=» (по часам и
общая) и строки ошибок. CSV: счётчики ref_spikes/t5_spikes накопительные с запуска прошивки —
по часам берётся прирост (сброс счётчика, например после перезапуска, учитывается: прирост с 0).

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
            elif "ошибка" in line.lower() or "error" in line.lower() or "PORT_LOST" in line:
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
        print("## Связь")
        for t in totals:
            print(t)
        print(f"строк с ошибками: {len(errors)}")
        for e in errors[:20]:
            print("  " + e)
    if a.csv:
        hours, rows, q = spikes_per_hour(a.csv)
        print(f"\n## Выбросы Хампеля по часам ({rows} строк)")
        print("час            строк  REF  T5")
        tot = {"ref": 0, "t5": 0}
        for hour, h in hours.items():
            print(f"{hour}  {h['rows']:5d} {h['ref']:4d} {h['t5']:4d}")
            tot["ref"] += h["ref"]
            tot["t5"] += h["t5"]
        n = max(len(hours), 1)
        print(f"итого REF {tot['ref']} ({tot['ref'] / n:.1f}/ч), T5 {tot['t5']} ({tot['t5'] / n:.1f}/ч)")
        for ch in ("ref", "t5"):
            if len(q[ch]) > 2:
                print(f"{ch.upper()} q: среднее {statistics.mean(q[ch]):.7f}, "
                      f"СКО {statistics.stdev(q[ch]) * 1e6:.2f} ppm")


if __name__ == "__main__":
    main()
