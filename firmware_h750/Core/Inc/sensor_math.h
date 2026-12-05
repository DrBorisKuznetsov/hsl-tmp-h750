/*
 * Pure computations without HAL or register access: 1-Wire CRC, DHT22 frame decoding,
 * DS18B20 code conversion, ADC sample statistics, ratio and ppm.
 * Used by the firmware and by host unit tests (tests/host).
 */
#ifndef SENSOR_MATH_H
#define SENSOR_MATH_H

#include <stdint.h>

/* CRC-8 Maxim/Dallas (polynomial x^8+x^5+x^4+1, 0x8C reflected), initial value 0.
 * For a block including its CRC the result is 0. */
uint8_t sm_crc8_maxim(const uint8_t *buf, int len);

/* DHT22 frame checksum: low byte of the sum of the first four bytes */
uint8_t sm_dht22_checksum(const uint8_t raw[5]);

/* Decode a DHT22 frame (40 bits). 1 = checksum OK, rh in %, temp_c in °C; 0 = checksum error
 * (rh and temp_c unchanged). */
int sm_dht22_decode(const uint8_t raw[5], double *rh, double *temp_c);

/* Convert a raw DS18x20 code to °C. family = first ROM byte, config = scratchpad byte 4.
 * res_bits (may be NULL) = resolution, bits. */
double sm_ds18b20_temp(int16_t raw, uint8_t family, uint8_t config, uint8_t *res_bits);

/* Mean and SD of one sample from the sum and sum of squares of n samples (n > 0) */
void sm_stats(double sum, double sum2, uint32_t n, double *mean, double *sd);

/* Ratio of the node voltage to VREF+ from a 16-bit ADC code.
 * Provisional formula (code + 0.5) / 65536: middle of the code step. The only place where
 * code-to-ratio conversion is defined; after calibration against REF it will be replaced here. */
double sm_adc_ratio(double code);

/* Deviation of the ratio from the nominal 0.5 (divider R6 = R7), ppm */
double sm_ppm_from_half(double ratio);

/* VDDA from VREFINT: vref_cal_mv = calibration voltage (mV), cal = factory code,
 * code = measured mean code. 0 when code <= 0. */
double sm_vdda(double vref_cal_mv, uint16_t cal, double code);

/* ---------- NTC in a divider: R_top from VREF+ to the node, NTC from the node to AGND ---------- */

#define SM_T0_K          273.15
#define SM_T25_K         298.15
#define SM_Q_OPEN        0.985     /* q above: NTC open */
#define SM_Q_SHORT       0.015     /* q below: short */
#define SM_REF_DRIFT_PPM 2000.0    /* |REF deviation from 0.5| above: drift */

/* Lower leg resistance from ratio q: R = R_top * q / (1 - q).
 * Returns 0 for q <= 0, HUGE_VAL for q >= 1. */
double sm_ntc_resistance(double q, double r_top);

/* NTC temperature by the BETA model, °C: 1/T = 1/T25 + ln(R/R25)/B */
double sm_ntc_beta_temp(double r, double r25, double beta);

/* Inverse: NTC resistance at temperature t_c, Ω */
double sm_ntc_beta_resistance(double t_c, double r25, double beta);

/* ---------- Offset correction for the average ADC input current (SPP experiment 2026-12-04) ----------
 * Each conversion recharges the sampling capacitor C from the level q_r·VREF to the input;
 * the average current flows through the source resistance Rth and shifts the ratio:
 *   q_meas = q - f·C·Rth·(q - q_r),   Rth = R_top·q + R_ser
 * (R_top || lower leg = R_top·q by Thevenin; R_ser = 1 kΩ filter resistor at the pin).
 * f = conversions per second within the channel window (SPP · mains frequency · OVS). The model was checked
 * on REF and unused channels (tools/adc_offset.py uses the same formula). */
#define SM_ADC_CS_DEFAULT  4.0e-12   /* F */
#define SM_ADC_QR_DEFAULT  0.196
#define SM_ADC_RSER        1000.0    /* Ω */

/* Corrected q from the measured one (four iterations). q outside (0, 1) or f·C <= 0: unchanged. */
double sm_adc_corr_q(double q_meas, double f_conv, double c_s, double q_r, double r_top,
                     double r_ser);

enum {
  SM_ST_OK = 0,
  SM_ST_OPEN,
  SM_ST_SHORT,
  SM_ST_DRIFT,
  SM_ST_OFF,
};

/* Divider channel state from q; for REF (is_ref) also drift from 0.5 */
int sm_channel_status(double q, int is_ref);
const char *sm_status_str(int st);

/* ---------- integration window, a multiple of the mains period ---------- */

typedef struct {
  uint32_t ticks_per_sample;  /* ADC trigger period, timer ticks */
  uint32_t samples;           /* samples in the window */
  uint64_t window_ticks;      /* window length, timer ticks */
  double   window_s;          /* window length, s */
} sm_window_t;

/* Window plan: timer_hz = timer clock, line_hz = 50 or 60, nplc = number of mains periods,
 * samples_per_plc = samples per period. 1 = exact plan (all divisions are integer, timer
 * period not longer than 65536 ticks and not shorter than min_ticks); 0 = no such plan. */
int sm_window_plan(uint32_t timer_hz, uint32_t line_hz, uint32_t nplc,
                   uint32_t samples_per_plc, uint32_t min_ticks, sm_window_t *w);

/* ---------- hardware ADC oversampling ---------- */

/* H7 ADC sampling time in half-cycles: 1.5 2.5 8.5 16.5 32.5 64.5 387.5 810.5 cycles
 * (index 0..7 = SMP field code). A 16-bit conversion adds 8.5 cycles. */
#define SM_SMP_N          8
#define SM_CONV16_HALF    17U
extern const uint16_t sm_smp_half[SM_SMP_N];

typedef struct {
  uint32_t ratio;           /* conversions per trigger (1 = no oversampling) */
  int      smp;             /* sampling time index 0..7 */
  double   burst_s;         /* duration of a burst of `ratio` conversions, s */
} sm_ovs_t;

/* Longest sampling time at which a burst of `ratio` conversions at adc_hz
 * fits into budget_s (part of the trigger period). ratio is a power of two 1..1024,
 * smp_max is the largest allowed index. 1 = plan found; 0 = none. */
int sm_ovs_plan(uint32_t adc_hz, uint32_t ratio, double budget_s, int smp_max, sm_ovs_t *o);

/* Sum of `ratio` 16-bit codes in the data register (shift 0) -> mean code */
double sm_ovs_code(uint32_t acc, uint32_t ratio);

/* ---------- die temperature sensor ---------- */

/* T = (t2 - t1) / (cal2 - cal1) * (code * vdda / vcal - cal1) + t1; 16-bit codes, vcal in V */
double sm_mcu_temp(double code, double vdda, double vcal, uint16_t cal1, uint16_t cal2,
                   double t1, double t2);

/* ---------- per-mains-period means within a window ---------- */

/* Mean and SD (n - 1) of the values; SD 0 for n < 2 */
void sm_mean_sd(const double *x, int n, double *mean, double *sd);

/* Median (n <= 16), the array is not modified */
double sm_median(const double *x, int n);

/* Hampel rejection: |x - median| > max(k * 1.4826 * MAD, floor). Only when
 * n >= SM_HAMPEL_MIN_N (MAD over fewer values is too unstable).
 * rejected[i] = 1 for rejected values (may be NULL); *mean_kept = mean of the rest.
 * Returns the number rejected. 0.9: k = 5, floor 3 LSB (owner's decision). */
#define SM_HAMPEL_K      5.0
#define SM_HAMPEL_FLOOR  3.0
#define SM_HAMPEL_MIN_N  5
int sm_hampel(const double *x, int n, double k, double floor_abs, uint8_t *rejected,
              double *mean_kept);

/* ---------- DS18B20: scratchpad check ---------- */

enum {
  SM_DS_OK = 0,
  SM_DS_CRC,      /* scratchpad CRC mismatch */
  SM_DS_ZERO,     /* all 9 bytes are 0 (CRC too): the sensor did not answer, line held low */
  SM_DS_POR,      /* 85.0 °C: power-up value, no conversion happened */
};

/* Check a scratchpad (9 bytes) and convert to °C: family = first ROM byte.
 * raw, t_c, res_bits are filled only for SM_DS_OK (res_bits may be NULL). */
int sm_ds18b20_check(const uint8_t sp[9], uint8_t family, int16_t *raw, double *t_c,
                     uint8_t *res_bits);
const char *sm_ds_status_str(int st);

/* ---------- DHT22: frame from falling-edge timestamps ---------- */

/* After the host releases the line: edge F0 starts the sensor response (80 µs low + 80 µs high),
 * F1 starts bit 0; bit i is given by the interval F(i+2) - F(i+1): 50 µs low + 26..28 µs high
 * (bit 0, about 77 µs) or 70 µs high (bit 1, about 120 µs). 42 edges in total. */
#define SM_DHT_FALLS        42
#define SM_DHT_BIT_SPLIT_US 98U       /* 0/1 threshold */
enum {
  SM_DHT_OK = 0,
  SM_DHT_NO_RESP,  /* no edges */
  SM_DHT_SHORT,    /* fewer than 42 edges: frame cut short */
  SM_DHT_FRAME,    /* interval out of tolerance or extra edges */
  SM_DHT_CRC,      /* checksum */
};
/* t = cycle counter values (with wraparound), ticks_per_us = ticks per µs */
int sm_dht22_from_falls(const uint32_t *t, int n, uint32_t ticks_per_us, uint8_t raw[5]);

#endif /* SENSOR_MATH_H */
