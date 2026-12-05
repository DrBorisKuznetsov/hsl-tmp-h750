/*
 * Модульные тесты цифровых датчиков на ПК: проверка блокнота DS18B20, разбор кадра DHT22
 * по меткам спадов, опрос DS18B20 без ожидания (ds_sched.c) на имитации шины 1-Wire.
 */
#include <string.h>
#include "minitest.h"
#include "sensor_math.h"
#include "ds_sched.h"

/* Блокнот DS18B20 с верной CRC: raw, config */
static void make_sp(uint8_t sp[9], int16_t raw, uint8_t cfg)
{
  sp[0] = (uint8_t)(raw & 0xFF);
  sp[1] = (uint8_t)((uint16_t)raw >> 8);
  sp[2] = 0x4B;
  sp[3] = 0x46;
  sp[4] = cfg;
  sp[5] = 0xFF;
  sp[6] = 0x0C;
  sp[7] = 0x10;
  sp[8] = sm_crc8_maxim(sp, 8);
}

/* ---------- sm_ds18b20_check ---------- */

MT_TEST(ds_check_ok)
{
  uint8_t sp[9];
  int16_t raw = 0;
  double t = 0;
  uint8_t bits = 0;
  make_sp(sp, 0x0198, 0x7F);
  MT_ASSERT_EQ_INT(SM_DS_OK, sm_ds18b20_check(sp, 0x28, &raw, &t, &bits));
  MT_ASSERT_EQ_INT(0x0198, raw);
  MT_ASSERT_NEAR(25.5, t, 1e-12);
  MT_ASSERT_EQ_INT(12, bits);
}

MT_TEST(ds_check_rejects_por_zero_crc)
{
  uint8_t sp[9];
  int16_t raw = 7;
  double t = 7.0;
  make_sp(sp, 0x0550, 0x7F);                       /* 85,0 °C */
  MT_ASSERT_EQ_INT(SM_DS_POR, sm_ds18b20_check(sp, 0x28, &raw, &t, NULL));
  MT_ASSERT_EQ_INT(7, raw);                         /* не изменены */
  make_sp(sp, 0x00AA, 0x7F);                       /* 85,0 °C у DS18S20 */
  MT_ASSERT_EQ_INT(SM_DS_POR, sm_ds18b20_check(sp, 0x10, &raw, &t, NULL));
  MT_ASSERT_EQ_INT(SM_DS_OK, sm_ds18b20_check(sp, 0x28, &raw, &t, NULL));   /* 10,625 °C */
  memset(sp, 0, 9);                                /* CRC нулей тоже 0 */
  MT_ASSERT_EQ_INT(0, sm_crc8_maxim(sp, 9));
  MT_ASSERT_EQ_INT(SM_DS_ZERO, sm_ds18b20_check(sp, 0x28, &raw, &t, NULL));
  make_sp(sp, 0x0198, 0x7F);
  sp[0] ^= 0x01;
  MT_ASSERT_EQ_INT(SM_DS_CRC, sm_ds18b20_check(sp, 0x28, &raw, &t, NULL));
  memset(sp, 0xFF, 9);                             /* линия в 1, датчик молчит */
  MT_ASSERT_EQ_INT(SM_DS_CRC, sm_ds18b20_check(sp, 0x28, &raw, &t, NULL));
}

/* ---------- DHT22 по спадам ---------- */

#define TPU 240U   /* тактов на мкс */

/* Метки спадов кадра raw[5]: отклик 160 мкс, бит 0 — 77 мкс, бит 1 — 120 мкс */
static int make_falls(uint32_t *t, const uint8_t raw[5], uint32_t start)
{
  int n = 0;
  uint32_t now = start;
  t[n++] = now;
  now += 160U * TPU;
  t[n++] = now;
  for (int i = 0; i < 40; i++) {
    int bit = (raw[i >> 3] >> (7 - (i & 7))) & 1;
    now += (bit ? 120U : 77U) * TPU;
    t[n++] = now;
  }
  return n;
}

MT_TEST(dht_falls_board_frame)
{
  const uint8_t frame[5] = { 0x01, 0x4C, 0x00, 0xFE, 0x4B };   /* 33,2 %, 25,4 °C */
  uint32_t t[48];
  uint8_t raw[5];
  int n = make_falls(t, frame, 1000U);
  MT_ASSERT_EQ_INT(42, n);
  MT_ASSERT_EQ_INT(SM_DHT_OK, sm_dht22_from_falls(t, n, TPU, raw));
  MT_ASSERT(memcmp(raw, frame, 5) == 0);
}

MT_TEST(dht_falls_counter_wrap)
{
  const uint8_t frame[5] = { 0x02, 0x8C, 0x80, 0x65, 0x73 };   /* 65,2 %, -10,1 °C */
  uint32_t t[48];
  uint8_t raw[5];
  int n = make_falls(t, frame, 0xFFFFF000U);        /* переполнение CYCCNT внутри кадра */
  MT_ASSERT_EQ_INT(SM_DHT_OK, sm_dht22_from_falls(t, n, TPU, raw));
  MT_ASSERT(memcmp(raw, frame, 5) == 0);
}

MT_TEST(dht_falls_errors)
{
  const uint8_t frame[5] = { 0x01, 0x4C, 0x00, 0xFE, 0x4B };
  const uint8_t bad[5] = { 0x01, 0x4C, 0x00, 0xFE, 0x4C };
  uint32_t t[48];
  uint8_t raw[5];
  int n = make_falls(t, frame, 0U);
  MT_ASSERT_EQ_INT(SM_DHT_NO_RESP, sm_dht22_from_falls(t, 0, TPU, raw));
  MT_ASSERT_EQ_INT(SM_DHT_SHORT, sm_dht22_from_falls(t, 30, TPU, raw));
  t[42] = t[41] + 100U * TPU;                       /* лишний спад (помеха) */
  MT_ASSERT_EQ_INT(SM_DHT_FRAME, sm_dht22_from_falls(t, 43, TPU, raw));
  t[10] = t[9] + 30U * TPU;                         /* короткий интервал */
  MT_ASSERT_EQ_INT(SM_DHT_FRAME, sm_dht22_from_falls(t, n, TPU, raw));
  n = make_falls(t, frame, 0U);
  t[1] = t[0] + 60U * TPU;                          /* отклик слишком короткий */
  MT_ASSERT_EQ_INT(SM_DHT_FRAME, sm_dht22_from_falls(t, n, TPU, raw));
  n = make_falls(t, bad, 0U);
  MT_ASSERT_EQ_INT(SM_DHT_CRC, sm_dht22_from_falls(t, n, TPU, raw));
}

MT_TEST(dht_falls_tolerance)
{
  /* интервалы бита 0: 65..95 мкс, бита 1: 105..160 мкс — разбираются верно */
  const uint8_t frame[5] = { 0xAA, 0x55, 0x0F, 0xF0, 0xFE };
  uint32_t t[48];
  uint8_t raw[5];
  int n = make_falls(t, frame, 0U);
  for (int i = 2; i < n; i++) {
    uint32_t d = t[i] - t[i - 1];
    uint32_t us = d / TPU;
    uint32_t adj = (us > 100U) ? ((i & 1) ? 105U : 160U) : ((i & 1) ? 65U : 95U);
    uint32_t shift = adj * TPU - d;
    for (int k = i; k < n; k++) {
      t[k] += shift;
    }
  }
  MT_ASSERT_EQ_INT(SM_DHT_OK, sm_dht22_from_falls(t, n, TPU, raw));
  MT_ASSERT(memcmp(raw, frame, 5) == 0);
}

/* ---------- имитация шины 1-Wire ---------- */

typedef struct {
  uint8_t rom[8];
  int     bus;
  int16_t raw;
  int     crc_bad;      /* сколько следующих чтений испортить */
  int     zero;         /* отвечать нулями */
  int     por;          /* отвечать 85,0 */
} fake_dev_t;

typedef struct {
  fake_dev_t dev[4];
  int        ndev;
  int        line_low[DS_MAX_BUS];
  int        absent[DS_MAX_BUS];
  uint32_t   now;
  uint32_t   conv_start[DS_MAX_BUS];
  uint32_t   conv_len;          /* мс до готовности */
  int        converting[DS_MAX_BUS];
  uint8_t    wr[DS_MAX_BUS][16];
  int        nwr[DS_MAX_BUS];
  uint8_t    sp[DS_MAX_BUS][9];
  int        rd[DS_MAX_BUS];
  int        resets, convert_cmds, reads;
} fake_bus_t;

static int f_reset(void *ctx, int bus)
{
  fake_bus_t *f = (fake_bus_t *)ctx;
  f->resets++;
  f->nwr[bus] = 0;
  f->rd[bus] = 9;
  if (f->line_low[bus]) return -1;
  if (f->absent[bus]) return 0;
  for (int i = 0; i < f->ndev; i++) {
    if (f->dev[i].bus == bus) return 1;
  }
  return 0;
}

static void f_write(void *ctx, int bus, uint8_t b)
{
  fake_bus_t *f = (fake_bus_t *)ctx;
  if (f->nwr[bus] < 16) {
    f->wr[bus][f->nwr[bus]++] = b;
  }
  uint8_t *w = f->wr[bus];
  int n = f->nwr[bus];
  if (n == 2 && w[0] == 0xCC && w[1] == 0x44) {
    f->convert_cmds++;
    f->converting[bus] = 1;
    f->conv_start[bus] = f->now;
  }
  if (n == 10 && w[0] == 0x55 && w[9] == 0xBE) {
    f->reads++;
    for (int i = 0; i < f->ndev; i++) {
      fake_dev_t *d = &f->dev[i];
      if (d->bus == bus && memcmp(d->rom, &w[1], 8) == 0) {
        if (d->zero) {
          memset(f->sp[bus], 0, 9);
        } else {
          make_sp(f->sp[bus], d->por ? 0x0550 : d->raw, 0x7F);
          if (d->crc_bad > 0) {
            d->crc_bad--;
            f->sp[bus][2] ^= 0x10;
          }
        }
        f->rd[bus] = 0;
        return;
      }
    }
    memset(f->sp[bus], 0xFF, 9);     /* никто не ответил */
    f->rd[bus] = 0;
  }
}

static uint8_t f_read_byte(void *ctx, int bus)
{
  fake_bus_t *f = (fake_bus_t *)ctx;
  return (f->rd[bus] < 9) ? f->sp[bus][f->rd[bus]++] : 0xFF;
}

static int f_read_bit(void *ctx, int bus)
{
  fake_bus_t *f = (fake_bus_t *)ctx;
  return f->converting[bus] && (f->now - f->conv_start[bus]) >= f->conv_len;
}

static fake_bus_t fb;
static const ds_bus_ops_t fops = { f_reset, f_write, f_read_byte, f_read_bit, &fb };

static void fake_setup(int ndev, uint32_t conv_len)
{
  memset(&fb, 0, sizeof(fb));
  fb.ndev = ndev;
  fb.conv_len = conv_len;
  for (int i = 0; i < ndev; i++) {
    uint8_t *r = fb.dev[i].rom;
    r[0] = 0x28;
    for (int k = 1; k < 7; k++) r[k] = (uint8_t)(0x10 * i + k);
    r[7] = sm_crc8_maxim(r, 7);
    fb.dev[i].raw = (int16_t)(0x0190 + i);         /* 25,0 + i/16 °C */
  }
}

/* Прогон цикла с шагом 1 мс: число вызовов ds_poll и длительность, мс */
static int run_cycle(ds_sched_t *d, uint32_t *ms)
{
  int polls = 0;
  uint32_t t0 = fb.now;
  MT_ASSERT_EQ_INT(1, ds_start(d, fb.now));
  for (int i = 0; i < 5000; i++) {
    polls++;
    if (ds_poll(d, fb.now)) {
      break;
    }
    fb.now++;
  }
  *ms = fb.now - t0;
  return polls;
}

MT_TEST(ds_sched_reads_all_after_wait)
{
  ds_sched_t d;
  uint32_t ms;
  fake_setup(3, 600U);
  ds_init(&d, &fops);
  for (int i = 0; i < 3; i++) MT_ASSERT_EQ_INT(1, ds_add(&d, 0, fb.dev[i].rom));
  run_cycle(&d, &ms);
  MT_ASSERT_EQ_INT(1, (int)d.seq);
  MT_ASSERT_EQ_INT(1, fb.convert_cmds);             /* одна команда на все датчики */
  MT_ASSERT_EQ_INT(3, fb.reads);
  MT_ASSERT(ms >= DS_CONV_WAIT_MS);                 /* не раньше 750 мс */
  MT_ASSERT(ms < DS_CONV_WAIT_MS + 10U);
  for (int i = 0; i < 3; i++) {
    MT_ASSERT_EQ_INT(DS_ST_OK, d.s[i].status);
    MT_ASSERT_NEAR(25.0 + i / 16.0, d.s[i].temp_c, 1e-12);
    MT_ASSERT_EQ_INT(1, (int)d.s[i].seq);
    MT_ASSERT_EQ_INT(750, (int)d.s[i].conv_ms);
  }
  MT_ASSERT_EQ_INT(0, ds_busy(&d));
}

MT_TEST(ds_sched_waits_for_slow_conversion_then_timeout)
{
  ds_sched_t d;
  uint32_t ms;
  fake_setup(1, 820U);                               /* готов через 820 мс */
  ds_init(&d, &fops);
  ds_add(&d, 0, fb.dev[0].rom);
  run_cycle(&d, &ms);
  MT_ASSERT_EQ_INT(DS_ST_OK, d.s[0].status);
  MT_ASSERT(d.s[0].conv_ms >= 820U && d.s[0].conv_ms < 830U);
  fb.conv_len = 5000U;                               /* не готов никогда */
  run_cycle(&d, &ms);
  MT_ASSERT_EQ_INT(DS_ST_TIMEOUT, d.s[0].status);
  MT_ASSERT(ms >= DS_CONV_TIMEOUT_MS && ms < DS_CONV_TIMEOUT_MS + 20U);
  MT_ASSERT_EQ_INT(1, (int)d.bus[0].timeouts);
  MT_ASSERT_NEAR(25.0, d.s[0].temp_c, 1e-12);       /* последнее верное значение сохранено */
  MT_ASSERT_EQ_INT(1, (int)d.s[0].seq);
}

MT_TEST(ds_sched_crc_retry_once)
{
  ds_sched_t d;
  uint32_t ms;
  fake_setup(2, 100U);
  ds_init(&d, &fops);
  ds_add(&d, 0, fb.dev[0].rom);
  ds_add(&d, 0, fb.dev[1].rom);
  fb.dev[0].crc_bad = 1;                             /* одна ошибка: повтор помогает */
  fb.dev[1].crc_bad = 2;                             /* две подряд: CRC */
  run_cycle(&d, &ms);
  MT_ASSERT_EQ_INT(DS_ST_OK, d.s[0].status);
  MT_ASSERT_EQ_INT(1, (int)d.s[0].n_retry);
  MT_ASSERT_EQ_INT(DS_ST_CRC, d.s[1].status);
  MT_ASSERT_EQ_INT(1, (int)d.s[1].n_retry);
  MT_ASSERT_EQ_INT(1, (int)d.s[1].n_crc);
  MT_ASSERT_EQ_INT(4, fb.reads);
  run_cycle(&d, &ms);                                /* ошибки кончились */
  MT_ASSERT_EQ_INT(DS_ST_OK, d.s[1].status);
}

MT_TEST(ds_sched_rejects_por_and_zero)
{
  ds_sched_t d;
  uint32_t ms;
  fake_setup(2, 100U);
  ds_init(&d, &fops);
  ds_add(&d, 0, fb.dev[0].rom);
  ds_add(&d, 0, fb.dev[1].rom);
  fb.dev[0].por = 1;
  fb.dev[1].zero = 1;
  run_cycle(&d, &ms);
  MT_ASSERT_EQ_INT(DS_ST_POR, d.s[0].status);
  MT_ASSERT_EQ_INT(DS_ST_ZERO, d.s[1].status);
  MT_ASSERT_EQ_INT(0, (int)d.s[0].n_retry);          /* повтор только при ошибке CRC */
  MT_ASSERT_EQ_INT(1, (int)d.s[0].n_por);
  MT_ASSERT_EQ_INT(1, (int)d.s[1].n_zero);
  MT_ASSERT_EQ_INT(0, (int)d.s[0].seq);              /* верного значения не было */
}

MT_TEST(ds_sched_bus_low_and_absent)
{
  ds_sched_t d;
  uint32_t ms;
  fake_setup(2, 100U);
  fb.dev[1].bus = 1;
  ds_init(&d, &fops);
  ds_add(&d, 0, fb.dev[0].rom);
  ds_add(&d, 1, fb.dev[1].rom);
  fb.line_low[1] = 1;                                /* шина 1 замкнута на 0 */
  run_cycle(&d, &ms);
  MT_ASSERT_EQ_INT(DS_ST_OK, d.s[0].status);         /* шина 0 работает */
  MT_ASSERT_EQ_INT(DS_ST_BUS_LOW, d.s[1].status);
  MT_ASSERT_EQ_INT(1, (int)d.bus[1].bus_low);
  fb.line_low[1] = 0;
  fb.line_low[0] = 0;
  fb.absent[0] = 1;
  fb.absent[1] = 1;
  run_cycle(&d, &ms);
  MT_ASSERT_EQ_INT(DS_ST_NO_PRESENCE, d.s[0].status);
  MT_ASSERT_EQ_INT(DS_ST_NO_PRESENCE, d.s[1].status);
  MT_ASSERT(ms < 5U);                                /* без ожидания 750 мс */
  MT_ASSERT_EQ_INT(1, (int)d.bus[0].no_presence);
}

MT_TEST(ds_sched_table_limits_and_busy)
{
  ds_sched_t d;
  uint8_t rom[8] = { 0x28, 1, 2, 3, 4, 5, 6, 0 };
  fake_setup(1, 100U);
  ds_init(&d, &fops);
  MT_ASSERT_EQ_INT(0, ds_start(&d, 0));              /* нет датчиков */
  for (int i = 0; i < DS_MAX_SENSORS; i++) {
    MT_ASSERT_EQ_INT(1, ds_add(&d, 0, rom));
  }
  MT_ASSERT_EQ_INT(0, ds_add(&d, 0, rom));           /* 16 — предел */
  MT_ASSERT_EQ_INT(0, ds_add(&d, 2, rom));
  d.count = 1;
  memcpy(d.s[0].rom, fb.dev[0].rom, 8);
  MT_ASSERT_EQ_INT(1, ds_start(&d, 0));
  MT_ASSERT_EQ_INT(0, ds_start(&d, 0));              /* уже идёт */
  ds_clear(&d);
  MT_ASSERT_EQ_INT(1, d.count);                      /* во время цикла не очищается */
}

int main(void)
{
  MT_RUN(ds_check_ok);
  MT_RUN(ds_check_rejects_por_zero_crc);
  MT_RUN(dht_falls_board_frame);
  MT_RUN(dht_falls_counter_wrap);
  MT_RUN(dht_falls_errors);
  MT_RUN(dht_falls_tolerance);
  MT_RUN(ds_sched_reads_all_after_wait);
  MT_RUN(ds_sched_waits_for_slow_conversion_then_timeout);
  MT_RUN(ds_sched_crc_retry_once);
  MT_RUN(ds_sched_rejects_por_and_zero);
  MT_RUN(ds_sched_bus_low_and_absent);
  MT_RUN(ds_sched_table_limits_and_busy);
  return MT_REPORT();
}
