/*
 * Опрос датчиков DS18B20 на шинах 1-Wire без ожидания в основном цикле.
 *
 * Цикл: на каждой шине с датчиками — сброс, Skip ROM, Convert T (все датчики сразу);
 * ожидание DS_CONV_WAIT_MS без занятия шины; затем проверка готовности слотом чтения
 * (раз в DS_POLL_MS до DS_CONV_TIMEOUT_MS, иначе TIMEOUT); затем чтение блокнота каждого
 * датчика по одному за шаг (Match ROM, Read Scratchpad). Блокнот проверяется
 * sm_ds18b20_check(): ошибка CRC — одно повторное чтение; 85,0 °C после включения и блокнот
 * из нулей отбрасываются. Линия, удерживаемая в 0 перед сбросом, — BUS_LOW.
 *
 * Модуль не обращается к железу: операции шины передаются таблицей ds_bus_ops_t
 * (ow.c для прибора, имитация шины в модульных тестах), время — аргументом now_ms.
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
  int     (*reset)(void *ctx, int bus);       /* 1 — есть отклик, 0 — нет, -1 — линия в 0 */
  void    (*write_byte)(void *ctx, int bus, uint8_t b);
  uint8_t (*read_byte)(void *ctx, int bus);
  int     (*read_bit)(void *ctx, int bus);
  void    *ctx;
} ds_bus_ops_t;

enum {
  DS_ST_NONE = 0,     /* ещё не читался */
  DS_ST_OK,
  DS_ST_CRC,          /* CRC не сошлась и при повторе */
  DS_ST_POR,          /* 85,0 °C после включения */
  DS_ST_ZERO,         /* блокнот из нулей */
  DS_ST_NO_PRESENCE,  /* нет отклика на сброс */
  DS_ST_BUS_LOW,      /* линия удерживается в 0 */
  DS_ST_TIMEOUT,      /* преобразование не закончилось за DS_CONV_TIMEOUT_MS */
};

typedef struct {
  uint8_t  rom[8];
  uint8_t  bus;
  int      status;      /* DS_ST_* последнего цикла */
  int16_t  raw;         /* последнее верное значение */
  double   temp_c;
  uint8_t  res_bits;
  uint32_t conv_ms;     /* длительность преобразования в цикле, где получено значение */
  uint32_t seq;         /* цикл, в котором получено последнее верное значение */
  /* счётчики с запуска */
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
  uint8_t        converting;     /* маска шин, на которых идёт преобразование */
  uint8_t        bus_fail;       /* маска шин с ошибкой в этом цикле */
  uint32_t       seq;            /* завершённых циклов */
  uint32_t       cycles_started;
} ds_sched_t;

void ds_init(ds_sched_t *d, const ds_bus_ops_t *ops);
void ds_clear(ds_sched_t *d);                       /* таблица пуста (не во время цикла) */
int  ds_add(ds_sched_t *d, int bus, const uint8_t rom[8]);   /* 0 — таблица полна */
int  ds_busy(const ds_sched_t *d);
/* Начать цикл: 0 — уже идёт или нет датчиков */
int  ds_start(ds_sched_t *d, uint32_t now_ms);
/* Шаг: 1 — цикл только что закончился (d->seq увеличен) */
int  ds_poll(ds_sched_t *d, uint32_t now_ms);
const char *ds_status_str(int st);

#endif /* DS_SCHED_H */
