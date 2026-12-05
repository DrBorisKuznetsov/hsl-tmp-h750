/*
 * Опрос датчиков DS18B20 без ожидания (см. ds_sched.h).
 */
#include "ds_sched.h"
#include "sensor_math.h"
#include <string.h>

enum { S_IDLE = 0, S_CONVERT, S_WAIT, S_CHECK, S_READ, S_DONE };

void ds_init(ds_sched_t *d, const ds_bus_ops_t *ops)
{
  memset(d, 0, sizeof(*d));
  d->ops = ops;
}

void ds_clear(ds_sched_t *d)
{
  if (d->state == S_IDLE) {
    d->count = 0;
  }
}

int ds_add(ds_sched_t *d, int bus, const uint8_t rom[8])
{
  if (d->count >= DS_MAX_SENSORS || bus < 0 || bus >= DS_MAX_BUS) {
    return 0;
  }
  ds_sensor_t *s = &d->s[d->count++];
  memset(s, 0, sizeof(*s));
  memcpy(s->rom, rom, 8);
  s->bus = (uint8_t)bus;
  return 1;
}

int ds_busy(const ds_sched_t *d)
{
  return d->state != S_IDLE;
}

int ds_start(ds_sched_t *d, uint32_t now_ms)
{
  if (d->state != S_IDLE || d->count == 0) {
    return 0;
  }
  d->state = S_CONVERT;
  d->t0 = now_ms;
  d->converting = 0;
  d->bus_fail = 0;
  d->idx = 0;
  d->cycles_started++;
  return 1;
}

const char *ds_status_str(int st)
{
  switch (st) {
    case DS_ST_NONE:        return "none";
    case DS_ST_OK:          return "ok";
    case DS_ST_CRC:         return "crc";
    case DS_ST_POR:         return "por85";
    case DS_ST_ZERO:        return "zero";
    case DS_ST_NO_PRESENCE: return "no_presence";
    case DS_ST_BUS_LOW:     return "bus_low";
    case DS_ST_TIMEOUT:     return "timeout";
    default:                return "?";
  }
}

/* Отметить все датчики шины состоянием st */
static void mark_bus(ds_sched_t *d, int bus, int st)
{
  for (int i = 0; i < d->count; i++) {
    if (d->s[i].bus == bus) {
      d->s[i].status = st;
      d->s[i].n_fail++;
    }
  }
  d->bus_fail |= (uint8_t)(1U << bus);
}

static int bus_used(const ds_sched_t *d, int bus)
{
  for (int i = 0; i < d->count; i++) {
    if (d->s[i].bus == bus) {
      return 1;
    }
  }
  return 0;
}

/* Сброс с учётом счётчиков шины: 1 — можно продолжать */
static int bus_reset(ds_sched_t *d, int bus, int *st_out)
{
  int r = d->ops->reset(d->ops->ctx, bus);
  if (r < 0) {
    d->bus[bus].bus_low++;
    *st_out = DS_ST_BUS_LOW;
    return 0;
  }
  if (r == 0) {
    d->bus[bus].no_presence++;
    *st_out = DS_ST_NO_PRESENCE;
    return 0;
  }
  return 1;
}

/* Чтение блокнота одного датчика: SM_DS_* или -DS_ST_* при ошибке шины */
static int read_scratchpad(ds_sched_t *d, ds_sensor_t *s, uint8_t sp[9])
{
  int st;
  if (!bus_reset(d, s->bus, &st)) {
    return -st;
  }
  d->ops->write_byte(d->ops->ctx, s->bus, 0x55U);       /* Match ROM */
  for (int i = 0; i < 8; i++) {
    d->ops->write_byte(d->ops->ctx, s->bus, s->rom[i]);
  }
  d->ops->write_byte(d->ops->ctx, s->bus, 0xBEU);       /* Read Scratchpad */
  for (int i = 0; i < 9; i++) {
    sp[i] = d->ops->read_byte(d->ops->ctx, s->bus);
  }
  int16_t raw;
  double t;
  uint8_t bits;
  int rc = sm_ds18b20_check(sp, s->rom[0], &raw, &t, &bits);
  if (rc == SM_DS_OK) {
    s->raw = raw;
    s->temp_c = t;
    s->res_bits = bits;
  }
  return rc;
}

static void read_one(ds_sched_t *d, ds_sensor_t *s)
{
  if (d->bus_fail & (1U << s->bus)) {
    return;                       /* шина уже отмечена в этом цикле */
  }
  uint8_t sp[9];
  int rc = read_scratchpad(d, s, sp);
  if (rc == SM_DS_CRC) {
    s->n_retry++;
    rc = read_scratchpad(d, s, sp);
  }
  switch (rc) {
    case SM_DS_OK:
      s->status = DS_ST_OK;
      s->conv_ms = d->conv_ms;
      s->seq = d->seq + 1U;
      s->n_ok++;
      break;
    case SM_DS_CRC:  s->status = DS_ST_CRC;  s->n_crc++;  s->n_fail++; break;
    case SM_DS_POR:  s->status = DS_ST_POR;  s->n_por++;  s->n_fail++; break;
    case SM_DS_ZERO: s->status = DS_ST_ZERO; s->n_zero++; s->n_fail++; break;
    default:
      s->status = -rc;
      s->n_fail++;
      break;
  }
}

int ds_poll(ds_sched_t *d, uint32_t now_ms)
{
  switch (d->state) {
    case S_CONVERT:
      for (int b = 0; b < DS_MAX_BUS; b++) {
        int st;
        if (!bus_used(d, b)) {
          continue;
        }
        if (!bus_reset(d, b, &st)) {
          mark_bus(d, b, st);
          continue;
        }
        d->ops->write_byte(d->ops->ctx, b, 0xCCU);      /* Skip ROM */
        d->ops->write_byte(d->ops->ctx, b, 0x44U);      /* Convert T */
        d->converting |= (uint8_t)(1U << b);
      }
      d->state = d->converting ? S_WAIT : S_DONE;
      return 0;

    case S_WAIT:
      if ((uint32_t)(now_ms - d->t0) < DS_CONV_WAIT_MS) {
        return 0;
      }
      d->t_poll = now_ms - DS_POLL_MS;    /* первая проверка — сразу */
      d->state = S_CHECK;
      /* fall through */
    case S_CHECK: {
      if ((uint32_t)(now_ms - d->t_poll) < DS_POLL_MS) {
        return 0;
      }
      d->t_poll = now_ms;
      uint8_t done = 0;
      for (int b = 0; b < DS_MAX_BUS; b++) {
        if ((d->converting & (1U << b)) && d->ops->read_bit(d->ops->ctx, b)) {
          done |= (uint8_t)(1U << b);   /* датчики отвечают 1 по окончании */
        }
      }
      if (done == d->converting) {
        d->conv_ms = now_ms - d->t0;
        d->idx = 0;
        d->state = S_READ;
        return 0;
      }
      if ((uint32_t)(now_ms - d->t0) >= DS_CONV_TIMEOUT_MS) {
        for (int b = 0; b < DS_MAX_BUS; b++) {
          if ((d->converting & (1U << b)) && !(done & (1U << b))) {
            d->bus[b].timeouts++;
            mark_bus(d, b, DS_ST_TIMEOUT);
          }
        }
        d->conv_ms = now_ms - d->t0;
        d->idx = 0;
        d->state = S_READ;
      }
      return 0;
    }

    case S_READ:
      if (d->idx < d->count) {
        read_one(d, &d->s[d->idx]);   /* по одному датчику за шаг */
        d->idx++;
        return 0;
      }
      d->state = S_DONE;
      /* fall through */
    case S_DONE:
      d->seq++;
      d->state = S_IDLE;
      return 1;

    default:
      return 0;
  }
}
