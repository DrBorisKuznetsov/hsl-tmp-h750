/*
 * Индикация D2 (MEAS, PD1) и LED_BP (PE3) по разделу 7.3 спецификации SPEC_SCPI_AND_INDICATION
 * (этап 6). Модуль только вычисляет уровень по состоянию прибора и времени, к железу не
 * обращается (проверяется на ПК, tests/host/test_led_logic.c).
 *
 * Приоритеты (1 — высший):
 *   1 FATAL  3 вспышки 100/100 мс, пауза 1000 мс (период 1600 мс)
 *   2 WARN   двойная вспышка 100/150/100/1650 мс (период 2000 мс)
 *   3 IDENT  5 Гц 100/100 мс от момента включения; через 30 с — сам возврат в AUTO
 *   4 POST   300 мс горит сразу после старта
 *   5 NOLINK USB не сконфигурирован и по USART1 не было SCPI: 500/1500 мс
 *   6 MEAS   80 мс после завершения цикла, не чаще раза в 2 с
 *   7 IDLE   AUTO: 50 мс раз в 4 с (отсчёт от последней вспышки цикла или конца POST)
 *     OFF    погашено всё, кроме FATAL (решение плана: «тёмная стойка» не скрывает отказ МК)
 *
 * Четыре основных состояния для оператора: отказ (FATAL/WARN), поиск (IDENT), нет связи
 * (NOLINK), работа (MEAS/IDLE).
 */
#ifndef LED_LOGIC_H
#define LED_LOGIC_H

#include <stdint.h>

#define LED_POST_MS          300U
#define LED_IDENT_MS         30000U
#define LED_MEAS_FLASH_MS    80U
#define LED_MEAS_MIN_GAP_MS  2000U
#define LED_IDLE_PERIOD_MS   4000U
#define LED_IDLE_ON_MS       50U

enum {
  LED_ST_FATAL = 1,
  LED_ST_WARN,
  LED_ST_IDENT,
  LED_ST_POST,
  LED_ST_NOLINK,
  LED_ST_MEAS,
  LED_ST_IDLE,
  LED_ST_DARK,          /* режим OFF */
};

enum { LED_REQ_AUTO = 0, LED_REQ_OFF, LED_REQ_IDENT };   /* как LED_MODE_* в scpi_dev.h */

typedef struct {
  /* вход: обновляет основной цикл */
  int      fatal;
  int      warning;         /* STAT:QUES != 0 */
  int      usb_configured;
  int      uart_active;     /* была верная SCPI-команда по USART1 */
  /* внутреннее состояние */
  int      mode;            /* LED_REQ_* */
  uint32_t boot_t;
  uint32_t ident_t0;
  uint32_t flash_t;         /* начало последней вспышки цикла */
  int      flash_valid;
  uint32_t anchor_t;        /* отсчёт пульса IDLE */
} led_logic_t;

void led_init(led_logic_t *l, uint32_t now);
/* Режим :SYST:LED; IDENT запускает 30-секундный отсчёт заново */
void led_set_mode(led_logic_t *l, int mode, uint32_t now);
/* Текущий режим с учётом истечения IDENT (возвращает LED_REQ_*) */
int  led_mode(led_logic_t *l, uint32_t now);
/* Цикл измерения завершён: вспышка, если прошлая была не ближе LED_MEAS_MIN_GAP_MS */
void led_cycle_done(led_logic_t *l, uint32_t now);
/* Состояние с наивысшим приоритетом (LED_ST_*) */
int  led_state(led_logic_t *l, uint32_t now);
/* Уровень D2: 1 — горит */
int  led_level(led_logic_t *l, uint32_t now);
const char *led_state_name(int st);

/* Сервисная команда LEDTEST: держит только D2 (PD1) включённым заданное время, LED_BP (PE3)
 * продолжает обычную индикацию. Разбор строки после перевода в верхний регистр:
 *   "LEDTEST", "LEDTEST MEAS" — LED_TEST_DEFAULT_S; "LEDTEST MEAS n" — n с, 1..LED_TEST_MAX_S.
 * Возвращает 0 и длительность в мс, -1 — ошибка (выход не меняется). */
#define LED_TEST_DEFAULT_S   5U
#define LED_TEST_MAX_S       600U
int  led_test_parse(const char *line, uint32_t *ms);

/* Уровень вывода (1 — высокий) для «горит/погашен» с учётом полярности светодиода */
static inline int led_pin_level(int on, int active_high)
{
  return active_high ? (on != 0) : (on == 0);
}

#endif /* LED_LOGIC_H */
