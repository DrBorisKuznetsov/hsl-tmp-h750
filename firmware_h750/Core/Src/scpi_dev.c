/*
 * Выполнение команд SCPI (см. scpi_dev.h, scpi.h).
 */
#include "scpi_dev.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "adc_engine.h"
#include "dht22.h"
#include "scpi.h"
#include "sensor_math.h"
#include "stm32h7xx_hal.h"

#define NIDX        16          /* 101..106, 201..208, 301, 302 */
#define RESP_SIZE   512

static const scpi_env_t *env;

typedef struct {
  int      active;
  int      ch;
  uint16_t list[SCPI_MAX_CH];
  int      n;
  char     prefix[RESP_SIZE];
  uint32_t t0, seq0;
  int      need_ds, ds_phase;
  uint32_t ds_ticket;
  int      need_dht, dht_wait;
  uint32_t dht_ticket;
} pending_t;

typedef struct {
  int ch;
} ctx_t;

static scpi_t    sp[SCPI_DEV_NCH];
static ctx_t     ctx[SCPI_DEV_NCH];
static pending_t pend[SCPI_DEV_NCH];

static uint16_t scan_mask;
static int      cont;
static double   trig_s;
static uint32_t trig_last;
static int      flash_pending;  /* ждать цикла после :INIT/CONT для вспышки D2 */
static uint32_t flash_seq;
static uint8_t  ow_map[8][8];
static uint8_t  ow_mapped;      /* маска каналов 201..208 с привязкой */

/* ---------- каналы ---------- */

static int ch_index(int c)
{
  if (c >= 101 && c <= 106) return c - 101;
  if (c >= 201 && c <= 208) return 6 + (c - 201);
  if (c == 301 || c == 302) return 14 + (c - 301);
  return -1;
}

static int index_ch(int i)
{
  if (i < 6) return 101 + i;
  if (i < 14) return 201 + (i - 6);
  return 301 + (i - 14);
}

static const ds_sensor_t *ds_for(int c)
{
  int k = c - 201;
  if (k < 0 || k >= 8 || env->ds == NULL) {
    return NULL;
  }
  if (ow_mapped & (1U << k)) {
    for (int i = 0; i < env->ds->count; i++) {
      if (memcmp(env->ds->s[i].rom, ow_map[k], 8) == 0) {
        return &env->ds->s[i];
      }
    }
    return NULL;
  }
  /* без привязки: по порядку поиска, только если ни один канал не привязан к этому датчику */
  int j = 0;
  for (int i = 0; i < env->ds->count; i++) {
    int taken = 0;
    for (int m = 0; m < 8; m++) {
      if ((ow_mapped & (1U << m)) && memcmp(env->ds->s[i].rom, ow_map[m], 8) == 0) {
        taken = 1;
      }
    }
    if (taken) {
      continue;
    }
    if (j == k) {
      return &env->ds->s[i];
    }
    j++;
  }
  return NULL;
}

static int in_scan(int c)
{
  int i = ch_index(c);
  return i >= 0 && (scan_mask & (1U << i));
}

/* Основная величина канала; NAN — нет данных */
static double ch_value(int c)
{
  if (!in_scan(c)) {
    return NAN;
  }
  if (c >= 101 && c <= 106) {
    const eng_result_t *r = eng_result(c - 101);
    if (r == NULL || !r->valid) return NAN;
    if (c == 106) return r->q;
    return (r->status == SM_ST_OK) ? r->t_c : NAN;
  }
  if (c >= 201 && c <= 208) {
    const ds_sensor_t *d = ds_for(c);
    return (d && d->status == DS_ST_OK) ? d->temp_c : NAN;
  }
  const dht22_reading_t *h = dht22_last();
  if (h->status != DHT_OK) return NAN;
  return c == 301 ? h->temp_c : h->rh;
}

static const char *ch_status(int c)
{
  if (!in_scan(c)) {
    return "OFF";
  }
  if (c >= 101 && c <= 106) {
    const eng_result_t *r = eng_result(c - 101);
    if (r == NULL || !r->valid) return "OFF";
    switch (r->status) {
      case SM_ST_OK:    return "OK";
      case SM_ST_OPEN:  return "OPEN";
      case SM_ST_SHORT: return "SHORT";
      case SM_ST_DRIFT: return "DRIFT";
      default:          return "OFF";
    }
  }
  if (c >= 201 && c <= 208) {
    const ds_sensor_t *d = ds_for(c);
    if (d == NULL) return "OFF";
    switch (d->status) {
      case DS_ST_OK:   return "OK";
      case DS_ST_NONE: return "OFF";
      case DS_ST_CRC:
      case DS_ST_POR:
      case DS_ST_ZERO: return "CRC";
      default:         return "TIMEOUT";
    }
  }
  switch (dht22_last()->status) {
    case DHT_OK:       return "OK";
    case DHT_ERR_NONE: return "OFF";
    case DHT_ERR_CRC:  return "CRC";
    default:           return "TIMEOUT";
  }
}

static void put_num(scpi_out_t *o, double v, const char *fmt)
{
  if (isnan(v) || isinf(v)) {
    scpi_printf(o, "%s", SCPI_NAN_STR);
  } else {
    scpi_printf(o, fmt, v);
  }
}

static const char *value_fmt(int c)
{
  if (c == 106) return "%.7f";
  if (c == 302) return "%.1f";
  return "%.4f";
}

/* Список из параметра или текущий скан */
static int get_list(const scpi_cmd_t *c, int pi, uint16_t *list)
{
  if (c->np > pi && c->p[pi].type == 'L') {
    memcpy(list, c->p[pi].ch, sizeof(uint16_t) * (size_t)c->p[pi].nch);
    return c->p[pi].nch;
  }
  int n = 0;
  for (int i = 0; i < NIDX; i++) {
    if (scan_mask & (1U << i)) {
      list[n++] = (uint16_t)index_ch(i);
    }
  }
  return n;
}

/* Только NTC/REF (101..106); def_ref — включать ли 106 в список по умолчанию */
static int get_analog_list(const scpi_cmd_t *c, int pi, uint16_t *list, int def_ref)
{
  if (c->np > pi && c->p[pi].type == 'L') {
    for (int k = 0; k < c->p[pi].nch; k++) {
      if (c->p[pi].ch[k] < 101 || c->p[pi].ch[k] > 106) {
        return -1;
      }
      list[k] = c->p[pi].ch[k];
    }
    return c->p[pi].nch;
  }
  int n = def_ref ? 6 : 5;
  for (int k = 0; k < n; k++) {
    list[k] = (uint16_t)(101 + k);
  }
  return n;
}

static void fetch_values(scpi_out_t *o, const uint16_t *list, int n)
{
  for (int k = 0; k < n; k++) {
    if (k) scpi_printf(o, ",");
    put_num(o, ch_value(list[k]), value_fmt(list[k]));
  }
}

static void rom_hex(scpi_out_t *o, const uint8_t *r)
{
  for (int i = 0; i < 8; i++) {
    scpi_printf(o, "%02X", r[i]);
  }
}

/* ---------- опрос цифровых датчиков ---------- */

static void ds_kick(void)
{
  if (env->ds && env->ds->count > 0 && !ds_busy(env->ds)) {
    (void)ds_start(env->ds, HAL_GetTick());
  }
}

static void trigger_once(void)
{
  flash_pending = 1;
  flash_seq = eng_seq() + 2U;                    /* цикл, начатый после запуска */
  ds_kick();
  if (in_scan(301) || in_scan(302)) {
    (void)dht22_request();
  }
}

/* ---------- *RST ---------- */

static void reset_settings(void)
{
  scan_mask = 0x3FU | (1U << 6) | (1U << 14) | (1U << 15);   /* 101..106, 201, 301, 302 */
  cont = 0;
  trig_s = 2.0;
  flash_pending = 0;
  env->led_set(LED_MODE_AUTO);
  (void)eng_set_nplc(5);
  (void)eng_set_line(50);
}

static void cal_factory(void)
{
  for (int i = 0; i < 6; i++) {
    (void)eng_set_rtop(i, ENG_RTOP_DEFAULT);
    (void)eng_set_beta(i, ENG_BETA_DEFAULT, ENG_R25_DEFAULT);
  }
  ow_mapped = 0;
  memset(ow_map, 0, sizeof(ow_map));
  eng_set_corr(0);
  (void)eng_set_adc_cs(SM_ADC_CS_DEFAULT);
  (void)eng_set_adc_qr(SM_ADC_QR_DEFAULT);
}

/* ---------- хранилище калибровок (этап 5) ---------- */

static cal_state_t cal_st = { -1, 0, { 0, 0 }, 0 };
static int         cal_boot = -1;

static void cal_collect(cal_data_t *d)
{
  cal_defaults(d);
  for (int i = 0; i < 6; i++) {
    d->rtop[i] = eng_rtop(i);
    d->beta[i] = eng_beta(i);
    d->r25[i] = eng_r25(i);
  }
  memcpy(d->ow_map, ow_map, sizeof(ow_map));
  d->ow_mapped = ow_mapped;
  d->nplc = (uint8_t)eng_nplc();
  d->line_hz = (uint8_t)eng_line();
  d->scan_mask = scan_mask;
  d->adc_cs = eng_adc_cs();
  d->adc_qr = eng_adc_qr();
  d->adc_corr = (uint8_t)eng_corr();
}

/* Значения вне пределов движка пропускаются: остаются заводские */
static void cal_apply(const cal_data_t *d)
{
  for (int i = 0; i < 6; i++) {
    (void)eng_set_rtop(i, d->rtop[i]);
    (void)eng_set_beta(i, d->beta[i], d->r25[i]);
  }
  memcpy(ow_map, d->ow_map, sizeof(ow_map));
  ow_mapped = d->ow_mapped;
  (void)eng_set_nplc(d->nplc);
  (void)eng_set_line(d->line_hz);
  if (d->scan_mask != 0U) {
    scan_mask = d->scan_mask;
  }
  (void)eng_set_adc_cs(d->adc_cs);
  (void)eng_set_adc_qr(d->adc_qr);
  eng_set_corr(d->adc_corr);
}

static int cal_store_now(void)
{
  static cal_data_t d;
  if (cont) {
    return SCPI_E_EXECUTION;                 /* спецификация: не во время INIT:CONT ON */
  }
  if (env->cal == NULL) {
    return SCPI_E_MASS_STORAGE;
  }
  cal_collect(&d);
  return cal_store(env->cal, &cal_st, &d) == CAL_OK ? 0 : SCPI_E_MASS_STORAGE;
}

static int cal_default_now(void)
{
  cal_factory();
  if (env->cal == NULL || cal_st.slot < 0) {
    return 0;                                /* верных копий нет: стирать нечего */
  }
  return cal_erase_all(env->cal, &cal_st) == CAL_OK ? 0 : SCPI_E_MASS_STORAGE;
}

/* ---------- выполнение ---------- */

static int exec(void *user, const scpi_cmd_t *c, scpi_out_t *o)
{
  int ch = ((ctx_t *)user)->ch;
  uint16_t list[SCPI_MAX_CH];
  int n;

  switch (c->id) {
    case SCPI_CMD_IDN: {
      char b[96];
      env->idn(b, sizeof(b));
      scpi_printf(o, "%s", b);
      return 0;
    }
    case SCPI_CMD_RST:
      reset_settings();
      return 0;
    case SCPI_CMD_CLS:
      return 0;

    case SCPI_CMD_MEAS_Q: {
      pending_t *p = &pend[ch];
      memset(p, 0, sizeof(*p));
      p->n = get_list(c, 0, p->list);
      p->ch = ch;
      p->t0 = HAL_GetTick();
      p->seq0 = eng_seq();
      for (int k = 0; k < p->n; k++) {
        if (p->list[k] >= 201 && p->list[k] <= 208 && in_scan(p->list[k])) p->need_ds = 1;
        if (p->list[k] >= 301 && in_scan(p->list[k])) p->need_dht = 1;
      }
      if (p->need_ds && (env->ds == NULL || env->ds->count == 0)) {
        p->need_ds = 0;
      }
      p->active = 1;
      return SCPI_DEFER;
    }
    case SCPI_CMD_FETC_Q:
      n = get_list(c, 0, list);
      if (eng_seq() == 0U) {
        return SCPI_E_QUERY_INTR;            /* ещё не было ни одного цикла */
      }
      fetch_values(o, list, n);
      return 0;
    case SCPI_CMD_FETC_STAT_Q:
      n = get_list(c, 0, list);
      for (int k = 0; k < n; k++) {
        scpi_printf(o, k ? ",%s" : "%s", ch_status(list[k]));
      }
      return 0;
    case SCPI_CMD_FETC_RAW_Q:
      n = get_list(c, 0, list);
      for (int k = 0; k < n; k++) {
        double v = NAN;
        if (list[k] <= 106 && in_scan(list[k])) {
          const eng_result_t *r = eng_result(list[k] - 101);
          if (r && r->valid) v = r->raw.mean;
        }
        if (k) scpi_printf(o, ",");
        put_num(o, v, "%.3f");
      }
      return 0;

    case SCPI_CMD_INIT:
      trigger_once();
      return 0;
    case SCPI_CMD_INIT_CONT:
      cont = (int)c->p[0].ival;
      trig_last = HAL_GetTick() - (uint32_t)(trig_s * 1000.0);
      return 0;
    case SCPI_CMD_INIT_CONT_Q:
      scpi_printf(o, "%d", cont);
      return 0;
    case SCPI_CMD_TRIG_TIM:
      if (!(c->p[0].num >= 2.0 && c->p[0].num <= 3600.0)) return SCPI_E_RANGE;
      trig_s = c->p[0].num;
      return 0;
    case SCPI_CMD_TRIG_TIM_Q:
      scpi_printf(o, "%.1f", trig_s);
      return 0;

    case SCPI_CMD_ROUT_SCAN: {
      uint16_t m = 0;
      for (int k = 0; k < c->p[0].nch; k++) {
        m |= (uint16_t)(1U << ch_index(c->p[0].ch[k]));
      }
      scan_mask = m;
      return 0;
    }
    case SCPI_CMD_ROUT_SCAN_Q: {
      int first = 1;
      scpi_printf(o, "(@");
      for (int i = 0; i < NIDX; i++) {
        if (scan_mask & (1U << i)) {
          scpi_printf(o, first ? "%d" : ",%d", index_ch(i));
          first = 0;
        }
      }
      scpi_printf(o, ")");
      return 0;
    }

    case SCPI_CMD_SENS_NPLC: {
      double v = c->p[0].num;
      uint32_t u = (uint32_t)v;
      if ((double)u != v || !eng_set_nplc(u)) return SCPI_E_RANGE;
      return 0;
    }
    case SCPI_CMD_SENS_NPLC_Q:
      scpi_printf(o, "%lu", (unsigned long)eng_nplc());
      return 0;
    case SCPI_CMD_SENS_LINE:
      return eng_set_line(c->p[0].enum_idx ? 60U : 50U) ? 0 : SCPI_E_EXECUTION;
    case SCPI_CMD_SENS_LINE_Q:
      scpi_printf(o, "%lu", (unsigned long)eng_line());
      return 0;
    case SCPI_CMD_SENS_CORR:
      eng_set_corr((int)c->p[0].ival);
      return 0;
    case SCPI_CMD_SENS_CORR_Q:
      scpi_printf(o, "%d", eng_corr());
      return 0;
    case SCPI_CMD_CAL_ADC_CS:                  /* пФ */
      return eng_set_adc_cs(c->p[0].num * 1e-12) ? 0 : SCPI_E_RANGE;
    case SCPI_CMD_CAL_ADC_CS_Q:
      scpi_printf(o, "%.3f", eng_adc_cs() * 1e12);
      return 0;
    case SCPI_CMD_CAL_ADC_QR:
      return eng_set_adc_qr(c->p[0].num) ? 0 : SCPI_E_RANGE;
    case SCPI_CMD_CAL_ADC_QR_Q:
      scpi_printf(o, "%.4f", eng_adc_qr());
      return 0;

    case SCPI_CMD_OWIR_SCAN:
      if (env->ds && ds_busy(env->ds)) return SCPI_E_EXECUTION;   /* идёт цикл DS18B20 */
      (void)env->ow_scan();
      return 0;
    case SCPI_CMD_OWIR_LIST_Q:
      n = env->ds ? env->ds->count : 0;
      scpi_printf(o, "%d", n);
      for (int i = 0; i < n; i++) {
        scpi_printf(o, ",");
        rom_hex(o, env->ds->s[i].rom);
      }
      return 0;
    case SCPI_CMD_OWIR_MAP: {
      long k = c->p[0].ival - 201;
      if (k < 0 || k > 7) return SCPI_E_RANGE;
      if (c->p[1].rom_none) {
        ow_mapped &= (uint8_t)~(1U << k);
        memset(ow_map[k], 0, 8);
      } else {
        if (sm_crc8_maxim(c->p[1].rom, 7) != c->p[1].rom[7]) return SCPI_E_ILLEGAL_VALUE;
        for (int m = 0; m < 8; m++) {       /* один ROM — один канал */
          if (m != k && (ow_mapped & (1U << m)) && memcmp(ow_map[m], c->p[1].rom, 8) == 0) {
            return SCPI_E_SETTINGS;
          }
        }
        memcpy(ow_map[k], c->p[1].rom, 8);
        ow_mapped |= (uint8_t)(1U << k);
      }
      return 0;
    }
    case SCPI_CMD_OWIR_MAP_Q: {
      int from = 0, to = 7;
      if (c->np > 0) {
        long k = c->p[0].ival - 201;
        if (k < 0 || k > 7) return SCPI_E_RANGE;
        from = to = (int)k;
      }
      for (int k = from; k <= to; k++) {
        scpi_printf(o, k > from ? ",%d:" : "%d:", 201 + k);
        if (ow_mapped & (1U << k)) {
          rom_hex(o, ow_map[k]);
        } else {
          scpi_printf(o, "NONE");
        }
      }
      return 0;
    }

    case SCPI_CMD_CAL_RTOP:
      n = get_analog_list(c, 1, list, 0);
      if (n < 0) return SCPI_E_RANGE;
      if (!(c->p[0].num >= 1000.0 && c->p[0].num <= 1000000.0)) return SCPI_E_RANGE;
      for (int k = 0; k < n; k++) (void)eng_set_rtop(list[k] - 101, c->p[0].num);
      return 0;
    case SCPI_CMD_CAL_RTOP_Q:
      n = get_analog_list(c, 0, list, 1);
      if (n < 0) return SCPI_E_RANGE;
      for (int k = 0; k < n; k++) scpi_printf(o, k ? ",%.1f" : "%.1f", eng_rtop(list[k] - 101));
      return 0;
    case SCPI_CMD_CAL_BETA:
      n = get_analog_list(c, 2, list, 0);
      if (n < 0) return SCPI_E_RANGE;
      if (!(c->p[0].num >= 1000.0 && c->p[0].num <= 10000.0) ||
          !(c->p[1].num >= 100.0 && c->p[1].num <= 10000000.0)) return SCPI_E_RANGE;
      for (int k = 0; k < n; k++) (void)eng_set_beta(list[k] - 101, c->p[0].num, c->p[1].num);
      return 0;
    case SCPI_CMD_CAL_BETA_Q:
      n = get_analog_list(c, 0, list, 0);
      if (n < 0) return SCPI_E_RANGE;
      for (int k = 0; k < n; k++) {
        scpi_printf(o, k ? ",%.1f,%.1f" : "%.1f,%.1f", eng_beta(list[k] - 101), eng_r25(list[k] - 101));
      }
      return 0;
    case SCPI_CMD_CAL_STOR:
      return cal_store_now();
    case SCPI_CMD_CAL_DEF:
      return cal_default_now();

    case SCPI_CMD_DIAG_Q: {
      char b[200];
      env->diag(b, sizeof(b));
      scpi_printf(o, "%s", b);
      return 0;
    }
    case SCPI_CMD_DIAG_REF_Q: {
      if (c->np > 0 && (c->p[0].ival < 1 || c->p[0].ival > 64)) return SCPI_E_RANGE;
      const eng_result_t *r = eng_result(5);
      if (r == NULL || !r->valid) return SCPI_E_QUERY_INTR;
      scpi_printf(o, "%.3f,%.3f,%.7f,%.1f", r->raw.mean, r->raw.sd, r->q, r->dev_ppm);
      return 0;
    }

    case SCPI_CMD_SYST_LED:
      env->led_set(c->p[0].enum_idx);
      return 0;
    case SCPI_CMD_SYST_LED_Q: {
      static const char *const nm[] = { "AUTO", "OFF", "IDENT" };
      int m = env->led_get();
      scpi_printf(o, "%s", nm[(m >= 0 && m <= 2) ? m : 0]);
      return 0;
    }
    case SCPI_CMD_SYST_DFU:
      env->dfu();
      return 0;
    case SCPI_CMD_SYST_REB:
      env->reboot();
      return 0;
    default:
      return SCPI_E_UNDEF_HEADER;
  }
}

/* ---------- интерфейс ---------- */

void scpi_dev_init(const scpi_env_t *e)
{
  env = e;
  for (int i = 0; i < SCPI_DEV_NCH; i++) {
    ctx[i].ch = i;
    scpi_init(&sp[i], exec, &ctx[i]);
    memset(&pend[i], 0, sizeof(pend[i]));
  }
  reset_settings();
  if (env->cal != NULL) {
    static cal_data_t d;
    cal_boot = cal_load(env->cal, &cal_st, &d);
    if (cal_boot == CAL_OK) {
      cal_apply(&d);
    }
  }
}

int scpi_dev_cal_corrupt(int slot)
{
  return (env->cal != NULL && cal_corrupt(env->cal, slot) == CAL_OK) ? 0 : -1;
}

const cal_state_t *scpi_dev_cal_state(void)
{
  return &cal_st;
}

int scpi_dev_cal_boot(void)
{
  return cal_boot;
}

int scpi_dev_busy(int ch)
{
  return ch >= 0 && ch < SCPI_DEV_NCH && pend[ch].active;
}

int scpi_dev_led_mode(void)
{
  return env->led_get();
}

void scpi_dev_interrupt(int ch)
{
  if (scpi_dev_busy(ch)) {
    pend[ch].active = 0;
    scpi_push_error(&sp[ch], SCPI_E_QUERY_INTR);
  }
}

void scpi_dev_line(int ch, const char *line)
{
  static char resp[RESP_SIZE];
  if (ch < 0 || ch >= SCPI_DEV_NCH) {
    return;
  }
  scpi_dev_interrupt(ch);
  int r = scpi_input(&sp[ch], line, resp, sizeof(resp) - 2);
  if (r == 2) {
    memcpy(pend[ch].prefix, resp, strlen(resp) + 1);
    return;
  }
  if (r == 1) {
    size_t n = strlen(resp);
    resp[n++] = '\r';
    resp[n++] = '\n';
    env->write(ch, resp, n);
  }
}

static int pend_ready(pending_t *p, uint32_t now)
{
  int ready = (eng_seq() - p->seq0) >= 2U;       /* цикл, начатый после запроса */
  if (p->need_ds) {
    ds_sched_t *d = env->ds;
    if (p->ds_phase == 0) {
      if (ds_busy(d)) {
        p->ds_ticket = d->seq + 2U;
      } else {
        (void)ds_start(d, now);
        p->ds_ticket = d->seq + 1U;
      }
      p->ds_phase = 1;
    }
    if ((int32_t)(d->seq - p->ds_ticket) < 0) {
      if (!ds_busy(d)) {
        (void)ds_start(d, now);
      }
      ready = 0;
    }
  }
  if (p->need_dht) {
    if (!p->dht_wait) {
      if (!dht22_fresh()) {
        p->dht_ticket = dht22_request();
        p->dht_wait = 1;
      } else {
        p->need_dht = 0;
      }
    }
    if (p->dht_wait && dht22_last()->seq != p->dht_ticket) {
      ready = 0;
    }
  }
  return ready;
}

void scpi_dev_poll(uint32_t now)
{
  for (int ch = 0; ch < SCPI_DEV_NCH; ch++) {
    pending_t *p = &pend[ch];
    if (!p->active) {
      continue;
    }
    int timeout = (now - p->t0) > SCPI_DEV_MEAS_MS;
    if (!pend_ready(p, now) && !timeout) {
      continue;
    }
    static char b[RESP_SIZE];
    scpi_out_t o = { b, sizeof(b) - 2, 0, 0 };
    scpi_printf(&o, "%s", p->prefix);
    fetch_values(&o, p->list, p->n);
    if (timeout) {
      scpi_push_error(&sp[ch], SCPI_E_EXECUTION);
    }
    if (o.overflow) {
      scpi_push_error(&sp[ch], SCPI_E_EXECUTION);
    }
    b[o.len++] = '\r';
    b[o.len++] = '\n';
    p->active = 0;
    env->write(ch, b, o.len);
    if (!timeout) {
      env->cycle_done();
    }
  }
  if (flash_pending && (int32_t)(eng_seq() - flash_seq) >= 0) {
    flash_pending = 0;
    env->cycle_done();
  }
  if (cont && (uint32_t)(now - trig_last) >= (uint32_t)(trig_s * 1000.0)) {
    trig_last = now;
    trigger_once();
  }
}
