"""Опорная таблица NTC для модульных тестов: tests/host/ntc_reference.h.

Модель BETA (R25 = 100 кОм, B = 3950 K), делитель R_top = 100 кОм от VREF+ к узлу, NTC к AGND.
Для каждой температуры -20..+80 °C с шагом 0,5 °C: R = R25*exp(B*(1/T - 1/T25)),
q = R / (R_top + R). Вычисления на Python с decimal (40 значащих цифр), независимо от C.

python tests/host/gen_ntc_reference.py
"""
from decimal import Decimal, getcontext
from pathlib import Path

getcontext().prec = 40

R25 = Decimal(100000)
B = Decimal(3950)
RTOP = Decimal(100000)
T0 = Decimal("273.15")
T25 = Decimal("298.15")


def main():
    rows = []
    t10 = -200
    while t10 <= 800:
        t = Decimal(t10) / 10
        r = R25 * (B * (1 / (t + T0) - 1 / T25)).exp()
        q = r / (RTOP + r)
        rows.append((t, r, q))
        t10 += 5
    out = Path(__file__).with_name("ntc_reference.h")
    lines = [
        "/* Сгенерировано tests/host/gen_ntc_reference.py — не править вручную. */",
        "/* BETA: R25 = 100000 Ом, B = 3950 K; делитель R_top = 100000 Ом. */",
        "#ifndef NTC_REFERENCE_H",
        "#define NTC_REFERENCE_H",
        "",
        "typedef struct { double t_c, r_ohm, q; } ntc_ref_t;",
        "",
        "static const ntc_ref_t ntc_ref[] = {",
    ]
    for t, r, q in rows:
        lines.append(f"  {{ {float(t):.1f}, {r:.12E}, {q:.17E} }},")
    lines += ["};", "", "#define NTC_REF_N (sizeof(ntc_ref) / sizeof(ntc_ref[0]))", "",
              "#endif /* NTC_REFERENCE_H */", ""]
    out.write_text("\n".join(lines), encoding="utf-8")
    print(f"{out}: {len(rows)} точек")


if __name__ == "__main__":
    main()
