/*
 * Pure computations for the sensor and ADC drivers (see sensor_math.h).
 * Formulas moved unchanged from ow.c, dht22.c, meas.c and main.c of firmware 0.5.
 */
#include "sensor_math.h"
#include <math.h>

uint8_t sm_crc8_maxim(const uint8_t *buf, int len)
{
  uint8_t crc = 0;
  for (int i = 0; i < len; i++) {
    uint8_t in = buf[i];
    for (int b = 0; b < 8; b++) {
      uint8_t mix = (uint8_t)((crc ^ in) & 1U);
      crc >>= 1;
      if (mix) {
        crc ^= 0x8CU;
      }
      in >>= 1;
    }
  }
  return crc;
}

uint8_t sm_dht22_checksum(const uint8_t raw[5])
{
  return (uint8_t)(raw[0] + raw[1] + raw[2] + raw[3]);
}

int sm_dht22_decode(const uint8_t raw[5], double *rh, double *temp_c)
{
  if (sm_dht22_checksum(raw) != raw[4]) {
    return 0;
  }
  uint16_t rh10 = (uint16_t)(((uint16_t)raw[0] << 8) | raw[1]);
  uint16_t traw = (uint16_t)(((uint16_t)raw[2] << 8) | raw[3]);
  int16_t t10 = (int16_t)(traw & 0x7FFFU);
  if (traw & 0x8000U) {
    t10 = (int16_t)-t10;
  }
  *rh = (double)rh10 / 10.0;
  *temp_c = (double)t10 / 10.0;
  return 1;
}

double sm_ds18b20_temp(int16_t raw, uint8_t family, uint8_t config, uint8_t *res_bits)
{
  uint8_t bits;
  double t;
  if (family == 0x10U) {
    /* DS18S20: 0.5 °C step (9 bits) */
    bits = 9U;
    t = (double)raw / 2.0;
  } else {
    /* DS18B20 (0x28), DS1822 (0x22): 9..12 bits, 0.0625 °C step */
    bits = (uint8_t)(9U + ((config >> 5) & 3U));
    t = (double)raw / 16.0;
  }
  if (res_bits) {
    *res_bits = bits;
  }
  return t;
}

void sm_stats(double sum, double sum2, uint32_t n, double *mean, double *sd)
{
  double m = sum / n;
  double var = sum2 / n - m * m;
  *mean = m;
  *sd = var > 0 ? sqrt(var) : 0.0;
}

double sm_adc_ratio(double code)
{
  return (code + 0.5) / 65536.0;
}

double sm_ppm_from_half(double ratio)
{
  return (ratio / 0.5 - 1.0) * 1e6;
}

double sm_vdda(double vref_cal_mv, uint16_t cal, double code)
{
  return (code > 0) ? (vref_cal_mv / 1000.0) * cal / code : 0.0;
}

double sm_ntc_resistance(double q, double r_top)
{
  if (q <= 0.0) {
    return 0.0;
  }
  if (q >= 1.0) {
    return HUGE_VAL;
  }
  return r_top * q / (1.0 - q);
}

double sm_ntc_beta_temp(double r, double r25, double beta)
{
  double inv_t = 1.0 / SM_T25_K + log(r / r25) / beta;
  return 1.0 / inv_t - SM_T0_K;
}

double sm_adc_corr_q(double q_meas, double f_conv, double c_s, double q_r, double r_top,
                     double r_ser)
{
  if (!(q_meas > 0.0 && q_meas < 1.0) || !(f_conv * c_s > 0.0)) {
    return q_meas;
  }
  double q = q_meas;
  for (int i = 0; i < 4; i++) {
    double k = f_conv * c_s * (r_top * q + r_ser);
    q = q_meas + k * (q - q_r);
  }
  return q;
}

double sm_ntc_beta_resistance(double t_c, double r25, double beta)
{
  return r25 * exp(beta * (1.0 / (t_c + SM_T0_K) - 1.0 / SM_T25_K));
}

int sm_channel_status(double q, int is_ref)
{
  if (q > SM_Q_OPEN) {
    return SM_ST_OPEN;
  }
  if (q < SM_Q_SHORT) {
    return SM_ST_SHORT;
  }
  if (is_ref && fabs(sm_ppm_from_half(q)) > SM_REF_DRIFT_PPM) {
    return SM_ST_DRIFT;
  }
  return SM_ST_OK;
}

const char *sm_status_str(int st)
{
  switch (st) {
    case SM_ST_OK:    return "OK";
    case SM_ST_OPEN:  return "OPEN";
    case SM_ST_SHORT: return "SHORT";
    case SM_ST_DRIFT: return "DRIFT";
    case SM_ST_OFF:   return "OFF";
    default:          return "?";
  }
}

int sm_window_plan(uint32_t timer_hz, uint32_t line_hz, uint32_t nplc,
                   uint32_t samples_per_plc, uint32_t min_ticks, sm_window_t *w)
{
  if (line_hz == 0U || nplc == 0U || samples_per_plc == 0U) {
    return 0;
  }
  if (timer_hz % line_hz != 0U) {
    return 0;
  }
  uint32_t ticks_per_plc = timer_hz / line_hz;
  if (ticks_per_plc % samples_per_plc != 0U) {
    return 0;
  }
  uint32_t tps = ticks_per_plc / samples_per_plc;
  if (tps > 65536U || tps < min_ticks) {
    return 0;
  }
  w->ticks_per_sample = tps;
  w->samples = nplc * samples_per_plc;
  w->window_ticks = (uint64_t)tps * w->samples;
  w->window_s = (double)w->window_ticks / (double)timer_hz;
  return 1;
}

const uint16_t sm_smp_half[SM_SMP_N] = { 3U, 5U, 17U, 33U, 65U, 129U, 775U, 1621U };

int sm_ovs_plan(uint32_t adc_hz, uint32_t ratio, double budget_s, int smp_max, sm_ovs_t *o)
{
  if (adc_hz == 0U || ratio == 0U || ratio > 1024U || (ratio & (ratio - 1U)) != 0U) {
    return 0;
  }
  if (smp_max >= SM_SMP_N) {
    smp_max = SM_SMP_N - 1;
  }
  for (int i = smp_max; i >= 0; i--) {
    double t = (double)ratio * (double)(sm_smp_half[i] + SM_CONV16_HALF) / 2.0 / (double)adc_hz;
    if (t <= budget_s) {
      o->ratio = ratio;
      o->smp = i;
      o->burst_s = t;
      return 1;
    }
  }
  return 0;
}

double sm_ovs_code(uint32_t acc, uint32_t ratio)
{
  return ratio ? (double)acc / (double)ratio : 0.0;
}

double sm_mcu_temp(double code, double vdda, double vcal, uint16_t cal1, uint16_t cal2,
                   double t1, double t2)
{
  if (cal2 == cal1 || vcal <= 0.0) {
    return 0.0;
  }
  double scaled = code * vdda / vcal;
  return (t2 - t1) / ((double)cal2 - (double)cal1) * (scaled - (double)cal1) + t1;
}

void sm_mean_sd(const double *x, int n, double *mean, double *sd)
{
  double m = 0.0, v = 0.0;
  for (int i = 0; i < n; i++) {
    m += x[i];
  }
  m = (n > 0) ? m / n : 0.0;
  for (int i = 0; i < n; i++) {
    v += (x[i] - m) * (x[i] - m);
  }
  *mean = m;
  *sd = (n > 1) ? sqrt(v / (n - 1)) : 0.0;
}

double sm_median(const double *x, int n)
{
  double a[16];
  if (n <= 0) {
    return 0.0;
  }
  if (n > 16) {
    n = 16;
  }
  for (int i = 0; i < n; i++) {
    double v = x[i];
    int j = i;
    while (j > 0 && a[j - 1] > v) {
      a[j] = a[j - 1];
      j--;
    }
    a[j] = v;
  }
  return (n & 1) ? a[n / 2] : 0.5 * (a[n / 2 - 1] + a[n / 2]);
}

int sm_hampel(const double *x, int n, double k, double floor_abs, uint8_t *rejected,
              double *mean_kept)
{
  double dev[16];
  int nrej = 0;
  if (n > 16) {
    n = 16;
  }
  double med = sm_median(x, n);
  for (int i = 0; i < n; i++) {
    dev[i] = fabs(x[i] - med);
    if (rejected) {
      rejected[i] = 0;
    }
  }
  double mad = sm_median(dev, n);
  double lim = k * 1.4826 * mad;
  if (lim < floor_abs) {
    lim = floor_abs;
  }
  double sum = 0.0;
  int kept = 0;
  for (int i = 0; i < n; i++) {
    if (n >= SM_HAMPEL_MIN_N && dev[i] > lim) {
      nrej++;
      if (rejected) {
        rejected[i] = 1;
      }
    } else {
      sum += x[i];
      kept++;
    }
  }
  *mean_kept = kept ? sum / kept : med;
  return nrej;
}

int sm_ds18b20_check(const uint8_t sp[9], uint8_t family, int16_t *raw, double *t_c,
                     uint8_t *res_bits)
{
  int zero = 1;
  for (int i = 0; i < 9; i++) {
    if (sp[i] != 0U) {
      zero = 0;
    }
  }
  if (zero) {
    return SM_DS_ZERO;
  }
  if (sm_crc8_maxim(sp, 9) != 0U) {
    return SM_DS_CRC;
  }
  int16_t r = (int16_t)((uint16_t)sp[0] | ((uint16_t)sp[1] << 8));
  /* 85.0 °C: 0x0550 (DS18B20, 1/16 °C) or 0x00AA (DS18S20, 1/2 °C) */
  if ((family == 0x10U && r == 0x00AA) || (family != 0x10U && r == 0x0550)) {
    return SM_DS_POR;
  }
  *raw = r;
  *t_c = sm_ds18b20_temp(r, family, sp[4], res_bits);
  return SM_DS_OK;
}

const char *sm_ds_status_str(int st)
{
  switch (st) {
    case SM_DS_OK:   return "ok";
    case SM_DS_CRC:  return "crc";
    case SM_DS_ZERO: return "zero";
    case SM_DS_POR:  return "por85";
    default:         return "?";
  }
}

int sm_dht22_from_falls(const uint32_t *t, int n, uint32_t ticks_per_us, uint8_t raw[5])
{
  for (int i = 0; i < 5; i++) {
    raw[i] = 0;
  }
  if (n <= 0) {
    return SM_DHT_NO_RESP;
  }
  if (n < SM_DHT_FALLS) {
    return SM_DHT_SHORT;
  }
  if (n > SM_DHT_FALLS || ticks_per_us == 0U) {
    return SM_DHT_FRAME;
  }
  /* response: 80 + 80 µs (tolerance 120..220) */
  uint32_t resp = (uint32_t)(t[1] - t[0]) / ticks_per_us;
  if (resp < 120U || resp > 220U) {
    return SM_DHT_FRAME;
  }
  for (int i = 0; i < 40; i++) {
    uint32_t us = (uint32_t)(t[i + 2] - t[i + 1]) / ticks_per_us;
    if (us < 55U || us > 170U) {
      return SM_DHT_FRAME;
    }
    if (us > SM_DHT_BIT_SPLIT_US) {
      raw[i >> 3] |= (uint8_t)(1U << (7 - (i & 7)));
    }
  }
  return (sm_dht22_checksum(raw) == raw[4]) ? SM_DHT_OK : SM_DHT_CRC;
}
