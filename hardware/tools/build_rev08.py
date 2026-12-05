#!/usr/bin/env python3
"""
Генератор размещения, списка соединений, KiCad PCB и карты монтажа для HSL-TMP Rev 0.8
(WeAct MiniSTM32H750VBT6 на макетной плате 120 x 80 мм, сетка 2.54 мм, 42 x 30).

Ред. 0.8 = ред. 0.7 с модулем WeAct, установленным лицом вниз (штыри гребёнок со стороны MCU):
ряды P1 и P2 зеркальны относительно ред. 0.7. Размещение остальных деталей не изменено,
переложены провода к выводам модуля.

Читает схему hardware/kicad_rev0.8_H750/thermometer.kicad_sch, сверяет все компоненты и цепи,
проверяет геометрию (коллизии отверстий, пересечения корпусов, крепёжные зоны 6x6 мм) и связность цепей,
после чего создаёт:
  - hardware/exports/rev0.8/placement_rev0.8.csv
  - hardware/exports/rev0.8/wiring_rev0.8.json
  - hardware/kicad_rev0.8_H750/thermometer.kicad_pcb
"""

from __future__ import annotations

import csv
import json
import math
import re
import uuid
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCH_PATH = ROOT / "hardware" / "kicad_rev0.8_H750" / "thermometer.kicad_sch"
PCB_PATH = ROOT / "hardware" / "kicad_rev0.8_H750" / "thermometer.kicad_pcb"
EXPORT_DIR = ROOT / "hardware" / "exports" / "rev0.8"
CSV_PATH = EXPORT_DIR / "placement_rev0.8.csv"
JSON_PATH = EXPORT_DIR / "wiring_rev0.8.json"

# Геометрия платы 120 x 80 мм и сетки 42 x 30 (шаг 2.54 мм)
BX, BY = 100.0, 100.0  # левый верхний угол платы в KiCad
W, H = 120.0, 80.0
PITCH = 2.54
NCOLS, NROWS = 42, 30
GX0 = (W - (NCOLS - 1) * PITCH) / 2.0   # 7.93 мм от левого края
GY30 = (H - (NROWS - 1) * PITCH) / 2.0  # 3.17 мм от заднего края
COLS = [chr(65 + k) for k in range(26)] + [chr(65 + k) + "'" for k in range(16)]


def parse_hole(label: str) -> tuple[int, int]:
    m = re.fullmatch(r"([A-Z]'?)(\d\d)", label)
    if not m:
        raise ValueError(f"Некорректное обозначение отверстия: {label!r}")
    c = COLS.index(m.group(1))
    r = int(m.group(2))
    if not (1 <= r <= NROWS):
        raise ValueError(f"Ряд вне диапазона 01..30: {label!r}")
    return c, r


def hole_xy(label: str) -> tuple[float, float]:
    """Координаты отверстия в мм относительно левого верхнего угла платы."""
    c, r = parse_hole(label)
    return (round(GX0 + PITCH * c, 3), round(GY30 + PITCH * (NROWS - r), 3))


def label_of(x: float, y: float) -> str:
    c = round((x - GX0) / PITCH)
    r = NROWS - round((y - GY30) / PITCH)
    exact = abs((x - GX0) / PITCH - c) < 0.08 and abs((y - GY30) / PITCH - (NROWS - r)) < 0.08
    cname = COLS[c] if 0 <= c < NCOLS else "?"
    return f"{cname}{r:02d}" + ("" if exact else "~")


# ---------- Парсинг схемы KiCad (.kicad_sch) ----------

def _parse_sexp(text: str):
    tokens = re.findall(r'\(|\)|"(?:\\.|[^"\\])*"|[^\s()"]+', text)
    stack = [[]]
    for tok in tokens:
        if tok == "(":
            lst = []
            stack[-1].append(lst)
            stack.append(lst)
        elif tok == ")":
            stack.pop()
        elif tok.startswith('"'):
            stack[-1].append(tok[1:-1])
        else:
            stack[-1].append(tok)
    if len(stack) != 1 or len(stack[0]) != 1:
        raise ValueError("Ошибка баланса скобок при разборе S-expression")
    return stack[0][0]


def _find_all(node, tag: str):
    return [x for x in node[1:] if isinstance(x, list) and x and x[0] == tag]


def _get_node(node, tag: str):
    for x in node[1:]:
        if isinstance(x, list) and x and x[0] == tag:
            return x
    return None


def load_schematic_netlist(sch_path: Path):
    """Возвращает (sch_comps, sch_nets):
    sch_comps[ref] = dict(value, fp, tstamp, dnp, lib_id)
    sch_nets[net_name] = list of (ref, pin, pin_name, dnp)
    """
    tree = _parse_sexp(sch_path.read_text(encoding="utf-8"))
    lib_syms = _get_node(tree, "lib_symbols")
    lib_pins: dict[str, dict[str, tuple[float, float, str]]] = {}
    for s in _find_all(lib_syms, "symbol"):
        lid = s[1]
        pins = {}

        def collect(n):
            for ch in n[1:]:
                if isinstance(ch, list) and ch:
                    if ch[0] == "pin":
                        at = _get_node(ch, "at")
                        num = _get_node(ch, "number")[1]
                        nam = _get_node(ch, "name")[1]
                        pins[num] = (float(at[1]), float(at[2]), nam)
                    elif ch[0] == "symbol":
                        collect(ch)

        collect(s)
        lib_pins[lid] = pins

    def xform(sx: float, sy: float, rot: float, mirror: str | None, px: float, py: float):
        if mirror == "x":
            py = -py
        elif mirror == "y":
            px = -px
        rad = math.radians(rot)
        rx = px * math.cos(rad) - py * math.sin(rad)
        ry = px * math.sin(rad) + py * math.cos(rad)
        return (round(sx + rx, 2), round(sy - ry, 2))

    parent: dict[tuple[float, float], tuple[float, float]] = {}

    def find(a):
        parent.setdefault(a, a)
        while parent[a] != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def union(a, b):
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[ra] = rb

    wires = []
    for w in _find_all(tree, "wire"):
        pts = _get_node(w, "pts")
        x1, y1 = round(float(pts[1][1]), 2), round(float(pts[1][2]), 2)
        x2, y2 = round(float(pts[2][1]), 2), round(float(pts[2][2]), 2)
        union((x1, y1), (x2, y2))
        wires.append(((x1, y1), (x2, y2)))

    pts_all = set()
    for j in _find_all(tree, "junction"):
        at = _get_node(j, "at")
        pts_all.add((round(float(at[1]), 2), round(float(at[2]), 2)))

    labels: dict[tuple[float, float], list[str]] = {}
    for tag in ("label", "global_label"):
        for lb in _find_all(tree, tag):
            at = _get_node(lb, "at")
            pt = (round(float(at[1]), 2), round(float(at[2]), 2))
            labels.setdefault(pt, []).append(lb[1])
            pts_all.add(pt)

    sch_comps = {}
    sym_pins = []
    power_pts = []
    for sym in _find_all(tree, "symbol"):
        lid = _get_node(sym, "lib_id")[1]
        at = _get_node(sym, "at")
        sx, sy = float(at[1]), float(at[2])
        rot = float(at[3]) if len(at) > 3 else 0.0
        mnode = _get_node(sym, "mirror")
        mirror = mnode[1] if mnode else None
        props = {p[1]: p[2] for p in _find_all(sym, "property")}
        ref = props.get("Reference", "")
        val = props.get("Value", "")
        dnp = any(isinstance(x, list) and x and x[0] == "dnp" and len(x) > 1 and x[1] == "yes" for x in sym[1:])
        uuid_node = _get_node(sym, "uuid")
        tstamp = uuid_node[1] if uuid_node else str(uuid.uuid4())
        if not ref.startswith("#"):
            sch_comps[ref] = dict(
                value=val,
                fp=props.get("Footprint", ""),
                tstamp=tstamp,
                dnp=dnp,
                lib_id=lid,
            )
        for pnum, (px, py, pnam) in lib_pins.get(lid, {}).items():
            pt = xform(sx, sy, rot, mirror, px, py)
            pts_all.add(pt)
            if ref.startswith("#"):
                if val != "PWR_FLAG":
                    power_pts.append((val, pt))
            else:
                sym_pins.append((ref, pnum, pnam, pt, dnp))

    for pt in pts_all:
        px, py = pt
        for (x1, y1), (x2, y2) in wires:
            if x1 == x2 == px and min(y1, y2) <= py <= max(y1, y2):
                union(pt, (x1, y1))
            elif y1 == y2 == py and min(x1, x2) <= px <= max(x1, x2):
                union(pt, (x1, y1))

    by_name: dict[str, list[tuple[float, float]]] = {}
    for pt, nms in labels.items():
        for nm in nms:
            by_name.setdefault(nm, []).append(pt)
    for val, pt in power_pts:
        by_name.setdefault(val, []).append(pt)
    for nm, pts in by_name.items():
        for p in pts[1:]:
            union(pts[0], p)

    root_name: dict[tuple[float, float], str] = {}
    for nm, pts in by_name.items():
        r = find(pts[0])
        if r not in root_name or nm in ("GND", "AGND", "+3V3", "+5V", "VREF_A"):
            root_name[r] = nm

    anon_names = {}
    sch_nets: dict[str, list[tuple[str, str, str, bool]]] = {}
    for ref, pnum, pnam, pt, dnp in sym_pins:
        r = find(pt)
        nm = root_name.get(r)
        if not nm:
            nm = anon_names.get(r)
            if not nm:
                nm = f"__anon_{len(anon_names) + 1}"
                anon_names[r] = nm
        sch_nets.setdefault(nm, []).append((ref, pnum, pnam, dnp))

    # Заменить анонимные двухточечные цепи на осмысленные имена как в rev0.5
    named_nets: dict[str, list[tuple[str, str, str, bool]]] = {}
    for nm, nodes in sch_nets.items():
        if nm.startswith("__anon_"):
            if len(nodes) == 1:
                continue  # NC (например, U3.3 или незадействованные пины U2)
            refs = {n[0] for n in nodes}
            if "D1" in refs:
                nm = "LED_PWR_A"
            elif "D2" in refs:
                nm = "LED_MEAS_A"
            else:
                raise ValueError(f"Неопознанная безымянная цепь: {nodes}")
        named_nets[nm] = nodes

    return sch_comps, named_nets


# ---------- Размещение компонентов на макетной плате ----------

def build_placement(sch_comps: dict, sch_nets: dict):
    """Формирует словарь pad_map[(ref, pad)] -> dict и список comps."""
    pin_net: dict[tuple[str, str], str] = {}
    for net, nodes in sch_nets.items():
        for ref, pin, _pnam, _dnp in nodes:
            pin_net[(ref, pin)] = net

    comps_out = []
    pads: dict[tuple[str, str], dict] = {}

    def add_comp(ref: str, value: str, pad_holes: list[tuple[str, str]], box: list[float], dnp: bool = False):
        plist = []
        for pnum, h in pad_holes:
            x, y = hole_xy(h)
            net = pin_net.get((ref, pnum), "")
            d = dict(ref=ref, pad=pnum, hole=h, x=x, y=y, net=net, dnp=dnp)
            pads[(ref, pnum)] = d
            plist.append(d)
        comps_out.append(dict(
            ref=ref,
            value=value,
            box=[round(v, 2) for v in box],
            dnp=dnp,
            pads=[[q["pad"], q["x"], q["y"], q["hole"], q["net"]] for q in plist],
        ))

    def box_from_pads(pad_holes: list[tuple[str, str]], m_left: float, m_top: float, m_right: float, m_bot: float):
        xs = [hole_xy(h)[0] for _, h in pad_holes]
        ys = [hole_xy(h)[1] for _, h in pad_holes]
        return [min(xs) - m_left, min(ys) - m_top, max(xs) + m_right, max(ys) + m_bot]

    # --- U2: WeAct MiniSTM32H750VBT6, установлен ЛИЦОМ ВНИЗ (ред. 0.8):
    #     ряды зеркальны ред. 0.7 — P1 справа (нечётные S, чётные R), P2 слева (нечётные E, чётные D),
    #     ряды 07..28 без изменений, USB-C по-прежнему к задней стенке (ряд 30).
    u2_pads = []
    for k in range(1, 45):
        r = 7 + (k - 1) // 2
        c = "S" if (k % 2 == 1) else "R"
        u2_pads.append((f"P1-{k}", f"{c}{r:02d}"))
    for k in range(1, 45):
        r = 7 + (k - 1) // 2
        c = "E" if (k % 2 == 1) else "D"
        u2_pads.append((f"P2-{k}", f"{c}{r:02d}"))

    # Габарит платы WeAct 40.64 x 66.88 мм (контур симметричен, при зеркалировании не меняется)
    x_d, y_28 = hole_xy("D28")
    weact_x0 = x_d - 1.27            # 14.28 мм
    weact_y0 = y_28 - 6.77           # 1.48 мм (USB-C к заднему краю)
    weact_box = [weact_x0, weact_y0, weact_x0 + 40.64, weact_y0 + 66.88]
    add_comp("U2", "WeAct_H750", u2_pads, weact_box, dnp=False)

    # --- Левая зона: UART J8 и индикация R34, R35, D1, D2
    j8_pads = [("1", "B21"), ("2", "B20"), ("3", "B19"), ("4", "B18")]
    add_comp("J8", "UART_DIAG_4", j8_pads, box_from_pads(j8_pads, 1.80, 1.80, 1.80, 1.80))

    r35_pads = [("1", "B15"), ("2", "B12")]  # P7.62 вертикально
    add_comp("R35", "1k", r35_pads, box_from_pads(r35_pads, 1.50, 1.05, 1.50, 1.05))

    r34_pads = [("1", "A09"), ("2", "A06")]  # P7.62 вертикально
    add_comp("R34", "1k5", r34_pads, box_from_pads(r34_pads, 1.50, 1.05, 1.50, 1.05))

    d1_pads = [("2", "B02"), ("1", "C02")]   # A=B02, K=C02
    add_comp("D1", "PWR", d1_pads, box_from_pads(d1_pads, 1.15, 2.25, 1.15, 2.25))

    d2_pads = [("1", "D02"), ("2", "E02")]   # K=D02, A=E02
    add_comp("D2", "MEAS", d2_pads, box_from_pads(d2_pads, 1.15, 2.25, 1.15, 2.25))

    # --- Аналоговая зона: ряды T1=09, T2=11, T3=13, T4=15, T5=17, REF=19
    ch_rows = [("T1", 9, "C1", "R11", "R1"),
               ("T2", 11, "C2", "R12", "R2"),
               ("T3", 13, "C3", "R13", "R3"),
               ("T4", 15, "C4", "R14", "R4"),
               ("T5", 17, "C5", "R15", "R5"),
               ("REF", 19, "C6", "R16", "R6")]
    for _nm, r, cref, rsref, rtref in ch_rows:
        cp = [("2", f"U{r:02d}"), ("1", f"V{r:02d}")]
        add_comp(cref, "100n", cp, box_from_pads(cp, 1.05, 1.55, 1.05, 1.55))

        rsp = [("2", f"W{r:02d}"), ("1", f"A'{r:02d}")]
        add_comp(rsref, "1k", rsp, box_from_pads(rsp, 1.05, 1.50, 1.05, 1.50))

        rtp = [("2", f"B'{r:02d}"), ("1", f"F'{r:02d}")]
        add_comp(rtref, "100k 0.1%", rtp, box_from_pads(rtp, 1.05, 1.50, 1.05, 1.50))

    r7_pads = [("2", "X21"), ("1", "B'21")]
    add_comp("R7", "100k 0.1%", r7_pads, box_from_pads(r7_pads, 1.05, 1.50, 1.05, 1.50))

    c11_pads = [("1", "G'21"), ("2", "H'21")]
    add_comp("C11", "100n", c11_pads, box_from_pads(c11_pads, 1.05, 1.55, 1.05, 1.55))

    j1_pads = [(str(i), f"J'{8 + i:02d}") for i in range(1, 8)]  # J'09..J'15 (T1..AGND_гильз)
    add_comp("J1", "WIRE_X1_NTC", j1_pads, box_from_pads(j1_pads, 1.80, 1.80, 1.80, 1.80))

    # --- Зона 1-Wire (верхний правый сектор, ряды 23..29)
    u1_pads = [("1", "Z23"), ("2", "A'23"), ("3", "B'23")]
    add_comp("U1", "DS18B20", u1_pads, box_from_pads(u1_pads, 1.01, 2.73, 1.01, 2.01))

    r22_pads = [("1", "U25"), ("2", "Y25")]
    add_comp("R22", "100", r22_pads, box_from_pads(r22_pads, 1.05, 1.50, 1.05, 1.50))

    r21_pads = [("1", "U27"), ("2", "Y27")]
    add_comp("R21", "4k7", r21_pads, box_from_pads(r21_pads, 1.05, 1.50, 1.05, 1.50))

    c12_pads = [("1", "A'28"), ("2", "A'27")]
    add_comp("C12", "100n", c12_pads, box_from_pads(c12_pads, 1.55, 1.05, 1.55, 1.05))

    j6_pads = [("1", "C'29"), ("2", "D'29"), ("3", "E'29")]
    add_comp("J6", "WIRE_X2_1WIRE", j6_pads, box_from_pads(j6_pads, 1.80, 1.80, 1.80, 1.80))

    # Резерв 1-Wire (DNP)
    r24_pads = [("1", "E'25"), ("2", "I'25")]
    add_comp("R24", "100", r24_pads, box_from_pads(r24_pads, 1.05, 1.50, 1.05, 1.50), dnp=True)

    r23_pads = [("1", "E'27"), ("2", "I'27")]
    add_comp("R23", "4k7", r23_pads, box_from_pads(r23_pads, 1.05, 1.50, 1.05, 1.50), dnp=True)

    j7_pads = [("1", "H'29"), ("2", "I'29"), ("3", "J'29")]
    add_comp("J7", "WIRE_1WIRE_RES", j7_pads, box_from_pads(j7_pads, 1.80, 1.80, 1.80, 1.80), dnp=True)

    # --- Зона DHT22 (нижний правый сектор, ряды 02..06)
    u3_pads = [("1", "D'05"), ("2", "D'04"), ("3", "D'03"), ("4", "D'02")]
    # Корпус AM2302 лежит вправо от выводов (28.55 мм вправо от D')
    x_dprime, y_05 = hole_xy("D'05")
    u3_box = [x_dprime - 1.00, y_05 - 4.39, x_dprime + 28.55, y_05 + 12.01]
    add_comp("U3", "DHT22", u3_pads, u3_box)

    r25_pads = [("1", "B'06"), ("2", "B'03")]  # P7.62 вертикально
    add_comp("R25", "4k7", r25_pads, box_from_pads(r25_pads, 1.50, 1.05, 1.50, 1.05))

    c15_pads = [("1", "Z06"), ("2", "Z05")]
    add_comp("C15", "100n", c15_pads, box_from_pads(c15_pads, 1.55, 1.05, 1.55, 1.05))

    return comps_out, pads


# ---------- Маршрутизация проводов и перемычек ----------

def build_wires(pads: dict[tuple[str, str], dict], sch_nets: dict):
    def ep_pad(ref: str, pad: str):
        q = pads[(ref, pad)]
        return dict(ref=ref, pad=pad, hole=q["hole"], x=q["x"], y=q["y"], dnp=q["dnp"])

    def ep_hole(label: str):
        x, y = hole_xy(label)
        return dict(ref="", pad="", hole=label, x=x, y=y, dnp=False)

    wires = []

    def add(net: str, a: dict, b: dict, note: str = "", via: list[str] | None = None, dnp_override: bool | None = None):
        pts = [[a["x"], a["y"]]] + [list(hole_xy(h)) for h in (via or [])] + [[b["x"], b["y"]]]
        dist = sum(abs(p[0] - q[0]) + abs(p[1] - q[1]) for p, q in zip(pts, pts[1:]))
        kind = "bridge" if (dist <= 2.7 and not via) else "wire"
        is_dnp = dnp_override if dnp_override is not None else (a["dnp"] or b["dnp"])
        wires.append(dict(
            net=net,
            a=a,
            b=b,
            kind=kind,
            length=round(dist, 1),
            path=pts,
            dnp=is_dnp,
            note=note,
        ))

    # Ред. 0.8: модуль лицом вниз. P2 (АЦП, AGND, VREF+) слева в колонках E/D, P1 справа в S/R.
    # Коридоры: AGND к звезде — ряд 14; VREF_A — ряд 22 и колонка C; каналы — колонка F;
    # UART — ряды 19/20; MEAS — колонка P и ряд 10; DHT22 — колонка Q и ряд 04; 1-Wire — ряды 25/27/30.

    # ---------- 1. AGND: шина T09..T21, звезда U2.P2-15 (E14), отдельные провода к звезде по ряду 14
    agnd_bus = ["T09", "T11", "T13", "T14", "T15", "T17", "T19", "T21"]
    for h1, h2 in zip(agnd_bus, agnd_bus[1:]):
        add("AGND", ep_hole(h1), ep_hole(h2), "шина AGND")
    add("AGND", ep_hole("T14"), ep_pad("U2", "P2-15"), "шина AGND → звезда (E14, P2-15), по ряду 14 под модулем")
    for i, r in enumerate((9, 11, 13, 15, 17, 19), 1):
        add("AGND", ep_pad(f"C{i}", "2"), ep_hole(f"T{r:02d}"))
    add("AGND", ep_pad("R7", "2"), ep_hole("T21"), "нижнее плечо REF к шине AGND", via=["U21"])
    add("AGND", ep_pad("C11", "2"), ep_pad("U2", "P2-15"), "отдельный провод к звезде (колонка H′, ряд 14)", via=["H'14"])
    add("AGND", ep_pad("J1", "4"), ep_pad("U2", "P2-15"), "общий стола X1 — отдельный провод к звезде", via=["K'12", "K'22", "H'22", "H'14"])
    add("AGND", ep_pad("J1", "7"), ep_pad("U2", "P2-15"), "общий гильз X1 — отдельный провод к звезде", via=["L'15", "L'22", "H'22", "H'14"])

    # ---------- 2. VREF_A: U2.P2-16 (D14) слева через колонку C и ряд 22 -> C11.1 (G'21), шина G'
    add("VREF_A", ep_pad("U2", "P2-16"), ep_pad("C11", "1"), "питание опоры делителей: от D14 влево, по колонке C и ряду 22", via=["C14", "C22", "G'22"])
    add("VREF_A", ep_pad("C11", "1"), ep_hole("G'19"), "шина VREF_A")
    vref_bus = ["G'19", "G'17", "G'15", "G'13", "G'11", "G'09"]
    for h1, h2 in zip(vref_bus, vref_bus[1:]):
        add("VREF_A", ep_hole(h1), ep_hole(h2), "шина VREF_A")
    for i, r in enumerate((9, 11, 13, 15, 17, 19), 1):
        add("VREF_A", ep_pad(f"R{i}", "1"), ep_hole(f"G'{r:02d}"))

    # ---------- 3. Каналы T1..T5 и REF: от C*.1 (V) по своему ряду к колонке F, по F к ряду вывода, к E/D
    adc_pins = [("T1", 9, "C1", "R11", "R1", "P2-17", "1", 9),
                ("T2", 11, "C2", "R12", "R2", "P2-18", "2", 11),
                ("T3", 13, "C3", "R13", "R3", "P2-19", "3", 12),     # ряд 13 занят выводом DHT (R13)
                ("T4", 15, "C4", "R14", "R4", "P2-20", "5", 16),     # ряд 15 занят выводом MEAS (R15)
                ("T5", 17, "C5", "R15", "R5", "P2-21", "6", 17),
                ("REF", 19, "C6", "R16", "R6", "P2-22", None, 18)]   # REF идёт рядом 18: ряд 19 занят RX
    for ch_name, r, cref, rsref, rtref, u2pin, j1pin, lane in adc_pins:
        adc_net = f"{ch_name}_PA{(r - 9) // 2}" if ch_name != "REF" else "REF_PA5"
        add(adc_net, ep_pad(cref, "1"), ep_pad(rsref, "2"))
        u2_ep = ep_pad("U2", u2pin)
        u2_row = parse_hole(u2_ep["hole"])[1]
        via = ([f"V{lane:02d}"] if lane != r else []) + [f"F{lane:02d}", f"F{u2_row:02d}"]
        note = "под модулем по стороне пайки" + ("; к выводу в колонке D — мимо соседнего вывода E, провод в изоляции" if u2_ep["hole"].startswith("D") else "")
        add(adc_net, ep_pad(cref, "1"), u2_ep, note, via=via)
        node_net = f"{ch_name}_NODE"
        add(node_net, ep_pad(rsref, "1"), ep_pad(rtref, "2"))
        if j1pin is not None:
            via_r = r - 1 if r <= 13 else r + 1
            j1_ep = ep_pad("J1", j1pin)
            j1_r = parse_hole(j1_ep["hole"])[1]
            add(node_net, ep_pad(rtref, "2"), j1_ep, via=[f"B'{via_r:02d}", f"I'{via_r:02d}", f"I'{j1_r:02d}"])
        else:
            add("REF_NODE", ep_pad("R6", "2"), ep_pad("R7", "1"))

    # ---------- 4. Цифровое питание и локальные ветки GND
    # +5V: от P1-2 (R07) по ряду 06 к C15.1 (Z06) -> R25.1 (B'06) -> U3.1 (D'05)
    add("+5V", ep_pad("U2", "P1-2"), ep_pad("C15", "1"), "вдоль переднего края ниже аналоговых каналов", via=["R06"])
    add("+5V", ep_pad("C15", "1"), ep_pad("R25", "1"))
    add("+5V", ep_pad("R25", "1"), ep_pad("U3", "1"), via=["D'06"])

    # +3V3:
    #   ветка 1-Wire от P2-41 (E27) по ряду 27 под модулем: E27 -> R21.1 (U27) -> C12.1 (A'28) -> J6.1 и R21.1 -> U1.3
    add("+3V3", ep_pad("U2", "P2-41"), ep_pad("R21", "1"), "по ряду 27 под модулем со стороны пайки")
    add("+3V3", ep_pad("R21", "1"), ep_pad("C12", "1"), via=["U28"])
    add("+3V3", ep_pad("C12", "1"), ep_pad("J6", "1"), via=["A'29"])
    add("+3V3", ep_pad("R21", "1"), ep_pad("U1", "3"), via=["U24", "B'24"])
    add("+3V3", ep_pad("J6", "1"), ep_pad("J7", "1"), "резерв, не монтировать", via=["C'30", "H'30"])
    add("+3V3", ep_pad("J7", "1"), ep_pad("R23", "1"), "резерв, не монтировать", via=["H'27"])
    #   ветка индикации и UART от P2-2 (D07) влево
    add("+3V3", ep_pad("U2", "P2-2"), ep_pad("R34", "1"), "короткая ветка влево", via=["C07", "C09"])
    add("+3V3", ep_pad("R34", "1"), ep_pad("J8", "4"), "опора 3,3 В на разъём UART", via=["A18"])

    # GND — три локальные ветки от ближайших земляных выводов WeAct (без прохода через ряды 09..21 аналоговой зоны):
    #   1) Левая ветка к индикации от P2-1 (E07)
    add("GND", ep_pad("U2", "P2-1"), ep_pad("D2", "1"), "левая ветка GND к индикации", via=["E05", "D05"])
    add("GND", ep_pad("D2", "1"), ep_pad("D1", "1"))
    #   2) Левая ветка к UART от P2-44 (D28) по ряду 29 и колонке B
    add("GND", ep_pad("U2", "P2-44"), ep_pad("J8", "1"), "левая ветка GND к разъёму UART", via=["D29", "B29"])
    #   3) Правая нижняя ветка к DHT22 от P1-1 (S07)
    add("GND", ep_pad("U2", "P1-1"), ep_pad("C15", "2"), "правая нижняя ветка GND к DHT22", via=["S05"])
    add("GND", ep_pad("C15", "2"), ep_pad("U3", "4"), via=["Z02"])
    #   4) Верхняя ветка к 1-Wire от P2-43 (E28) по ряду 30 (у заднего края)
    add("GND", ep_pad("U2", "P2-43"), ep_pad("C12", "2"), "верхняя ветка GND к 1-Wire, по ряду 30", via=["E30", "Z30", "Z27"])
    add("GND", ep_pad("C12", "2"), ep_pad("J6", "3"), via=["E'27"])
    add("GND", ep_pad("C12", "2"), ep_pad("U1", "1"), via=["Z27"])
    add("GND", ep_pad("J6", "3"), ep_pad("J7", "3"), "резерв, не монтировать", via=["E'28", "J'28"])

    # ---------- 5. 1-Wire
    add("DQ1_PB10", ep_pad("U2", "P2-39"), ep_pad("R22", "1"), "по ряду 25 под модулем", via=["F26", "F25"])
    add("DQ1", ep_pad("R22", "2"), ep_pad("R21", "2"))
    add("DQ1", ep_pad("R22", "2"), ep_pad("U1", "2"), via=["Y23"])
    add("DQ1", ep_pad("R21", "2"), ep_pad("J6", "2"), via=["Y29"])
    # DNP
    add("DQ2_PB11", ep_pad("U2", "P2-40"), ep_pad("R24", "1"), "резерв, не монтировать", via=["C26", "C24", "T24", "T26", "D'26", "D'25"])
    add("DQ2", ep_pad("R24", "2"), ep_pad("R23", "2"), "резерв, не монтировать")
    add("DQ2", ep_pad("R23", "2"), ep_pad("J7", "2"), "резерв, не монтировать")

    # ---------- 6. DHT22: от P1-14 (R13) по колонке Q к ряду 04
    add("DHT_PD5", ep_pad("U2", "P1-14"), ep_pad("R25", "2"), "по колонке Q и ряду 04, ниже аналоговых каналов", via=["Q13", "Q04", "B'04"])
    add("DHT_PD5", ep_pad("R25", "2"), ep_pad("U3", "2"), via=["B'04"])

    # ---------- 7. UART: от P1 (справа) через плату к J8 (слева), ряды 20 и 19
    add("UART1_TX_PA9", ep_pad("U2", "P1-27"), ep_pad("J8", "2"), "по ряду 20 под модулем, пересекает колонку C (VREF_A) под прямым углом")
    add("UART1_RX_PA10", ep_pad("U2", "P1-26"), ep_pad("J8", "3"), "по ряду 19 под модулем, пересекает колонку C (VREF_A) под прямым углом")

    # ---------- 8. Индикация
    add("LED_MEAS_PD1", ep_pad("U2", "P1-18"), ep_pad("R35", "1"), "колонка P, ряд 10, колонка C, к R35 снизу через B13/B14 (под корпусом R35)", via=["P15", "P10", "C10", "C13", "B13"])
    add("LED_MEAS_A", ep_pad("R35", "2"), ep_pad("D2", "2"), via=["B03", "E03"])
    add("LED_PWR_A", ep_pad("R34", "2"), ep_pad("D1", "2"), via=["A02"])

    # Группировка и сортировка
    for w in wires:
        n = w["net"]
        if n in ("+5V", "GND", "+3V3"):
            g = "Питание"
        elif n == "AGND":
            g = "AGND"
        elif n == "VREF_A":
            g = "VREF_A"
        elif re.match(r"(T\d|REF)_", n):
            g = "Каналы"
        elif n.startswith("DQ"):
            g = "1-Wire"
        elif n.startswith("DHT"):
            g = "DHT22"
        elif n.startswith("UART"):
            g = "UART"
        elif n.startswith("LED"):
            g = "Индикация"
        else:
            g = "Прочее"
        w["group"] = g

    gorder = ["Питание", "AGND", "VREF_A", "Каналы", "1-Wire", "DHT22", "UART", "Индикация", "Прочее"]

    def chkey(w):
        m = re.match(r"(T(\d)|REF)_", w["net"])
        return int(m.group(2)) if m and m.group(2) else (9 if m else 0)

    wires.sort(key=lambda w: (gorder.index(w["group"]), w["dnp"], chkey(w), w["kind"] != "bridge"))
    for idx, w in enumerate(wires, 1):
        w["id"] = f"W{idx:02d}"
    return wires


# ---------- Самопроверки ----------

def verify_all(sch_comps: dict, sch_nets: dict, comps: list, pads: dict, wires: list):
    # 1. Все 38 компонентов размещены 1-в-1
    placed_refs = {c["ref"] for c in comps}
    sch_refs = set(sch_comps)
    assert placed_refs == sch_refs, f"Несовпадение компонентов: diff={placed_refs ^ sch_refs}"

    # 2. Ни одно отверстие не занято двумя выводами
    hole_owners: dict[str, tuple[str, str]] = {}
    for (ref, pnum), q in pads.items():
        h = q["hole"]
        assert h not in hole_owners, f"Коллизия отверстия {h}: {hole_owners[h]} и {(ref, pnum)}"
        hole_owners[h] = (ref, pnum)

    # 3. Проверка габаритов, крепёжных зон 6x6 мм и пересечений корпусов
    keepouts = [
        (0.0, 0.0, 6.0, 6.0),
        (W - 6.0, 0.0, W, 6.0),
        (0.0, H - 6.0, 6.0, H),
        (W - 6.0, H - 6.0, W, H),
    ]
    for c in comps:
        x0, y0, x1, y1 = c["box"]
        assert 0.0 <= x0 < x1 <= W and 0.0 <= y0 < y1 <= H, f"{c['ref']} выходит за пределы платы: {c['box']}"
        for kx0, ky0, kx1, ky1 in keepouts:
            if not (x1 <= kx0 or x0 >= kx1 or y1 <= ky0 or y0 >= ky1):
                raise AssertionError(f"{c['ref']} пересекает крепёжную зону 6x6 мм: {c['box']}")

    for i in range(len(comps)):
        for j in range(i + 1, len(comps)):
            a, b = comps[i], comps[j]
            ax0, ay0, ax1, ay1 = a["box"]
            bx0, by0, bx1, by1 = b["box"]
            if not (ax1 <= bx0 or ax0 >= bx1 or ay1 <= by0 or ay0 >= by1):
                raise AssertionError(f"Пересечение корпусов {a['ref']} {a['box']} и {b['ref']} {b['box']}")

    # 4. Проверка связности каждой из 24 цепей (отдельно live и с DNP)
    u2_internal = {
        "GND": ["P1-1", "P2-1", "P2-43", "P2-44"],
        "+3V3": ["P2-2", "P2-41"],
        "+5V": ["P1-2", "P2-42"],
    }

    def node_id(ep: dict) -> str:
        return f"PAD:{ep['ref']}.{ep['pad']}" if ep["ref"] else f"HOLE:{ep['hole']}"

    for include_dnp in (False, True):
        for net, nodes in sch_nets.items():
            req_nodes = [f"PAD:{r}.{p}" for r, p, _pn, dnp in nodes if (include_dnp or not dnp)]
            if not req_nodes:
                continue
            adj: dict[str, set[str]] = {n: set() for n in req_nodes}
            for w in wires:
                if w["net"] != net:
                    continue
                if not include_dnp and w["dnp"]:
                    continue
                na, nb = node_id(w["a"]), node_id(w["b"])
                adj.setdefault(na, set()).add(nb)
                adj.setdefault(nb, set()).add(na)
            if net in u2_internal:
                pins = [f"PAD:U2.{p}" for p in u2_internal[net]]
                for p1, p2 in zip(pins, pins[1:]):
                    adj.setdefault(p1, set()).add(p2)
                    adj.setdefault(p2, set()).add(p1)

            seen = set()
            stack = [req_nodes[0]]
            while stack:
                cur = stack.pop()
                if cur in seen:
                    continue
                seen.add(cur)
                stack.extend(adj.get(cur, ()))
            missing = [n for n in req_nodes if n not in seen]
            assert not missing, f"Цепь {net} (include_dnp={include_dnp}) несвязна! Не достигнуты: {missing}"


# ---------- Генерация KiCad PCB (.kicad_pcb) ----------

def _u() -> str:
    return str(uuid.uuid4())


def write_kicad_pcb(pcb_path: Path, sch_comps: dict, comps: list, pads: dict, sch_nets: dict):
    all_net_names = sorted(sch_nets.keys())
    net_id_map = {name: i + 1 for i, name in enumerate(all_net_names)}

    lines = [
        '(kicad_pcb (version 20221018) (generator "build_rev07")',
        '  (general (thickness 1.6))',
        '  (paper "A4")',
        '  (layers',
        '    (0 "F.Cu" signal)',
        '    (31 "B.Cu" signal)',
        '    (36 "B.SilkS" user "B.Silkscreen")',
        '    (37 "F.SilkS" user "F.Silkscreen")',
        '    (38 "B.Mask" user)',
        '    (39 "F.Mask" user)',
        '    (40 "Dwgs.User" user "User.Drawings")',
        '    (41 "Cmts.User" user "User.Comments")',
        '    (44 "Edge.Cuts" user)',
        '    (46 "B.CrtYd" user "B.Courtyard")',
        '    (47 "F.CrtYd" user "F.Courtyard")',
        '    (48 "B.Fab" user)',
        '    (49 "F.Fab" user)',
        '  )',
        '  (net 0 "")',
    ]
    for name, nid in net_id_map.items():
        lines.append(f'  (net {nid} "{name}")')

    # Контур платы
    def add_rect(x0, y0, x1, y1, layer, width=0.12):
        for a, b in (((x0, y0), (x1, y0)), ((x1, y0), (x1, y1)), ((x1, y1), (x0, y1)), ((x0, y1), (x0, y0))):
            lines.append(
                f'  (gr_line (start {BX + a[0]:.2f} {BY + a[1]:.2f}) (end {BX + b[0]:.2f} {BY + b[1]:.2f}) '
                f'(stroke (width {width}) (type solid)) (layer "{layer}") (tstamp {_u()}))'
            )

    def add_text(txt, x, y, layer="F.SilkS", size=1.0):
        lines.append(
            f'  (gr_text "{txt}" (at {BX + x:.2f} {BY + y:.2f}) (layer "{layer}") (tstamp {_u()}) '
            f'(effects (font (size {size} {size}) (thickness {size * 0.15:.2f}))))'
        )

    add_rect(0, 0, W, H, "Edge.Cuts", 0.15)
    for kx0, ky0 in ((0, 0), (W - 6, 0), (0, H - 6), (W - 6, H - 6)):
        add_rect(kx0, ky0, kx0 + 6, ky0 + 6, "Cmts.User", 0.1)

    u2_comp = next(c for c in comps if c["ref"] == "U2")
    ux0, uy0, ux1, uy1 = u2_comp["box"]
    add_rect(ux0, uy0, ux1, uy1, "Dwgs.User", 0.15)
    add_text("WeAct MiniSTM32H750VBT6", (ux0 + ux1) / 2, (uy0 + uy1) / 2 - 2, "Dwgs.User", 1.2)
    add_text("USB-C -> задняя стенка", (ux0 + ux1) / 2, uy0 + 3.0, "Dwgs.User", 1.0)
    add_text("ЗАДНЯЯ СТЕНКА (USB-C)", W / 2, -3.0, "Cmts.User", 1.4)
    add_text("ПЕРЕДНЯЯ ПАНЕЛЬ", W / 2, H + 3.0, "Cmts.User", 1.4)

    # Футпринты компонентов
    for c in comps:
        ref = c["ref"]
        sc = sch_comps[ref]
        fp_name = sc["fp"] or "thermometer:WeAct_MiniSTM32H750VBT6"
        p0 = c["pads"][0]
        ox, oy = p0[1], p0[2]
        x0, y0, x1, y1 = c["box"]
        dnp_attr = " exclude_from_pos_files exclude_from_bom" if c["dnp"] else ""
        lines.extend([
            f'  (footprint "{fp_name}" (layer "F.Cu")',
            f'    (tstamp {_u()})',
            f'    (at {BX + ox:.3f} {BY + oy:.3f})',
            f'    (property "Sheetfile" "thermometer.kicad_sch")',
            f'    (property "Sheetname" "")',
            f'    (path "/{sc["tstamp"]}")',
            f'    (attr through_hole{dnp_attr})',
            f'    (fp_text reference "{ref}" (at {(x0 + x1)/2 - ox:.2f} {y0 - oy - 1.2:.2f}) (layer "F.SilkS") (effects (font (size 1 1) (thickness 0.15))) (tstamp {_u()}))',
            f'    (fp_text value "{c["value"]}" (at {(x0 + x1)/2 - ox:.2f} {y1 - oy + 1.2:.2f}) (layer "F.Fab") (effects (font (size 1 1) (thickness 0.15))) (tstamp {_u()}))',
        ])
        for rx0, ry0, rx1, ry1 in (
            (x0 - ox, y0 - oy, x1 - ox, y0 - oy),
            (x1 - ox, y0 - oy, x1 - ox, y1 - oy),
            (x1 - ox, y1 - oy, x0 - ox, y1 - oy),
            (x0 - ox, y1 - oy, x0 - ox, y0 - oy),
        ):
            lines.append(
                f'    (fp_line (start {rx0:.2f} {ry0:.2f}) (end {rx1:.2f} {ry1:.2f}) '
                f'(stroke (width 0.05) (type solid)) (layer "F.CrtYd") (tstamp {_u()}))'
            )
        for pd in c["pads"]:
            pnum, px, py, _hole, net = pd[:5]
            shape = "rect" if pnum in ("1", "P1-1", "P2-1") else "circle"
            net_str = f' (net {net_id_map[net]} "{net}")' if net in net_id_map else ""
            lines.append(
                f'    (pad "{pnum}" thru_hole {shape} (at {px - ox:.3f} {py - oy:.3f}) '
                f'(size 1.7 1.7) (drill 1.0) (layers "*.Cu" "*.Mask"){net_str} (tstamp {_u()}))'
            )
        lines.append("  )")

    lines.append(")")
    pcb_text = "\n".join(lines) + "\n"
    _parse_sexp(pcb_text)  # проверка баланса скобок
    pcb_path.write_text(pcb_text, encoding="utf-8")


# ---------- Метаданные для интерактивной карты монтажа ----------

def enrich_metadata(comps: list):
    info = {
        "U2": (
            "Модуль МК WeAct MiniSTM32H750VBT6",
            "STM32H750VBT6, VREF+, АЦП1, 1-Wire, DHT22, USART1, встроенный USB-C",
            "Ред. 0.8: модуль установлен ЛИЦОМ ВНИЗ (штыри со стороны MCU). P2 слева: P2-1 — E07, P2-2 — D07; P1 справа: P1-1 — S07, P1-2 — R07. USB-C к задней стенке (ряд 30). До пайки проводов прозвонить: E07 и S07 — GND, D07 — +3V3, R07 — +5V. Внутренние соединения модуля: GND (P1-1, P2-1, P2-43, P2-44), +3V3 (P2-2, P2-41), +5V (P1-2, P2-42).",
        ),
        "J8": (
            "Разъём UART_DIAG_4 (1×4, 2,54 мм)",
            "Отладочный USART1 (PA9 TX / PA10 RX) для связи с ПК через адаптер USB–UART",
            "Подключать ТОЛЬКО адаптер 3,3 В (RX↔TX перекрёстно, общий GND). Не подавать питание с адаптера на пин 4 (3V3_REF) и не подавать внешние 5 В одновременно с USB-C!",
        ),
        "C11": ("Конденсатор керамический, 100 нФ", "Развязка VREF_A (опора делителей) у шины G'", "Ставить у верхнего конца шины VREF_A."),
        "C12": ("Конденсатор керамический, 100 нФ", "Развязка питания 1-Wire (+3V3)", ""),
        "C15": ("Конденсатор керамический, 100 нФ", "Развязка питания DHT22 (+5V)", "Ставить рядом с выводами U3."),
        "R34": ("Резистор 1,5 кОм", "Ограничение тока светодиода PWR (~1 мА от +3V3)", ""),
        "R35": ("Резистор 1 кОм", "Ограничение тока светодиода MEAS (от PD1)", ""),
        "D1": ("Светодиод 3 мм — PWR", "Индикация питания 3,3 В", "Анод (длинный вывод) — B02, катод (срез) — C02."),
        "D2": ("Светодиод 3 мм — MEAS", "Индикация активности/измерения, управляется PD1", "Катод (срез) — D02, анод (длинный вывод) — E02."),
        "U1": ("Датчик DS18B20, TO-92 (D4)", "Температура внутри прибора, рядом с делителями", "Выводы плоской стороной к себе, слева направо: GND (Z23), DQ (A'23), VDD (B'23)."),
        "R21": ("Резистор 4,7 кОм", "Подтяжка шины 1-Wire DQ1 к +3V3", ""),
        "R22": ("Резистор 100 Ом", "Последовательный в линии 1-Wire (защита PB10)", ""),
        "R23": ("Резистор 4,7 кОм — резерв", "Подтяжка второй шины 1-Wire (PB11)", "Не монтировать (DNP)."),
        "R24": ("Резистор 100 Ом — резерв", "Вторая шина 1-Wire (PB11)", "Не монтировать (DNP)."),
        "J6": ("Точки пайки X2 (1-Wire)", "Провода от панельного разъёма X2: 3V3, DQ1, GND", "Разъём на плату не ставится, провода припаиваются."),
        "J7": ("Точки пайки — резерв", "Вторая шина 1-Wire (PB11)", "Не монтировать (DNP)."),
        "J1": ("Точки пайки X1 (NTC)", "Провода от панельного разъёма X1: T1..T3, общий стола, T4, T5, общий гильз", "Разъём на плату не ставится, провода припаиваются. J1.4 и J1.7 — отдельными проводами к звезде AGND (E14, P2-15)."),
        "U3": ("Датчик DHT22 (AM2302)", "Влажность и температура воздуха внутри прибора; данные на PD5", "Лёжа корпусом вправо, выводы вниз: D'05 VDD (+5V), D'04 DATA (PD5), D'03 NC (не подключать), D'02 GND."),
        "R25": ("Резистор 4,7 кОм", "Подтяжка линии данных DHT22 к +5V (PD5 — FT_h, толерантен к 5 В)", ""),
        "R7": ("Резистор 100 кОм 0,1% (≤25 ppm/°C)", "Нижнее плечо контрольного канала REF (вместо NTC)", "Ставить рядом с R6, чтобы оба резистора были при одинаковой температуре."),
    }
    for i, ch in enumerate(["T1", "T2", "T3", "T4", "T5", "REF"], 1):
        info[f"R{i}"] = ("Резистор 100 кОм 0,1% (≤25 ppm/°C)", f"Верхнее плечо делителя канала {ch} (от VREF_A)", "")
        info[f"R1{i}"] = ("Резистор 1 кОм", f"Последовательный резистор фильтра на входе АЦП, канал {ch}", "")
        info[f"C{i}"] = ("Конденсатор керамический, 100 нФ", f"Конденсатор фильтра на входе АЦП, канал {ch}", "C0G или плёнка при наличии; X7R допустим.")

    pinname = {
        ("D1", "1"): "K", ("D1", "2"): "A",
        ("D2", "1"): "K", ("D2", "2"): "A",
        ("U1", "1"): "GND", ("U1", "2"): "DQ", ("U1", "3"): "VDD",
        ("U3", "1"): "VDD", ("U3", "2"): "DATA", ("U3", "3"): "NC", ("U3", "4"): "GND",
        ("J8", "1"): "GND", ("J8", "2"): "TX", ("J8", "3"): "RX", ("J8", "4"): "3V3",
    }
    for c in comps:
        t, f, n = info.get(c["ref"], ("", "", ""))
        c["type"], c["func"], c["mount"] = t, f, n
        for pd in c["pads"]:
            if c["ref"] == "U2":
                # Для U2 показываем имя сигнала только для задействованных пинов (или питание)
                pn = pd[4] if pd[4] else ""
            else:
                pn = pinname.get((c["ref"], pd[0]), "")
            pd.append(pn)


def main():
    EXPORT_DIR.mkdir(parents=True, exist_ok=True)
    sch_comps, sch_nets = load_schematic_netlist(SCH_PATH)
    comps, pads = build_placement(sch_comps, sch_nets)
    wires = build_wires(pads, sch_nets)
    verify_all(sch_comps, sch_nets, comps, pads, wires)
    enrich_metadata(comps)

    # 1. CSV размещения
    with CSV_PATH.open("w", newline="", encoding="utf-8") as f:
        wr = csv.writer(f)
        wr.writerow(["ref", "value", "pad", "hole", "x_mm", "y_mm", "net", "note"])
        for c in sorted(comps, key=lambda x: (x["ref"][0], int("".join(ch for ch in x["ref"] if ch.isdigit()) or 0))):
            note = "DNP" if c["dnp"] else ""
            for pd in c["pads"]:
                pnum, x, y, hole, net = pd[:5]
                if c["ref"] == "U2" and not net:
                    continue
                wr.writerow([c["ref"], c["value"], pnum, hole, f"{x:.2f}", f"{y:.2f}", net, note])

    # 2. JSON для карты монтажа
    external = [
        dict(conn="X1 (NTC, панель)", wire="T1 — контрольная точка", to="J1.1", hole=pads[("J1", "1")]["hole"]),
        dict(conn="X1 (NTC, панель)", wire="T2 — стол", to="J1.2", hole=pads[("J1", "2")]["hole"]),
        dict(conn="X1 (NTC, панель)", wire="T3 — стол", to="J1.3", hole=pads[("J1", "3")]["hole"]),
        dict(conn="X1 (NTC, панель)", wire="Общий кабеля стола (AGND)", to="J1.4", hole=pads[("J1", "4")]["hole"]),
        dict(conn="X1 (NTC, панель)", wire="T4 — гильза", to="J1.5", hole=pads[("J1", "5")]["hole"]),
        dict(conn="X1 (NTC, панель)", wire="T5 — гильза", to="J1.6", hole=pads[("J1", "6")]["hole"]),
        dict(conn="X1 (NTC, панель)", wire="Общий кабеля гильз (AGND)", to="J1.7", hole=pads[("J1", "7")]["hole"]),
        dict(conn="X2 (1-Wire, панель)", wire="+3V3 (VDD DS18B20)", to="J6.1", hole=pads[("J6", "1")]["hole"]),
        dict(conn="X2 (1-Wire, панель)", wire="DQ1 (данные)", to="J6.2", hole=pads[("J6", "2")]["hole"]),
        dict(conn="X2 (1-Wire, панель)", wire="GND", to="J6.3", hole=pads[("J6", "3")]["hole"]),
        dict(conn="J8 (UART 3,3 В адаптер)", wire="GND", to="J8.1", hole=pads[("J8", "1")]["hole"]),
        dict(conn="J8 (UART 3,3 В адаптер)", wire="TX (PA9 -> RX адаптера)", to="J8.2", hole=pads[("J8", "2")]["hole"]),
        dict(conn="J8 (UART 3,3 В адаптер)", wire="RX (PA10 <- TX адаптера)", to="J8.3", hole=pads[("J8", "3")]["hole"]),
        dict(conn="J8 (UART 3,3 В адаптер)", wire="3V3_REF (контроль уровня, не питать)", to="J8.4", hole=pads[("J8", "4")]["hole"]),
    ]

    data = dict(
        id="termometr-rev0.8",
        board=[W, H],
        pitch=PITCH,
        origin=[round(GX0, 3), round(GY30, 3)],
        cols=COLS,
        rows=NROWS,
        keepouts=[[0, 0, 6, 6], [W - 6, 0, W, 6], [0, H - 6, 6, H], [W - 6, H - 6, W, H]],
        comps=comps,
        wires=wires,
        external=external,
    )
    JSON_PATH.write_text(json.dumps(data, ensure_ascii=False, indent=1), encoding="utf-8")

    # 3. KiCad PCB
    write_kicad_pcb(PCB_PATH, sch_comps, comps, pads, sch_nets)

    # 4. HTML-карта монтажа
    from build_html_v08 import build_html
    html_path = build_html()

    live_wires = [w for w in wires if not w["dnp"]]
    print(f"Компонентов: {len(comps)}, цепей: {len(sch_nets)}")
    print(f"Всего соединений: {len(wires)} (активных: {len(live_wires)}, DNP: {len(wires) - len(live_wires)})")
    print("По типу (активные):", Counter(w["kind"] for w in live_wires))
    print("По группам (активные):", Counter(w["group"] for w in live_wires))
    print(f"HTML-карта: {html_path} ({html_path.stat().st_size} байт)")


if __name__ == "__main__":
    main()
