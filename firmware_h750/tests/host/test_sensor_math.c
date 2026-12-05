/*
 * Host unit tests of Core/Src/sensor_math.c.
 * Reference values come from instrument replies (firmware 0.5 log) and datasheets.
 */
#include <string.h>
#include "minitest.h"
#include "sensor_math.h"

/* ---------- CRC-8 Maxim ---------- */

MT_TEST(crc8_check_string)
{
  /* Check value of CRC-8/MAXIM for "123456789" */
  const uint8_t s[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
  MT_ASSERT_EQ_INT(0xA1, sm_crc8_maxim(s, 9));
}

MT_TEST(crc8_empty_is_zero)
{
  MT_ASSERT_EQ_INT(0, sm_crc8_maxim((const uint8_t *)"", 0));
}

MT_TEST(crc8_rom_of_board_sensor)
{
  /* ROM of the sensor on the board (OW?): 28DDB44D0600006C, the last byte is the CRC */
  const uint8_t rom[8] = { 0x28, 0xDD, 0xB4, 0x4D, 0x06, 0x00, 0x00, 0x6C };
  MT_ASSERT_EQ_INT(0x6C, sm_crc8_maxim(rom, 7));
  MT_ASSERT_EQ_INT(0, sm_crc8_maxim(rom, 8));
}

MT_TEST(crc8_rom_app_note_example)
{
  /* Example from Maxim AN27: 02 1C B8 01 00 00 00 | A2 */
  const uint8_t rom[8] = { 0x02, 0x1C, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xA2 };
  MT_ASSERT_EQ_INT(0, sm_crc8_maxim(rom, 8));
}

MT_TEST(crc8_detects_single_bit_error)
{
  uint8_t rom[8] = { 0x28, 0xDD, 0xB4, 0x4D, 0x06, 0x00, 0x00, 0x6C };
  for (int byte = 0; byte < 8; byte++) {
    for (int bit = 0; bit < 8; bit++) {
      rom[byte] ^= (uint8_t)(1U << bit);
      MT_ASSERT(sm_crc8_maxim(rom, 8) != 0);
      rom[byte] ^= (uint8_t)(1U << bit);
    }
  }
}

/* ---------- DHT22 ---------- */

MT_TEST(dht22_board_frame)
{
  /* Instrument reply: DHT22 RH=33.2% T=25.4C raw=014C00FE4B */
  const uint8_t raw[5] = { 0x01, 0x4C, 0x00, 0xFE, 0x4B };
  double rh = -1, t = -1;
  MT_ASSERT_EQ_INT(0x4B, sm_dht22_checksum(raw));
  MT_ASSERT_EQ_INT(1, sm_dht22_decode(raw, &rh, &t));
  MT_ASSERT_NEAR(33.2, rh, 1e-9);
  MT_ASSERT_NEAR(25.4, t, 1e-9);
}

MT_TEST(dht22_negative_temperature)
{
  /* The temperature MSB is the sign: 0x8065 = -10.1 °C; RH 0x028C = 65.2 % */
  const uint8_t raw[5] = { 0x02, 0x8C, 0x80, 0x65, 0x73 };
  double rh = 0, t = 0;
  MT_ASSERT_EQ_INT(1, sm_dht22_decode(raw, &rh, &t));
  MT_ASSERT_NEAR(65.2, rh, 1e-9);
  MT_ASSERT_NEAR(-10.1, t, 1e-9);
}

MT_TEST(dht22_checksum_wraps_and_errors)
{
  const uint8_t ok[5] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFC };   /* 0x3FC -> 0xFC */
  const uint8_t bad[5] = { 0x01, 0x4C, 0x00, 0xFE, 0x4C };
  double rh = 123.0, t = 456.0;
  MT_ASSERT_EQ_INT(0xFC, sm_dht22_checksum(ok));
  MT_ASSERT_EQ_INT(0, sm_dht22_decode(bad, &rh, &t));
  MT_ASSERT_NEAR(123.0, rh, 0);   /* on error the values are untouched */
  MT_ASSERT_NEAR(456.0, t, 0);
}

/* ---------- DS18x20 ---------- */

MT_TEST(ds18b20_board_reading)
{
  /* Instrument reply: T=25.5000C raw=0x0198 res=12b; default config byte 0x7F */
  uint8_t bits = 0;
  MT_ASSERT_NEAR(25.5, sm_ds18b20_temp(0x0198, 0x28, 0x7F, &bits), 1e-12);
  MT_ASSERT_EQ_INT(12, bits);
}

MT_TEST(ds18b20_datasheet_points)
{
  uint8_t bits = 0;
  MT_ASSERT_NEAR(125.0, sm_ds18b20_temp(0x07D0, 0x28, 0x7F, NULL), 1e-12);
  MT_ASSERT_NEAR(-10.125, sm_ds18b20_temp(-162 /* 0xFF5E */, 0x28, 0x7F, NULL), 1e-12);
  MT_ASSERT_NEAR(-55.0, sm_ds18b20_temp(-880 /* 0xFC90 */, 0x28, 0x7F, NULL), 1e-12);
  MT_ASSERT_NEAR(0.0, sm_ds18b20_temp(0, 0x28, 0x1F, &bits), 0);
  MT_ASSERT_EQ_INT(9, bits);
  sm_ds18b20_temp(0, 0x22, 0x3F, &bits);
  MT_ASSERT_EQ_INT(10, bits);
  sm_ds18b20_temp(0, 0x28, 0x5F, &bits);
  MT_ASSERT_EQ_INT(11, bits);
}

MT_TEST(ds18s20_half_degree)
{
  uint8_t bits = 0;
  MT_ASSERT_NEAR(25.0, sm_ds18b20_temp(0x0032, 0x10, 0xFF, &bits), 1e-12);
  MT_ASSERT_EQ_INT(9, bits);
  MT_ASSERT_NEAR(-0.5, sm_ds18b20_temp(-1 /* 0xFFFF */, 0x10, 0x00, NULL), 1e-12);
}

/* ---------- statistics and ADC ---------- */

MT_TEST(stats_mean_sd)
{
  double mean = 0, sd = 0;
  sm_stats(1 + 2 + 3 + 4, 1 + 4 + 9 + 16, 4, &mean, &sd);
  MT_ASSERT_NEAR(2.5, mean, 1e-12);
  MT_ASSERT_NEAR(1.118033988749895, sd, 1e-12);
}

MT_TEST(stats_constant_gives_zero_sd)
{
  double mean = 0, sd = -1;
  double v = 65535.0;
  sm_stats(256 * v, 256 * v * v, 256, &mean, &sd);
  MT_ASSERT_NEAR(65535.0, mean, 1e-9);
  MT_ASSERT(sd >= 0.0 && sd < 1e-3);   /* negative variance from rounding -> 0 */
}

MT_TEST(adc_ratio_and_ppm)
{
  /* Since 0.8: middle of the code step, q = (code + 0.5) / 65536 */
  MT_ASSERT_NEAR(0.5, sm_adc_ratio(32767.5), 0);
  MT_ASSERT_NEAR(0.5 / 65536.0, sm_adc_ratio(0.0), 0);
  MT_ASSERT_NEAR(1.0 - 0.5 / 65536.0, sm_adc_ratio(65535.0), 0);
  MT_ASSERT_NEAR(0.0, sm_ppm_from_half(0.5), 0);
  MT_ASSERT_NEAR(1000.0, sm_ppm_from_half(0.5005), 1e-6);
  /* Instrument reply 0.5: REF code=32741.58 dev=-806ppm (without the 0.5-code offset) */
  double r = sm_adc_ratio(32741.58);
  MT_ASSERT_NEAR((32741.58 + 0.5) / 65536.0, r, 1e-15);
  MT_ASSERT_NEAR(-806.0 + 0.5 / 32768.0 * 1e6, sm_ppm_from_half(r), 0.5);
}

MT_TEST(vdda_from_vrefint)
{
  /* Instrument reply: VREFINT code=23917.6 cal=24204 VDDA=3.33952V */
  MT_ASSERT_NEAR(3.33952, sm_vdda(3300, 24204, 23917.6), 5e-6);
  MT_ASSERT_NEAR(3.3, sm_vdda(3300, 24204, 24204.0), 1e-12);
  MT_ASSERT_NEAR(0.0, sm_vdda(3300, 24204, 0.0), 0);
  MT_ASSERT_NEAR(0.0, sm_vdda(3300, 24204, -1.0), 0);
}

#include "ntc_reference.h"

MT_TEST(ntc_beta_vs_python_reference)
{
  /* -20..+80 °C in 0.5 °C steps: R -> T and q -> R -> T within 1 mK */
  double worst_r = 0.0, worst_q = 0.0;
  for (unsigned i = 0; i < NTC_REF_N; i++) {
    const ntc_ref_t *p = &ntc_ref[i];
    double t1 = sm_ntc_beta_temp(p->r_ohm, 100000.0, 3950.0);
    double r = sm_ntc_resistance(p->q, 100000.0);
    double t2 = sm_ntc_beta_temp(r, 100000.0, 3950.0);
    if (fabs(t1 - p->t_c) > worst_r) worst_r = fabs(t1 - p->t_c);
    if (fabs(t2 - p->t_c) > worst_q) worst_q = fabs(t2 - p->t_c);
    MT_ASSERT_NEAR(p->r_ohm, sm_ntc_beta_resistance(p->t_c, 100000.0, 3950.0), p->r_ohm * 1e-12);
  }
  MT_ASSERT_EQ_INT(201, (long long)NTC_REF_N);
  MT_ASSERT(worst_r < 1e-3);
  MT_ASSERT(worst_q < 1e-3);
  printf("     worst |dT|: R->T %.2e K, q->R->T %.2e K\n", worst_r, worst_q);
}

MT_TEST(adc_corr_model)
{
  const double f = 128.0 * 50.0, cs = SM_ADC_CS_DEFAULT, qr = SM_ADC_QR_DEFAULT;
  /* Like tools/adc_offset.py on roomlog data of 2026-12-04: REF 0.4997425 -> 0.5001397 */
  MT_ASSERT_NEAR(0.5001397, sm_adc_corr_q(0.4997425, f, cs, qr, 100000.0, SM_ADC_RSER), 2e-7);
  /* Inverse problem: forward model, then the correction returns the true q */
  const double qs[] = { 0.05, 0.196, 0.3, 0.5, 0.539, 0.8, 0.99 };
  for (unsigned i = 0; i < sizeof(qs) / sizeof(qs[0]); i++) {
    double q = qs[i];
    double meas = q - f * cs * (100000.0 * q + SM_ADC_RSER) * (q - qr);
    MT_ASSERT_NEAR(q, sm_adc_corr_q(meas, f, cs, qr, 100000.0, SM_ADC_RSER), 1e-8);
  }
  /* Sign: above q_r the measured value is low, below it is high; no correction at q_r */
  MT_ASSERT(sm_adc_corr_q(0.5, f, cs, qr, 1e5, 1e3) > 0.5);
  MT_ASSERT(sm_adc_corr_q(0.1, f, cs, qr, 1e5, 1e3) < 0.1);
  MT_ASSERT_NEAR(qr, sm_adc_corr_q(qr, f, cs, qr, 1e5, 1e3), 1e-12);
  /* The correction is nearly proportional to frequency (k·dq is second order): SPP 16 is ~8 times smaller */
  double d128 = sm_adc_corr_q(0.5, f, cs, qr, 1e5, 1e3) - 0.5;
  double d16 = sm_adc_corr_q(0.5, f / 8.0, cs, qr, 1e5, 1e3) - 0.5;
  MT_ASSERT_NEAR(8.0, d128 / d16, 0.05);
  /* Outside (0, 1) and with zero parameters: unchanged */
  MT_ASSERT_NEAR(0.0, sm_adc_corr_q(0.0, f, cs, qr, 1e5, 1e3), 0.0);
  MT_ASSERT_NEAR(1.0, sm_adc_corr_q(1.0, f, cs, qr, 1e5, 1e3), 0.0);
  MT_ASSERT_NEAR(0.5, sm_adc_corr_q(0.5, f, 0.0, qr, 1e5, 1e3), 0.0);
  MT_ASSERT_NEAR(0.5, sm_adc_corr_q(0.5, 0.0, cs, qr, 1e5, 1e3), 0.0);
}

MT_TEST(ntc_25c_and_divider_edges)
{
  MT_ASSERT_NEAR(25.0, sm_ntc_beta_temp(100000.0, 100000.0, 3950.0), 1e-9);
  MT_ASSERT_NEAR(100000.0, sm_ntc_resistance(0.5, 100000.0), 1e-6);
  MT_ASSERT_NEAR(0.0, sm_ntc_resistance(0.0, 100000.0), 0);
  MT_ASSERT_NEAR(0.0, sm_ntc_resistance(-0.1, 100000.0), 0);
  MT_ASSERT(sm_ntc_resistance(1.0, 100000.0) == HUGE_VAL);
  /* Channel RTOP: with R_top = 99 900 Ω and q = 0.5, R = 99 900 */
  MT_ASSERT_NEAR(99900.0, sm_ntc_resistance(0.5, 99900.0), 1e-6);
}

MT_TEST(channel_status_thresholds)
{
  MT_ASSERT_EQ_INT(SM_ST_OK, sm_channel_status(0.5, 0));
  MT_ASSERT_EQ_INT(SM_ST_OK, sm_channel_status(0.985, 0));
  MT_ASSERT_EQ_INT(SM_ST_OPEN, sm_channel_status(0.98501, 0));
  MT_ASSERT_EQ_INT(SM_ST_OPEN, sm_channel_status(0.9977, 0));     /* T1..T4 without NTC on the bench */
  MT_ASSERT_EQ_INT(SM_ST_OK, sm_channel_status(0.015, 0));
  MT_ASSERT_EQ_INT(SM_ST_SHORT, sm_channel_status(0.01499, 0));
  MT_ASSERT_EQ_INT(SM_ST_OK, sm_channel_status(0.5 * (1 + 1999e-6), 1));
  MT_ASSERT_EQ_INT(SM_ST_DRIFT, sm_channel_status(0.5 * (1 + 2001e-6), 1));
  MT_ASSERT_EQ_INT(SM_ST_DRIFT, sm_channel_status(0.5 * (1 - 2001e-6), 1));
  MT_ASSERT_EQ_INT(SM_ST_OK, sm_channel_status(0.5 * (1 - 2001e-6), 0));  /* drift applies to REF only */
  MT_ASSERT_EQ_INT(SM_ST_OPEN, sm_channel_status(0.99, 1));
  MT_ASSERT(strcmp(sm_status_str(SM_ST_DRIFT), "DRIFT") == 0);
}

MT_TEST(window_plan_exact)
{
  sm_window_t w;
  /* TIM6 from APB1: 120 MHz; 128 samples per mains period */
  MT_ASSERT_EQ_INT(1, sm_window_plan(120000000U, 50U, 5U, 128U, 1000U, &w));
  MT_ASSERT_EQ_INT(18750, w.ticks_per_sample);
  MT_ASSERT_EQ_INT(640, w.samples);
  MT_ASSERT_EQ_INT(12000000, (long long)w.window_ticks);
  MT_ASSERT_NEAR(0.100, w.window_s, 1e-15);
  MT_ASSERT_EQ_INT(1, sm_window_plan(120000000U, 60U, 10U, 128U, 1000U, &w));
  MT_ASSERT_EQ_INT(15625, w.ticks_per_sample);
  MT_ASSERT_NEAR(10.0 / 60.0, w.window_s, 1e-15);
  static const uint32_t nplc[] = { 1, 2, 5, 10, 32 };
  for (unsigned i = 0; i < 5; i++) {
    for (uint32_t hz = 50; hz <= 60; hz += 10) {
      MT_ASSERT_EQ_INT(1, sm_window_plan(120000000U, hz, nplc[i], 128U, 1000U, &w));
      MT_ASSERT_NEAR((double)nplc[i] / hz, w.window_s, 1e-15);
      MT_ASSERT_EQ_INT((long long)120000000ULL * nplc[i] / hz, (long long)w.window_ticks);
    }
  }
  /* REF?: 32 periods of 128 = 4096 samples, as in the old REF? */
  sm_window_plan(120000000U, 50U, 32U, 128U, 1000U, &w);
  MT_ASSERT_EQ_INT(4096, w.samples);
}

MT_TEST(window_plan_rejects_inexact)
{
  sm_window_t w;
  MT_ASSERT_EQ_INT(0, sm_window_plan(64000000U, 60U, 1U, 128U, 1000U, &w));   /* 64e6/60 is not an integer */
  MT_ASSERT_EQ_INT(0, sm_window_plan(120000000U, 50U, 1U, 7U, 1000U, &w));    /* 2,4e6/7 */
  MT_ASSERT_EQ_INT(0, sm_window_plan(120000000U, 50U, 1U, 16U, 1000U, &w));   /* 150000 > 65536 */
  MT_ASSERT_EQ_INT(0, sm_window_plan(120000000U, 50U, 1U, 128U, 20000U, &w)); /* shorter than the ADC needs */
  MT_ASSERT_EQ_INT(0, sm_window_plan(120000000U, 0U, 1U, 128U, 1000U, &w));
  MT_ASSERT_EQ_INT(0, sm_window_plan(120000000U, 50U, 0U, 128U, 1000U, &w));
  /* HSI 64 MHz, 50 Hz: 1 280 000 / 128 = 10000, exact */
  MT_ASSERT_EQ_INT(1, sm_window_plan(64000000U, 50U, 5U, 128U, 1000U, &w));
}

/* ---------- ADC oversampling ---------- */

MT_TEST(ovs_plan_8mhz_60hz_budget)
{
  /* fadc 8 MHz (HSI 64 / 4 / 2 on rev V), trigger period 130.2 µs (60 Hz), 80 % budget */
  const double budget = 0.8 * 15625.0 / 120e6;
  sm_ovs_t o;
  MT_ASSERT_EQ_INT(1, sm_ovs_plan(8000000U, 1U, budget, 7, &o));
  MT_ASSERT_EQ_INT(7, o.smp);                     /* 810.5 cycles: 819 / 8 MHz = 102.4 µs */
  MT_ASSERT_NEAR(102.375e-6, o.burst_s, 1e-12);
  MT_ASSERT_EQ_INT(1, sm_ovs_plan(8000000U, 2U, budget, 7, &o));
  MT_ASSERT_EQ_INT(6, o.smp);                     /* 387.5: 2 x 396 = 792 cycles */
  MT_ASSERT_EQ_INT(1, sm_ovs_plan(8000000U, 4U, budget, 7, &o));
  MT_ASSERT_EQ_INT(5, o.smp);                     /* 64,5: 4 x 73 = 292 */
  MT_ASSERT_EQ_INT(1, sm_ovs_plan(8000000U, 16U, budget, 7, &o));
  MT_ASSERT_EQ_INT(4, o.smp);                     /* 32,5: 16 x 41 = 656 */
  MT_ASSERT_EQ_INT(1, sm_ovs_plan(8000000U, 64U, budget, 7, &o));
  MT_ASSERT_EQ_INT(1, o.smp);                     /* 2.5: 64 x 11 = 704 of 833 */
  MT_ASSERT_EQ_INT(0, sm_ovs_plan(8000000U, 128U, budget, 7, &o));   /* 1280 cycles do not fit */
}

MT_TEST(ovs_plan_limits)
{
  sm_ovs_t o;
  MT_ASSERT_EQ_INT(0, sm_ovs_plan(8000000U, 3U, 1.0, 7, &o));     /* not a power of two */
  MT_ASSERT_EQ_INT(0, sm_ovs_plan(8000000U, 2048U, 1.0, 7, &o));  /* more than 1024 */
  MT_ASSERT_EQ_INT(0, sm_ovs_plan(0U, 1U, 1.0, 7, &o));
  MT_ASSERT_EQ_INT(1, sm_ovs_plan(8000000U, 1024U, 1.0, 7, &o));
  MT_ASSERT_EQ_INT(7, o.smp);
  MT_ASSERT_EQ_INT(1, sm_ovs_plan(8000000U, 1U, 1.0, 3, &o));     /* upper limit */
  MT_ASSERT_EQ_INT(3, o.smp);
}

MT_TEST(ovs_code_from_sum)
{
  /* 1024 samples of 65535 = 26 bits, fits in the 32-bit data register */
  volatile double max_sum = 1024.0 * 65535.0;
  MT_ASSERT(max_sum < 4294967296.0);
  MT_ASSERT_NEAR(65535.0, sm_ovs_code(1024U * 65535U, 1024U), 0);
  MT_ASSERT_NEAR(32768.25, sm_ovs_code(32768U * 4U + 1U, 4U), 0);
  MT_ASSERT_NEAR(1234.0, sm_ovs_code(1234U, 1U), 0);
  /* mean of burst means = mean of all samples for equal bursts */
  MT_ASSERT_NEAR(0.5 * (100.0 + 200.0), 0.5 * (sm_ovs_code(1600U, 16U) + sm_ovs_code(3200U, 16U)), 0);
}

/* ---------- die temperature sensor ---------- */

MT_TEST(mcu_temp_calibration_points)
{
  const uint16_t c1 = 12000U, c2 = 15000U;
  MT_ASSERT_NEAR(30.0, sm_mcu_temp(12000.0, 3.3, 3.3, c1, c2, 30.0, 130.0), 1e-12);
  MT_ASSERT_NEAR(130.0, sm_mcu_temp(15000.0, 3.3, 3.3, c1, c2, 30.0, 130.0), 1e-12);
  MT_ASSERT_NEAR(80.0, sm_mcu_temp(13500.0, 3.3, 3.3, c1, c2, 30.0, 130.0), 1e-12);
  /* at VDDA 3.0 V the code is larger: scaled to 3.3 V */
  MT_ASSERT_NEAR(30.0, sm_mcu_temp(12000.0 * 3.3 / 3.0, 3.0, 3.3, c1, c2, 30.0, 130.0), 1e-9);
  /* rev Y: second point at 110 °C */
  MT_ASSERT_NEAR(70.0, sm_mcu_temp(13500.0, 3.3, 3.3, c1, c2, 30.0, 110.0), 1e-12);
  MT_ASSERT_NEAR(0.0, sm_mcu_temp(13500.0, 3.3, 3.3, c1, c1, 30.0, 130.0), 0);
}

/* ---------- per-mains-period means, Hampel ---------- */

MT_TEST(mean_sd_math)
{
  const double x[5] = { 2.0, 4.0, 4.0, 4.0, 6.0 };
  double m, sd;
  sm_mean_sd(x, 5, &m, &sd);
  MT_ASSERT_NEAR(4.0, m, 1e-12);
  MT_ASSERT_NEAR(1.4142135623730951, sd, 1e-12);   /* sqrt(8 / 4) */
  sm_mean_sd(x, 1, &m, &sd);
  MT_ASSERT_NEAR(2.0, m, 0);
  MT_ASSERT_NEAR(0.0, sd, 0);
}

MT_TEST(median_odd_even)
{
  const double a[5] = { 5.0, 1.0, 4.0, 2.0, 3.0 };
  const double b[4] = { 4.0, 1.0, 3.0, 2.0 };
  MT_ASSERT_NEAR(3.0, sm_median(a, 5), 0);
  MT_ASSERT_NEAR(2.5, sm_median(b, 4), 0);
  MT_ASSERT_NEAR(5.0, a[0], 0);                      /* the input array is unchanged */
}

MT_TEST(hampel_rejects_injected_spike)
{
  double x[10] = { 32768.1, 32768.3, 32767.9, 32768.0, 32768.2,
                   32768.1, 32767.8, 32768.0, 32768.2, 32768.1 };
  uint8_t rej[10];
  double kept;
  x[6] = 32790.0;                                    /* outlier in one period */
  MT_ASSERT_EQ_INT(1, sm_hampel(x, 10, SM_HAMPEL_K, SM_HAMPEL_FLOOR, rej, &kept));
  MT_ASSERT_EQ_INT(1, rej[6]);
  MT_ASSERT_EQ_INT(0, rej[5]);
  MT_ASSERT_NEAR((32768.1 + 32768.3 + 32767.9 + 32768.0 + 32768.2 + 32768.1 + 32768.0 +
                  32768.2 + 32768.1) / 9.0, kept, 1e-9);
}

MT_TEST(hampel_keeps_clean_data)
{
  /* Gaussian noise (SD 1) without outliers: 5 x 1.4826 x MAD is about 5 sigma */
  const double x[10] = { 0.3, -1.2, 0.8, 1.9, -0.4, -1.7, 0.1, 1.1, -0.9, 0.6 };
  double kept, m, sd;
  MT_ASSERT_EQ_INT(0, sm_hampel(x, 10, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept));
  sm_mean_sd(x, 10, &m, &sd);
  MT_ASSERT_NEAR(m, kept, 1e-12);
}

MT_TEST(hampel_small_and_flat)
{
  const double two[2] = { 0.0, 100.0 };
  const double flat[5] = { 7.0, 7.0, 7.0, 7.0, 9.0 };   /* MAD = 0, deviation 2 < 3 LSB */
  double kept;
  MT_ASSERT_EQ_INT(0, sm_hampel(two, 2, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept));
  MT_ASSERT_NEAR(50.0, kept, 0);
  MT_ASSERT_EQ_INT(0, sm_hampel(flat, 5, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept));
  MT_ASSERT_NEAR(7.4, kept, 1e-12);
  MT_ASSERT_EQ_INT(0, sm_hampel(flat, 1, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept));
  MT_ASSERT_NEAR(7.0, kept, 0);
}

MT_TEST(hampel_floor_and_min_n)
{
  double kept;
  uint8_t rej[8];
  /* MAD = 0, deviation 13 LSB > floor: rejected */
  const double flat[5] = { 7.0, 7.0, 7.0, 7.0, 20.0 };
  MT_ASSERT_EQ_INT(1, sm_hampel(flat, 5, SM_HAMPEL_K, SM_HAMPEL_FLOOR, rej, &kept));
  MT_ASSERT_EQ_INT(1, rej[4]);
  MT_ASSERT_NEAR(7.0, kept, 1e-12);
  /* 4 values: below SM_HAMPEL_MIN_N, no rejection */
  MT_ASSERT_EQ_INT(0, sm_hampel(flat + 1, 4, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept));
  MT_ASSERT_NEAR((7.0 * 3 + 20.0) / 4.0, kept, 1e-12);
  /* low noise (MAD 0.1): 2.5 LSB from the median; 5x1.4826xMAD = 0.74, but below the 3 LSB floor */
  const double quiet[6] = { 100.0, 100.1, 99.9, 100.0, 100.1, 102.5 };
  MT_ASSERT_EQ_INT(0, sm_hampel(quiet, 6, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept));
  /* 3.5 LSB: above the floor */
  const double spike[6] = { 100.0, 100.1, 99.9, 100.0, 100.1, 103.5 };
  MT_ASSERT_EQ_INT(1, sm_hampel(spike, 6, SM_HAMPEL_K, SM_HAMPEL_FLOOR, rej, &kept));
  MT_ASSERT_EQ_INT(1, rej[5]);
  /* high noise: the MAD threshold is above 3 LSB, 4.5 sigma is not rejected */
  const double noisy[8] = { 0.0, 2.0, -2.0, 1.0, -1.0, 2.0, -2.0, 8.9 };
  MT_ASSERT_EQ_INT(0, sm_hampel(noisy, 8, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept));
  /* zero floor and k = 5 still reject an obvious outlier */
  const double big[8] = { 0.0, 2.0, -2.0, 1.0, -1.0, 2.0, -2.0, 30.0 };
  MT_ASSERT_EQ_INT(1, sm_hampel(big, 8, SM_HAMPEL_K, 0.0, NULL, &kept));
}

int main(void)
{
  MT_RUN(crc8_check_string);
  MT_RUN(crc8_empty_is_zero);
  MT_RUN(crc8_rom_of_board_sensor);
  MT_RUN(crc8_rom_app_note_example);
  MT_RUN(crc8_detects_single_bit_error);
  MT_RUN(dht22_board_frame);
  MT_RUN(dht22_negative_temperature);
  MT_RUN(dht22_checksum_wraps_and_errors);
  MT_RUN(ds18b20_board_reading);
  MT_RUN(ds18b20_datasheet_points);
  MT_RUN(ds18s20_half_degree);
  MT_RUN(stats_mean_sd);
  MT_RUN(stats_constant_gives_zero_sd);
  MT_RUN(adc_ratio_and_ppm);
  MT_RUN(vdda_from_vrefint);
  MT_RUN(ntc_beta_vs_python_reference);
  MT_RUN(ntc_25c_and_divider_edges);
  MT_RUN(adc_corr_model);
  MT_RUN(channel_status_thresholds);
  MT_RUN(window_plan_exact);
  MT_RUN(window_plan_rejects_inexact);
  MT_RUN(ovs_plan_8mhz_60hz_budget);
  MT_RUN(ovs_plan_limits);
  MT_RUN(ovs_code_from_sum);
  MT_RUN(mcu_temp_calibration_points);
  MT_RUN(mean_sd_math);
  MT_RUN(median_odd_even);
  MT_RUN(hampel_rejects_injected_spike);
  MT_RUN(hampel_keeps_clean_data);
  MT_RUN(hampel_small_and_flat);
  MT_RUN(hampel_floor_and_min_n);
  return MT_REPORT();
}
