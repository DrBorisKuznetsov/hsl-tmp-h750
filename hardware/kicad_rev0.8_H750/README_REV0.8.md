# HSL-TMP rev 0.8: STM32H750VBT6, module mounted face down

> **Changes from rev 0.7 (2026-12-01):**
> - **The schematic is unchanged** (`thermometer.kicad_sch` is the same as in rev 0.7).
> - **The board (`thermometer.kicad_pcb`) was rebuilt:** the WeAct module is mounted face down, P2 on the left (E/D), P1 on the right (S/R). Other parts stay where they were.

The board is a perfboard: `thermometer.kicad_pcb` is a placement and connection map for hand wiring, not a routed PCB.
Open `thermometer.kicad_pro`. Signal descriptions and constraints are in `SIGNALS.md` (carried over from rev 0.7) and apply unchanged.

`PINOUT_H750.csv` lists the module pins used. Note: on the assembled board the MEAS LED (D2) wire went to P1-17 (PD2) instead of P1-18 (PD1); firmware 0.11 drives PD2.
