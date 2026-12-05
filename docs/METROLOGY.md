# Metrology reference

Measurement uncertainty of the HSL-TMP-H750 channels, estimated per GUM (JCGM 100:2008).

Conditions: board rev 0.8, firmware 0.11, default settings (NPLC 5, 128 ADC triggers per mains period, OVS 1, 50 Hz mains), one reading every 10 s, ambient air 15–35 °C. Estimate version 0.1, 2026-12-04.

Source of each number:

- **[M]** measured on this instrument;
- **[D]** component datasheet;
- **[E]** estimate or assumption, still to be verified.

## 1. Summary

Expanded uncertainty U, k = 2 (about 95 %).

| Channel | Quantity | Uncalibrated | 1-point calibration (25 °C) | 2-point calibration (15 and 35 °C) |
|---|---|---|---|---|
| T1–T5, NTC 100 kΩ | sensor temperature | ±0.27…0.31 °C | ±0.05 °C at 25 °C, ±0.14 °C at 15 and 35 °C | ±0.05 °C over 15–35 °C |
| REF, 100 k / 100 k divider | ADC and divider health, not a temperature | — | — | — |
| DS18B20 | sensor temperature | ±0.5 °C (datasheet limit) | about ±0.1 °C [E] | — |
| DHT22, temperature | air inside the enclosure | ±0.5 °C (datasheet) | — | — |
| DHT22, humidity | RH inside the enclosure | ±2 %RH typ., ±5 %RH max (datasheet) | — | — |

- Uncalibrated NTC accuracy is set almost entirely by the thermistor tolerance (R25 ±1 %). The electronics contribute several times less.
- After in-situ calibration the NTC channels are about ten times more accurate than the DS18B20 and DHT22 datasheet limits.
- Resolution and noise are far below the accuracy. Temperature differences between NTC channels calibrated together in one block are already usable at the 0.01–0.03 K level.

## 2. Definitions

- **u**: standard uncertainty (one standard deviation). **U = k·u**, k = 2.
- **Type A**: from statistics of our data. **Type B**: from a datasheet or an estimate. For a bound ±a with no preferred value inside it, a rectangular distribution is assumed: u = a/√3.
- **Combined uncertainty**: u_c = √(Σ uᵢ²), components assumed uncorrelated.
- **Reading noise**: standard deviation from a centred 31-point moving average (5 min at 10 s per reading). It includes real fast air fluctuations, so it is an upper bound for the instrument.
- **Overlapping Allan deviation**: σ_A(τ) = √( Σ (ȳ_{i+m} − ȳᵢ)² / (2M) ), where ȳᵢ are means of m consecutive readings and τ = m·10 s.

## 3. NTC measurement chain

Each channel T1–T5 is a divider:

- top resistor R_top = 100 kΩ ±0.1 %, TCR ≤ 25 ppm/K (R1–R5), from VREF+ to the node;
- thermistor from the node to AGND;
- RC filter R_ser = 1 kΩ, C = 100 nF into ADC1 (16 bit).

The ADC and the dividers share VREF+, so the measurement is **ratiometric**: VREF+ and its drift cancel.

Measurement equation:

1. Ratio from the mean ADC code: q = (code + 0.5) / 65536.
2. Optional ADC input-current correction (section 4.3).
3. Thermistor resistance: R = R_top · q / (1 − q).
4. BETA model: 1/T = 1/T₂₅ + ln(R/R₂₅)/B, T₂₅ = 298.15 K. Defaults R₂₅ = 100 kΩ, B = 3950 K.

Sensitivity coefficients:

- to the ratio: ∂T/∂q = −T² / (B · q(1 − q));
- to a relative error of R_top, R₂₅ or R: |∂T/∂(ln R)| = T²/B;
- to a relative error of B: |∂T/∂(ln B)| = T·|1 − T/T₂₅|, zero at 25 °C.

| t, °C | q | R_NTC, kΩ | 1 ADC LSB, mK | 1 % of R, K | 1 % of B, K | NTC power, µW |
|---|---|---|---|---|---|---|
| 0 | 0.771 | 336 | 1.63 | 0.189 | 0.229 | 19 |
| 15 | 0.613 | 158 | 1.35 | 0.210 | 0.097 | 26 |
| 20 | 0.556 | 125 | 1.34 | 0.218 | 0.049 | 27 |
| 25 | 0.500 | 100 | 1.37 | 0.225 | 0 | 27 |
| 30 | 0.446 | 80 | 1.44 | 0.233 | 0.051 | 27 |
| 35 | 0.394 | 65 | 1.54 | 0.240 | 0.103 | 26 |
| 50 | 0.264 | 36 | 2.08 | 0.264 | 0.271 | 21 |

One code step near 25 °C is 1.37 mK. Each reading is the mean of 640 samples (5 periods × 128), so output resolution is limited by noise, not by quantization.

## 4. NTC uncertainty components

### 4.1 Reading noise [M]

Room logging on a Linux host, 2026-12-04, 5.3 h, 1913 readings at 10 s. T5 is an NTC on a cable.

| Quantity | T5, °C | REF, ppm of 0.5 | REF as temperature |
|---|---|---|---|
| SD from 31-point moving average | 0.0138 | 142 | 6.4 mK |
| Allan, τ = 10 s | 0.0088 | 143 | 6.4 mK |
| Allan, τ = 5 min | 0.061 | 33 | 1.5 mK |
| Allan, τ = 1 h | 0.35 | 13 | 0.6 mK |

- REF is not coupled to air, so it shows the electronics alone: about 6 mK per reading, 1.5 mK averaged over 5 min.
- T5 short-term noise is 1.5–2 times higher because of pickup on the cable. Above about one minute the T5 Allan deviation follows real room temperature changes (1.9 °C over the 5 h).
- On that host the ADC noise is 4–5 times higher than when powered from a desktop PC, because of its USB supply. The budget uses this value as a conservative figure: **u = 14 mK**.

### 4.2 ADC integral nonlinearity [E]

The INL should be taken from the "ADC accuracy" table of the STM32H750xB datasheet (DS12556). Until it is checked, a = ±10 LSB is assumed: u = 10 · 1.37 mK / √3 ≈ **8 mK**. Even twice that is small next to the thermistor tolerance. A direct check with 0.1 % resistors is listed in section 9.

### 4.3 Offset from ADC input current [M] + model

Each conversion recharges the ADC sampling capacitor. The average input current through the source resistance shifts the ratio:

q_meas = q − f·C_s·R_th·(q − q_r),  R_th = R_top·q + R_ser,

with f = 128 · 50 = 6400 conversions/s, C_s the effective sampling capacitance and q_r = 0.196.

Measured on REF (firmware 0.9.1, 2026-12-03): −510 ppm at 128 triggers per period, −190 at 64, about +40 at 32 and +105 at 16. A linear fit against conversion rate gives a slope of −0.112 ppm per conversion/s, so C_s ≈ 3.6 pF (firmware default 4.0 pF). The intercept at f → 0 is **+197 ppm**: R6/R7 mismatch plus ADC gain and offset at mid-scale.

Uncorrected, NTC readings are high by:

| t, °C | 15 | 20 | 25 | 30 | 35 |
|---|---|---|---|---|---|
| Offset without correction, mK | +59 | +46 | +36 | +27 | +21 |

The correction is enabled with `:SENS:CORR ON` (default OFF). `firmware_h750/tools/adc_offset.py` applies the same model to logged CSV data. With the correction on, the residual is the model error: C_s is uncertain by about 10 %, so a = 25 % of the correction is assumed, u ≈ **5–7 mK**.

### 4.4 ADC gain and offset at mid-scale [M, indirect]

It cannot be separated from R6/R7 mismatch with one REF channel. The +197 ppm from 4.3 is taken as the bound: a = 200 ppm · q, u ≈ **5 mK** at 25 °C.

### 4.5 Top divider resistor [D]

- Tolerance ±0.1 %: u = 0.225 K/% · 0.1 % / √3 ≈ **13 mK** at 25 °C.
- TCR ≤ 25 ppm/K over ±5 K inside the enclosure: a = 125 ppm, u ≈ **1.6 mK**.
- Long-term stability of a thin-film resistor [E]: a = 0.05 %, u ≈ **6.5 mK**.

Measuring each R_top with a multimeter and storing it with `:CAL:RTOP` replaces the tolerance term by the multimeter uncertainty.

### 4.6 Thermistor R₂₅ and B [E]

The installed NTC type is not documented. The defaults (100 kΩ, B 3950) match common "100K 3950 1 %" parts, so R₂₅ ±1 % and B ±1 % are assumed, rectangular.

- R₂₅: u = 0.225 K / √3 ≈ **0.13 K** at 25 °C. This is the dominant term without calibration.
- B: zero at 25 °C, u ≈ 28 mK at 20 °C, 56–59 mK at 15 and 35 °C.

With ±3 % or ±5 % thermistors the uncalibrated uncertainty grows 3–5 times (±0.8…1.3 °C at k = 2), and calibration becomes mandatory.

### 4.7 BETA model error [E]

The real R(T) curve differs from a single-B model. Over 15–35 °C a = 0.05 K is assumed, u ≈ **29 mK**. After a 2-point calibration that fits R₂₅ and B per sensor, a = 0.01 K. For ranges wider than 0–50 °C use Steinhart–Hart with a 3-point calibration.

### 4.8 Self-heating [E]

Power in the NTC peaks at R = R_top: P = V²/(4·R_top) = 3.3² / 400 kΩ ≈ **27 µW**. A glass thermistor in still air typically has a dissipation constant of 0.5–2 mW/K; at 1 mW/K the rise is ≈ **+0.03 K** (reading high). It is less in a metal sleeve with good contact and more in still air. No correction is applied; the budget uses a = 27 mK, u ≈ **16 mK**. Calibration in the same mounting removes it.

### 4.9 Drift over one day [M]

REF drifted at −7.6 ppm/h over the 5.3 h log, uncorrelated with die temperature (r = −0.06). Over 24 h that is about 180 ppm of 0.5, or about 8 mK at 25 °C: u ≈ **5 mK**. Multi-day logging will show whether this is a linear drift or a warm-up.

### 4.10 Negligible terms

- (code + 0.5)/65536 versus code/65535: at most 1 LSB (1.4 mK), and identical in calibration and measurement.
- Sensor lead resistance (a few ohms against 100 kΩ): below 0.3 mK.
- Thermal EMF and leakage (µV and nA against about 1.6 V at the node): below 0.1 mK.
- VREF+ voltage: cancels (ratiometric).

## 5. NTC uncertainty budget

ADC input-current correction ON. Reference thermometer for calibration: U = 0.04 K (u = 0.02 K) [E]; replace that row for a different reference. Values in mK; a dash means the term is absorbed by calibration or does not apply.

| Component | Type | Uncal., 20 °C | Uncal., 25 °C | 1 point, 25 °C | 2 points |
|---|---|---|---|---|---|
| Reading noise (4.1) | A | 14 | 14 | 14 | 14 |
| ADC INL (4.2) | B | 8 | 8 | 8 | 8 |
| Input-current correction residual (4.3) | B | 7 | 5 | — | — |
| ADC gain and offset (4.4) | B | 6 | 5 | — | — |
| R_top tolerance (4.5) | B | 13 | 13 | — | — |
| R_top TCR (4.5) | B | 2 | 2 | 2 | 2 |
| R_top long-term stability (4.5) | B | 6 | 7 | — | — |
| Thermistor R₂₅ (4.6) | B | 126 | 130 | — | — |
| Thermistor B (4.6) | B | 28 | 0 | 0 | — |
| BETA model (4.7) | B | 29 | 29 | 0 | 6 |
| Self-heating (4.8) | B | 16 | 16 | — | — |
| Drift over one day (4.9) | B | 5 | 5 | 5 | 5 |
| Calibration reference | B | — | — | 20 | 20 |
| **Combined u_c, mK** | | **135** | **136** | **26** | **27** |
| **Expanded U (k = 2), °C** | | **±0.27** | **±0.27** | **±0.05** | **±0.05** |

- With a 1-point calibration the B error returns away from the calibration point: U ≈ ±0.08 °C at 20 and 30 °C, ±0.14 °C at 15 and 35 °C.
- With a 2-point calibration U ≈ ±0.05 °C over 15–35 °C, dominated by the reference and noise.
- **Difference of two NTC channels** calibrated together in one block against the same reference: the reference error is common and cancels. u ≈ √2 · 0.019 ≈ 0.027 K per reading, about 0.01 K averaged over 5 min.

## 6. REF channel

REF is the R6/R7 divider (2 × 100 kΩ ±0.1 %) on the same ADC. It is a health check of the signal chain: if the ADC, VREF+ or the input filters change behaviour, REF moves. Status DRIFT is set beyond 2000 ppm.

- Expected deviation from 0.5 due to tolerances: up to ±1000 ppm.
- Measured [M]: −510 ppm (desktop PC) and −558 ppm mean (Linux host), 128 triggers per period, uncorrected. With correction, extrapolated to f → 0: about +197 ppm.
- Noise 142 ppm per reading, Allan deviation 13 ppm at 1 h, drift −7.6 ppm/h over 5 h.

## 7. DS18B20

Datasheet (Analog Devices / Maxim) [D]:

- accuracy ±0.5 °C over −10…+85 °C; rectangular u = 0.29 °C, U ≈ ±0.58 °C (k = 2); in practice the ±0.5 °C limit is used as the bound;
- resolution 12 bit, 0.0625 °C; quantization u = 0.0625/√12 ≈ 0.018 °C;
- conversion time up to 750 ms.

Self-heating [E]: during conversion the sensor draws about 1 mA at 3.3 V (about 3 mW). Mean rise ΔT ≈ P · (0.75 s / poll period) · R_θ, with R_θ of a TO-92 in still air about 150–200 K/W. At one poll per 10 s that is 0.04–0.05 K; with continuous polling up to 0.5 K. Do not poll more often than once per 10 s.

U1 sits inside the enclosure next to the dividers and reads the internal temperature, not the bench air. No measured DS18B20 data yet (sensors were not responding during the logging run). Calibrated together with the NTCs in one block, U ≈ ±0.1 °C is expected [E].

## 8. DHT22 (AM2302)

Datasheet (Aosong) [D]:

- temperature: accuracy ±0.5 °C, resolution 0.1 °C, repeatability ±0.2 °C;
- humidity: accuracy ±2 %RH typ., ±5 %RH max, resolution 0.1 %RH, repeatability ±1 %RH, hysteresis ±0.3 %RH, drift ±0.5 %RH per year.

Measured [M]: noise 0.031 °C and 0.06 %RH (SD from moving average), mostly toggling between adjacent output steps.

The DHT22 lies on the board inside the enclosure. Over 5 h it read 0.93 °C above T5 on average (SD of the difference 0.29 °C), with the MCU die at 35 °C. This is mainly air heated by the electronics and cannot be separated from sensor error with these data. The humidity reading therefore refers to the enclosure air: 1 °C of heating lowers RH by about 6 % of its value (about 1.5 %RH at 25 %RH). Room humidity needs a correction or a remote sensor.

## 9. Open checks

1. **ADC nonlinearity and offset.** Fit 0.1 % resistors on T1–T4: 332 kΩ (≈0 °C), 100 kΩ (≈25 °C), 35.7 kΩ (≈50 °C), each measured with a multimeter. Comparing q with the expected value checks 4.2–4.4 and the input-current model on a static source.
2. **Thermistor type.** Find the part marking or purchase record: R₂₅ and B tolerances set the uncalibrated accuracy directly.
3. **NTC calibration.** Put all thermistors and a reference thermometer in a common metal block (or stirred water in a Dewar), read at two temperatures, store R₂₅ and B per channel with `:CAL:BETA` and save with `:CAL:STOR`.
4. **Self-heating.** Compare an NTC in a sleeve in still air and with a fan: the difference is the self-heating.
5. **Multi-day logging** to replace the 5 h drift estimate with a daily stability figure.
6. **NTC and DS18B20 side by side** to check agreement once the DS18B20 bus is running.

## 10. References

- JCGM 100:2008, Evaluation of measurement data — Guide to the expression of uncertainty in measurement (GUM).
- STMicroelectronics DS12556, STM32H750xB datasheet, "ADC accuracy" table (to be checked for 4.2).
- Analog Devices (Maxim Integrated), DS18B20 datasheet.
- Aosong, AM2302 (DHT22) datasheet.
- Schematic: `hardware/kicad_rev0.8_H750/thermometer.kicad_sch` (R1–R7 100 kΩ 0.1 %, TCR ≤ 25 ppm/K; R11–R16 1 kΩ; C1–C6 100 nF).
- Firmware: `firmware_h750/Core/Src/sensor_math.c` (measurement equation and correction), `firmware_h750/Core/Inc/adc_engine.h` (window settings).
- Conversion-rate experiment: `firmware_h750/README.md`, version 0.9.1.

## 11. Budget script

```python
import math
T25 = 298.15; B = 3950.; Rt = 100e3; R25 = 100e3; Rser = 1e3; LSB = 1 / 65536
f = 128 * 50; C = 4e-12; qr = 0.196; r3 = math.sqrt(3)

def budget(t, noise=0.014):
    T = t + 273.15
    R = R25 * math.exp(B * (1 / T - 1 / T25)); q = R / (R + Rt)
    Sq = T * T / (B * q * (1 - q))       # K per unit of q
    SR = T * T / B                       # K per relative error of R
    SB = abs(T * (1 - T / T25))          # K per relative error of B
    off = Sq * f * C * (Rt * q + Rser) * (q - qr)   # uncorrected offset, K
    P = (3.3 * R / (R + Rt)) ** 2 / R
    return {
        'noise': noise, 'INL': Sq * 10 * LSB / r3, 'ADC gain/offset': Sq * 200e-6 * q / r3,
        'correction residual': 0.25 * off / r3, 'Rtop tolerance': SR * 1e-3 / r3,
        'Rtop TCR': SR * 125e-6 / r3, 'Rtop stability': SR * 5e-4 / r3,
        'R25': SR * 1e-2 / r3, 'B': SB * 1e-2 / r3, 'model': 0.05 / r3,
        'self-heating': P / 1e-3 / r3, 'drift': Sq * 7.6e-6 * 24 * 0.5 / r3,
    }

for t in (15, 20, 25, 30, 35):
    u = budget(t)
    uc = math.sqrt(sum(v * v for v in u.values()))
    print(t, f"u_c = {uc * 1e3:.0f} mK, U = ±{2 * uc:.2f} °C")
```
