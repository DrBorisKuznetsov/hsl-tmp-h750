/*
 * Прибор за разбором SCPI (этап 4, упрощённый набор): выполнение команд scpi_table[] над
 * измерительным движком, DS18B20 и DHT22. Старые команды (NTC?, TEMP?, ...) остаются в main.c;
 * строка, похожая на SCPI (scpi_is_scpi), идёт сюда. Очередь ошибок — своя у каждого интерфейса.
 *
 * Значения: 101..105 — температура NTC (°C), 106 — отношение REF (0..1), 201..208 — DS18B20 (°C),
 * 301 — температура DHT22 (°C), 302 — влажность (%). Нет данных, канал выключен или ошибка —
 * 9.91E+37. :MEAS? ждёт нового цикла АЦП (и DS18B20/DHT22, если они в списке); :FETC? отдаёт
 * последний цикл сразу.
 */
#ifndef SCPI_DEV_H
#define SCPI_DEV_H

#include <stddef.h>
#include <stdint.h>
#include "ds_sched.h"
#include "cal_store.h"

typedef struct {
  void (*write)(int ch, const char *buf, size_t len);   /* ответ в интерфейс ch */
  ds_sched_t *ds;
  int  (*ow_scan)(void);                                /* поиск 1-Wire, число устройств */
  void (*dfu)(void);                                    /* перейти в загрузчик ST */
  void (*reboot)(void);                                 /* перезапуск после отправки ответа */
  void (*idn)(char *buf, size_t size);                  /* строка *IDN? без CR LF */
  void (*diag)(char *buf, size_t size);                 /* строка :DIAG? без CR LF */
  const cal_flash_t *cal;                               /* хранилище калибровок; NULL — нет */
  void (*led_set)(int mode);                            /* :SYST:LED, *RST (LED_MODE_*) */
  int  (*led_get)(void);                                /* режим с учётом возврата IDENT */
  void (*cycle_done)(void);                             /* цикл по :MEAS?/:INIT/CONT завершён */
} scpi_env_t;

#define SCPI_DEV_NCH        2       /* интерфейсы: 0 — USB, 1 — USART1 */
#define SCPI_DEV_MEAS_MS    8000U   /* предел ожидания :MEAS? */
#define SCPI_NAN_STR        "9.91E+37"

enum { LED_MODE_AUTO = 0, LED_MODE_OFF, LED_MODE_IDENT };

void scpi_dev_init(const scpi_env_t *env);
/* Строка SCPI из интерфейса ch (терминатор уже снят) */
void scpi_dev_line(int ch, const char *line);
/* Из основного цикла: завершение :MEAS?, непрерывный опрос (:INIT:CONT ON) */
void scpi_dev_poll(uint32_t now_ms);
/* Идёт отложенный запрос в интерфейсе ch */
int  scpi_dev_busy(int ch);
/* Новая строка (любая) в интерфейсе ch: отложенный запрос отменяется, ошибка -410 */
void scpi_dev_interrupt(int ch);
int  scpi_dev_led_mode(void);
/* Состояние хранилища и код загрузки при запуске (CAL_OK, CAL_EMPTY, CAL_ERR_IO; -1 — нет flash) */
const cal_state_t *scpi_dev_cal_state(void);
int  scpi_dev_cal_boot(void);
/* Сервисная CALCORRUPT: испортить копию 0 (A) / 1 (B) во flash; 0 — успешно */
int  scpi_dev_cal_corrupt(int slot);

#endif /* SCPI_DEV_H */
