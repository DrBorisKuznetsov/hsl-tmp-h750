"""Overlapping Allan deviation for run data: REF and T5 from the CSV of tools/soak.py --csv.

Series: REF = ratio q in ppm from 0.5; T5 = ratio q in ppm and temperature in mK.
Step tau0 is the median interval between rows; gaps (interval above 1.5 tau0) are reported,
the series is treated as uniform (acceptable for an overnight run with rare gaps).
Averaging time tau = m * tau0, m = 1, 2, 4, ... up to N/3.

python tools/allan.py test/reports/night/adc.csv [--png adev.png] [--out adev.txt]
"""
import argparse
import csv
import math
import statistics
import sys


def oadev(x, m):
    """Overlapping Allan deviation of the series of means x (step tau0) at tau = m * tau0."""
    n = len(x)
    if n < 2 * m + 1:
        return None, 0
    # cumulative sum: means over m points from differences of the running sum
    c = [0.0]
    for v in x:
        c.append(c[-1] + v)
    avg = [(c[i + m] - c[i]) / m for i in range(n - m + 1)]
    d = [avg[i + m] - avg[i] for i in range(len(avg) - m)]
    if not d:
        return None, 0
    return math.sqrt(sum(v * v for v in d) / (2 * len(d))), len(d)


def load(path):
    rows = list(csv.DictReader(open(path, encoding="utf-8")))
    t, series = [], {"REF_ppm": [], "T5_ppm": [], "T5_mK": []}
    for r in rows:
        try:
            ts = float(r["unix"])
            ref_q = float(r["ref_q"])
            t5_q = float(r["t5_q"])
        except (KeyError, ValueError):
            continue
        t.append(ts)
        series["REF_ppm"].append((ref_q / 0.5 - 1.0) * 1e6)
        series["T5_ppm"].append(t5_q * 1e6)
        try:
            series["T5_mK"].append(float(r["t5_T"]) * 1000.0)
        except ValueError:
            series["T5_mK"].append(float("nan"))
    if any(math.isnan(v) for v in series["T5_mK"]):
        series.pop("T5_mK")
    return t, series


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("csv")
    ap.add_argument("--png")
    ap.add_argument("--out")
    a = ap.parse_args()
    t, series = load(a.csv)
    if len(t) < 7:
        sys.exit(f"not enough data: {len(t)} rows")
    dt = [b - c for b, c in zip(t[1:], t[:-1])]
    tau0 = statistics.median(dt)
    gaps = sum(1 for v in dt if v > 1.5 * tau0)
    lines = [f"file {a.csv}: {len(t)} points, tau0 = {tau0:.1f} s, duration "
             f"{(t[-1] - t[0]) / 3600:.2f} h, gaps {gaps}"]
    for name, x in series.items():
        lines.append(f"{name}: mean {statistics.mean(x):.3f}, SD {statistics.stdev(x):.3f}, "
                     f"range {max(x) - min(x):.3f}")
    header = "tau, s".rjust(10) + "".join(n.rjust(14) for n in series)
    lines.append(header)
    curves = {n: [] for n in series}
    m = 1
    while m <= len(t) // 3:
        row = f"{m * tau0:10.0f}"
        for name, x in series.items():
            dev, _ = oadev(x, m)
            row += f"{dev:14.4f}" if dev is not None else " " * 14
            if dev is not None:
                curves[name].append((m * tau0, dev))
        lines.append(row)
        m *= 2
    text = "\n".join(lines)
    print(text)
    if a.out:
        open(a.out, "w", encoding="utf-8").write(text + "\n")
    if a.png:
        try:
            import matplotlib
            matplotlib.use("Agg")
            import matplotlib.pyplot as plt
        except ImportError:
            print("matplotlib is not installed: no plot")
            return
        fig, ax = plt.subplots(figsize=(7, 4.5))
        for name, pts in curves.items():
            if pts:
                ax.loglog([p[0] for p in pts], [p[1] for p in pts], marker="o", label=name)
        ax.set_xlabel("tau, s")
        ax.set_ylabel("Allan deviation (ppm or mK)")
        ax.grid(True, which="both", alpha=0.3)
        ax.legend()
        fig.tight_layout()
        fig.savefig(a.png, dpi=150)
        print(f"plot: {a.png}")


if __name__ == "__main__":
    main()
