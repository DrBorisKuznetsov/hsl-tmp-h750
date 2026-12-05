/*
 * DS18B20 polling on 1-Wire buses without blocking the main loop.
 *
 * Cycle: on each bus with sensors, reset, Skip ROM, Convert T (all sensors at once);
 * wait DS_CONV_WAIT_MS without holding the bus; then check readiness with a read slot
 * (every DS_POLL_MS up to DS_CONV_TIMEOUT_MS, otherwise TIMEOUT); then read each sensor's
 * scratchpad, one per step (Match ROM, Read Scratchpad). The scratchpad is checked by
 * sm_ds18b20_check(): on CRC error, one re-read; 85.0 °C after power-up and an all-zero
 * scratchpad are rejected. A line held low before reset is BUS_LOW.
 *
 * The module does not touch hardware: bus operations are passed in a ds_bus_ops_t table
 * (ow.c on the instrument, a bus simulation in unit tests), time as the now_ms argument.
 */
#ifndef DS_SCHED_H
#define DS_SCHED_H

#include <stdint.h>

#define DS_MAX_SENSORS      16
#define DS_MAX_BUS          2
#define DS_CONV_WAIT_MS     750U
#define DS_CONV_TIMEOUT_MS  1000U
#define DS_POLL_MS          10U

typedef struct {
  int     (*reset)(void *ctx, int bus);       /* 1 = presence, 0 = none, -1 = line held low */
  void    (*write_byte)(void *ctx, int bus, uint8_t b);
  uint8_t (*read_byte)(void *ctx, int bus);
  int     (*read_bit)(void *ctx, int bus);
  void    *ctx;
} ds_bus_ops_t;

enum {
  DS_ST_NONE = 0,     /* not read yet */
  DS_ST_OK,
  DS_ST_CRC,          /* CRC failed, also on retry */
  DS_ST_POR,          /* 85.0 °C after power-up */
  DS_ST_ZERO,         /* all-zero scratchpad */
  DS_ST_NO_PRESENCE,  /* no presence pulse on reset */
  DS_ST_BUS_LOW,      /* line held low */
  DS_ST_TIMEOUT,      /* conversion did not finish within DS_CONV_TIMEOUT_MS */
};

typedef struct {
  uint8_t  rom[8];
  uint8_t  bus;
  int      status;      /* DS_ST_* of the last cycle */
  int16_t  raw;         /* last valid value */
  double   temp_c;
  uint8_t  res_bits;
  uint32_t conv_ms;     /* conversion time in the cycle that produced the value */
  uint32_t seq;         /* cycle that produced the last valid value */
  /* counters since start */
  uint32_t n_ok, n_crc, n_retry, n_por, n_zero, n_fail;
} ds_sensor_t;

typedef struct {
  uint32_t bus_low, no_presence, timeouts;
} ds_bus_stats_t;

typedef struct {
  const ds_bus_ops_t *ops;
  ds_sensor_t    s[DS_MAX_SENSORS];
  int            count;
  ds_bus_stats_t bus[DS_MAX_BUS];
  int            state;
  int            idx;
  uint32_t       t0, t_poll;
  uint32_t       conv_ms;
  uint8_t        converting;     /* mask of buses with a conversion running */
  uint8_t        bus_fail;       /* mask of buses with an error in this cycle */
  uint32_t       seq;            /* completed cycles */
  uint32_t       cycles_started;
} ds_sched_t;

void ds_init(ds_sched_t *d, const ds_bus_ops_t *ops);
void ds_clear(ds_sched_t *d);                       /* empty the table (not during a cycle) */
int  ds_add(ds_sched_t *d, int bus, const uint8_t rom[8]);   /* 0 = table full */
int  ds_busy(const ds_sched_t *d);
/* Start a cycle: 0 = already running or no sensors */
int  ds_start(ds_sched_t *d, uint32_t now_ms);
/* Step: 1 = the cycle has just finished (d->seq incremented) */
int  ds_poll(ds_sched_t *d, uint32_t now_ms);
const char *ds_status_str(int st);

#endif /* DS_SCHED_H */
