#ifndef DHT22_H
#define DHT22_H

#include <stdint.h>

enum {
  DHT_OK           = 0,
  DHT_ERR_LINE_LOW = 1,
  DHT_ERR_NO_RESP  = 2,
  DHT_ERR_TIMEOUT  = 3,   /* кадр оборвался (меньше 42 спадов) */
  DHT_ERR_CRC      = 4,
  DHT_ERR_FRAME    = 5,   /* интервал вне допуска или лишние спады */
  DHT_ERR_NONE     = 6,   /* ещё не опрашивался */
};

typedef struct {
  double   rh;
  double   temp_c;
  uint8_t  raw[5];
  int      status;
  uint32_t t_ms;        /* HAL_GetTick() опроса */
  uint32_t seq;         /* номер опроса */
} dht22_reading_t;

typedef struct {
  uint32_t reads, ok, line_low, no_resp, timeout, crc, frame;
  uint32_t last_falls;  /* спадов в последнем кадре */
} dht22_stats_t;

/*
 * Опрос DHT22 на PD5 без запрета прерываний: старт-импульс 1,5 мс (без ожидания), затем
 * линия отпускается, спады фиксирует прерывание EXTI5 (метки DWT CYCCNT), кадр разбирает
 * sm_dht22_from_falls(). Опрос не чаще раза в DHT22_MIN_INTERVAL_MS (ограничение датчика);
 * последнее значение хранится в кэше.
 */
#define DHT22_START_US         1500U
#define DHT22_MIN_INTERVAL_MS  2000U
#define DHT22_FRAME_MS         8U

void dht22_init(void);
int  dht22_line_level(void);
void dht22_poll(void);                 /* из основного цикла */
/* Последнее значение моложе DHT22_MIN_INTERVAL_MS и верное: 1 */
int  dht22_fresh(void);
/* Запросить новый опрос (выполнится, как только пройдёт 2 с после предыдущего);
 * возвращает номер, с которым сравнивать dht22_last()->seq */
uint32_t dht22_request(void);
const dht22_reading_t *dht22_last(void);
const dht22_stats_t   *dht22_stats(void);
const char *dht22_err_str(int status);

#endif /* DHT22_H */
