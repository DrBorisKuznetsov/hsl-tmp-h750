"""Девиация Аллана (с перекрытием) для данных прогона: REF и T5 из CSV tools/soak.py --csv.

Ряды: REF — отношение q в ppm от 0,5; T5 — отношение q в ppm и температура в мК.
Шаг tau0 — медиана интервалов между строками; пропуски (интервал больше 1,5 tau0) отмечаются,
ряд считается равномерным (для ночного прогона с редкими пропусками это допустимо).
Время усреднения tau = m * tau0, m = 1, 2, 4, ... до N/3.

python tools/allan.py test/reports/night/adc.csv [--png adev.png] [--out adev.txt]
"""
import argparse
import csv
import math
import statistics
import sys


def oadev(x, m):
    """Перекрывающаяся девиация Аллана ряда средних x (шаг tau0) при tau = m * tau0."""
    n = len(x)
    if n < 2 * m + 1:
        return None, 0
    # интегральная сумма: средние по m точкам через разности накопленной суммы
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
        sys.exit(f"мало данных: {len(t)} строк")
    dt = [b - c for b, c in zip(t[1:], t[:-1])]
    tau0 = statistics.median(dt)
    gaps = sum(1 for v in dt if v > 1.5 * tau0)
    lines = [f"файл {a.csv}: {len(t)} точек, tau0 = {tau0:.1f} с, длительность "
             f"{(t[-1] - t[0]) / 3600:.2f} ч, пропусков {gaps}"]
    for name, x in series.items():
        lines.append(f"{name}: среднее {statistics.mean(x):.3f}, СКО {statistics.stdev(x):.3f}, "
                     f"размах {max(x) - min(x):.3f}")
    header = "tau, с".rjust(10) + "".join(n.rjust(14) for n in series)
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
            print("matplotlib не установлен: график не построен")
            return
        fig, ax = plt.subplots(figsize=(7, 4.5))
        for name, pts in curves.items():
            if pts:
                ax.loglog([p[0] for p in pts], [p[1] for p in pts], marker="o", label=name)
        ax.set_xlabel("tau, с")
        ax.set_ylabel("девиация Аллана (ppm или мК)")
        ax.grid(True, which="both", alpha=0.3)
        ax.legend()
        fig.tight_layout()
        fig.savefig(a.png, dpi=150)
        print(f"график: {a.png}")


if __name__ == "__main__":
    main()
