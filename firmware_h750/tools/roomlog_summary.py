"""Сводка по файлам tools/roomlog.py: по суткам мин/макс/среднее каждого канала и пропуски.

Пропуск — интервал между соседними строками больше 2,5 номинальных (--interval).
python tools/roomlog_summary.py [--dir ~/roomlog] [--interval 10]
"""
import argparse
import csv
import glob
import os
import statistics

CHANNELS = ["T1", "T2", "T3", "T4", "T5", "REF_q", "DS1", "DHT_T", "DHT_RH", "tmcu"]


def summarize(path, interval):
    with open(path, encoding="utf-8") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        return f"{os.path.basename(path)}: пусто"
    ts = [float(r["unix"]) for r in rows]
    gaps = [(b - a) for a, b in zip(ts, ts[1:]) if b - a > 2.5 * interval]
    out = [f"{os.path.basename(path)}: строк {len(rows)}, {rows[0]['local'][11:19]}–{rows[-1]['local'][11:19]}, "
           f"пропусков {len(gaps)} (всего {sum(gaps):.0f} с)"]
    for ch in CHANNELS:
        v = [float(r[ch]) for r in rows if r.get(ch, "") not in ("", None)]
        if not v:
            continue
        nd = 7 if ch == "REF_q" else 3
        sd = statistics.pstdev(v)
        out.append(f"  {ch:7s} n={len(v):6d}  min={min(v):.{nd}f}  max={max(v):.{nd}f}  "
                   f"mean={statistics.fmean(v):.{nd}f}  sd={sd:.{nd}f}")
    out.append(f"  прошивка: {', '.join(sorted({r['fw'] for r in rows}))}; RESET: "
               f"{', '.join(sorted({r['reset'] for r in rows}))}")
    return "\n".join(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--dir", default="~/roomlog")
    ap.add_argument("--interval", type=float, default=10.0)
    a = ap.parse_args()
    d = os.path.expanduser(a.dir)
    files = sorted(glob.glob(os.path.join(d, "roomlog_*.csv")))
    if not files:
        print(f"нет файлов в {d}")
        return 1
    for p in files:
        print(summarize(p, a.interval))
    ev = os.path.join(d, "roomlog_events.log")
    if os.path.exists(ev):
        with open(ev, encoding="utf-8") as f:
            lines = f.read().splitlines()
        kinds = {}
        for l in lines:
            k = l.split(" ", 2)[1] if " " in l else l
            kinds[k] = kinds.get(k, 0) + 1
        print("события: " + ", ".join(f"{k} {n}" for k, n in sorted(kinds.items())))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
