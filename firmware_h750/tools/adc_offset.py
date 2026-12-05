"""ADC offset correction for the average input current (model from the SPP experiment, 2026-12-04).

Each conversion recharges the ADC sampling capacitor (C ~ 4 pF) from the level q_r·VREF to
the input; the average current f·C·(V - q_r·VREF) flows through the source resistance and shifts
the ratio:   q_meas = q - f·C·Rth·(q - q_r),
where f = conversions per second within the channel window (SPP · mains frequency · OVS),
Rth = source resistance at the pin: the RTOP / lower leg divider by Thevenin
(RTOP·R_low/(RTOP+R_low) = RTOP·q) plus the 1 kOhm series filter resistor.
Parameters from the SPP experiment: C = 4.0 pF, q_r = 0.196 (they reconcile REF and the free channels; on T5 at a single
SPP the model cannot be checked: a fixed resistor at the input is needed).

Reprocessing of a tools/roomlog.py file: <name>_corr.csv with new columns is written next to the source
(the source is not modified) and the size of the correction is printed.
python tools/adc_offset.py ~/roomlog/roomlog_2026-12-04.csv [--spp 128 --line 50 --ovs 1]
"""
import argparse
import csv
import math
import os
import statistics

T0 = 273.15
T25 = 298.15
R_SER = 1000.0


def corr_q(q_meas, f_conv, c_s=4.0e-12, q_r=0.196, r_top=100000.0, r_ser=R_SER):
    """Corrected q from the measured one (four iterations; model in the module docstring)."""
    if not (0.0 < q_meas < 1.0):
        return q_meas
    q = q_meas
    for _ in range(4):
        k = f_conv * c_s * (r_top * q + r_ser)
        q = q_meas + k * (q - q_r)
    return q


def ntc_t_from_q(q, r_top, r25, beta):
    r = r_top * q / (1.0 - q)
    return 1.0 / (1.0 / T25 + math.log(r / r25) / beta) - T0


def ntc_q_from_t(t_c, r_top, r25, beta):
    r = r25 * math.exp(beta * (1.0 / (t_c + T0) - 1.0 / T25))
    return r / (r + r_top)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("csv")
    ap.add_argument("--spp", type=float, default=128)
    ap.add_argument("--line", type=float, default=50)
    ap.add_argument("--ovs", type=float, default=1)
    ap.add_argument("--cs", type=float, default=4.0, help="pF")
    ap.add_argument("--qr", type=float, default=0.196)
    ap.add_argument("--rtop", type=float, default=100000.0, help="RTOP of the NTC channels and REF")
    ap.add_argument("--r25", type=float, default=100000.0)
    ap.add_argument("--beta", type=float, default=3950.0)
    a = ap.parse_args()
    f = a.spp * a.line * a.ovs
    cs = a.cs * 1e-12
    with open(a.csv, encoding="utf-8") as fi:
        rows = list(csv.DictReader(fi))
    if not rows:
        print("empty file")
        return 1
    ntc = [c for c in ("T1", "T2", "T3", "T4", "T5") if any(r.get(c) for r in rows)]
    extra = []
    for c in ntc:
        extra += [c + "_corr", "dq_" + c]
    extra += ["REF_q_corr", "dq_REF"]
    out_path = os.path.splitext(a.csv)[0] + "_corr.csv"
    dt = {c: [] for c in ntc}
    dq = {c: [] for c in ntc + ["REF"]}
    with open(out_path, "w", encoding="utf-8", newline="") as fo:
        w = csv.DictWriter(fo, fieldnames=list(rows[0].keys()) + extra)
        w.writeheader()
        for r in rows:
            for c in ntc:
                r[c + "_corr"] = r["dq_" + c] = ""
                if r.get(c):
                    t = float(r[c])
                    q = ntc_q_from_t(t, a.rtop, a.r25, a.beta)
                    qc = corr_q(q, f, cs, a.qr, a.rtop)
                    tc = t + ntc_t_from_q(qc, a.rtop, a.r25, a.beta) - ntc_t_from_q(q, a.rtop, a.r25, a.beta)
                    r[c + "_corr"] = f"{tc:.4f}"
                    r["dq_" + c] = f"{qc - q:.7f}"
                    dt[c].append(tc - t)
                    dq[c].append(qc - q)
            r["REF_q_corr"] = r["dq_REF"] = ""
            if r.get("REF_q"):
                q = float(r["REF_q"])
                qc = corr_q(q, f, cs, a.qr, a.rtop)
                r["REF_q_corr"] = f"{qc:.7f}"
                r["dq_REF"] = f"{qc - q:.7f}"
                dq["REF"].append(qc - q)
            w.writerow(r)
    print(f"{out_path}: {len(rows)} rows; f = {f:.0f} conversions/s, C = {a.cs} pF, q_r = {a.qr}")
    for c in ntc:
        if dt[c]:
            print(f"  {c}: dq = {statistics.fmean(dq[c]):+.2e} ({min(dq[c]):+.2e}..{max(dq[c]):+.2e}), "
                  f"dT = {statistics.fmean(dt[c]):+.4f} C ({min(dt[c]):+.4f}..{max(dt[c]):+.4f})")
    if dq["REF"]:
        refc = [float(r["REF_q_corr"]) for r in rows if r.get("REF_q_corr")]
        ref = [float(r["REF_q"]) for r in rows if r.get("REF_q")]
        print(f"  REF: dq = {statistics.fmean(dq['REF']):+.2e}; q {statistics.fmean(ref):.7f} -> "
              f"{statistics.fmean(refc):.7f} ({(statistics.fmean(refc) / 0.5 - 1) * 1e6:+.0f} ppm from 0.5)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
