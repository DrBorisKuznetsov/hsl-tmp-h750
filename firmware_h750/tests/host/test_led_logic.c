/*
 * Модульные тесты логики индикации D2 (led_logic.c): приоритеты раздела 7.3 спецификации,
 * временные диаграммы, возврат IDENT через 30 с, ограничение вспышек цикла, перенос времени.
 */
#include "minitest.h"
#include "led_logic.h"

/* Включённые миллисекунды в [t0, t0 + len) */
static unsigned on_ms(led_logic_t *l, uint32_t t0, uint32_t len)
{
  unsigned n = 0;
  for (uint32_t i = 0; i < len; i++) {
    n += (unsigned)led_level(l, t0 + i);
  }
  return n;
}

/* Число вспышек (фронтов 0 -> 1) в [t0, t0 + len) */
static unsigned edges(led_logic_t *l, uint32_t t0, uint32_t len)
{
  unsigned n = 0;
  int prev = 0;                       /* не смотреть в прошлое: led_mode меняет состояние */
  for (uint32_t i = 0; i < len; i++) {
    int v = led_level(l, t0 + i);
    n += (unsigned)(v && !prev);
    prev = v;
  }
  return n;
}

/* Прогон по миллисекундам с циклами измерения каждые period мс начиная с first (до t0 + len);
 * возвращает включённые мс, в *n_edges — число вспышек */
static unsigned run_cycles(led_logic_t *l, uint32_t t0, uint32_t len, uint32_t first,
                           uint32_t period, uint32_t last, unsigned *n_edges)
{
  unsigned on = 0, n = 0;
  int prev = 0;
  for (uint32_t i = 0; i < len; i++) {
    uint32_t t = t0 + i;
    if (t >= first && t <= last && (t - first) % period == 0U) {
      led_cycle_done(l, t);
    }
    int v = led_level(l, t);
    on += (unsigned)v;
    n += (unsigned)(v && !prev);
    prev = v;
  }
  *n_edges = n;
  return on;
}

static void ready(led_logic_t *l, uint32_t now)
{
  led_init(l, now);
  l->usb_configured = 1;
}

MT_TEST(post_then_idle)
{
  led_logic_t l;
  ready(&l, 1000);
  MT_ASSERT_EQ_INT(LED_ST_POST, led_state(&l, 1000));
  MT_ASSERT_EQ_INT(300, (int)on_ms(&l, 1000, 300));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 1300));
  /* пульс жизни 50 мс через 4 с после конца POST, далее каждые 4 с */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 1300, 4000));
  MT_ASSERT_EQ_INT(50, (int)on_ms(&l, 5300, 4000));
  MT_ASSERT(led_level(&l, 5300) && led_level(&l, 5349) && !led_level(&l, 5350));
  MT_ASSERT_EQ_INT(5, (int)edges(&l, 5000, 20000));
}

MT_TEST(post_shown_even_without_link)
{
  led_logic_t l;
  led_init(&l, 0);
  MT_ASSERT_EQ_INT(LED_ST_POST, led_state(&l, 0));
  MT_ASSERT_EQ_INT(LED_ST_NOLINK, led_state(&l, 300));
}

MT_TEST(nolink_slow_pulse)
{
  led_logic_t l;
  led_init(&l, 0);
  MT_ASSERT_EQ_INT(LED_ST_NOLINK, led_state(&l, 10000));
  MT_ASSERT_EQ_INT(500, (int)on_ms(&l, 10000, 2000));
  MT_ASSERT_EQ_INT(5, (int)edges(&l, 10000, 10000));
  l.uart_active = 1;                         /* управление по USART1 снимает NOLINK */
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 10000));
  l.uart_active = 0;
  l.usb_configured = 1;
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 10000));
}

MT_TEST(fatal_triple_flash)
{
  led_logic_t l;
  ready(&l, 0);
  l.fatal = 1;
  MT_ASSERT_EQ_INT(LED_ST_FATAL, led_state(&l, 16000));
  MT_ASSERT_EQ_INT(300, (int)on_ms(&l, 16000, 1600));
  MT_ASSERT_EQ_INT(3, (int)edges(&l, 16000, 1600));
  MT_ASSERT(led_level(&l, 16000) && !led_level(&l, 16100) && led_level(&l, 16200));
  MT_ASSERT(!led_level(&l, 16500) && !led_level(&l, 17599));
  /* FATAL выше всех, в том числе режима OFF и предупреждения */
  l.warning = 1;
  led_set_mode(&l, LED_REQ_OFF, 16000);
  MT_ASSERT_EQ_INT(LED_ST_FATAL, led_state(&l, 16000));
}

MT_TEST(warning_double_flash)
{
  led_logic_t l;
  ready(&l, 0);
  l.warning = 1;
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20000));
  MT_ASSERT_EQ_INT(200, (int)on_ms(&l, 20000, 2000));
  MT_ASSERT_EQ_INT(2, (int)edges(&l, 20000, 2000));
  MT_ASSERT(led_level(&l, 20099) && !led_level(&l, 20100) && !led_level(&l, 20249));
  MT_ASSERT(led_level(&l, 20250) && led_level(&l, 20349) && !led_level(&l, 20350));
  /* выше IDENT, POST, NOLINK и вспышки цикла */
  led_set_mode(&l, LED_REQ_IDENT, 20000);
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20000));
  l.usb_configured = 0;
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20000));
  led_cycle_done(&l, 20000);
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20010));
  l.warning = 0;
  MT_ASSERT_EQ_INT(LED_ST_IDENT, led_state(&l, 20010));
}

MT_TEST(ident_5hz_and_timeout)
{
  led_logic_t l;
  ready(&l, 0);
  led_set_mode(&l, LED_REQ_IDENT, 5000);
  MT_ASSERT_EQ_INT(LED_REQ_IDENT, led_mode(&l, 5000));
  MT_ASSERT_EQ_INT(LED_ST_IDENT, led_state(&l, 5000));
  MT_ASSERT_EQ_INT(500, (int)on_ms(&l, 5000, 1000));
  MT_ASSERT_EQ_INT(5, (int)edges(&l, 5000, 1000));
  /* выше NOLINK и вспышки цикла */
  l.usb_configured = 0;
  MT_ASSERT_EQ_INT(LED_ST_IDENT, led_state(&l, 6000));
  l.usb_configured = 1;
  MT_ASSERT_EQ_INT(LED_ST_IDENT, led_state(&l, 34999));
  MT_ASSERT_EQ_INT(LED_REQ_AUTO, led_mode(&l, 35000));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 35000));
  /* после возврата пульс — через полный период */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 35000, 4000));
  MT_ASSERT_EQ_INT(50, (int)on_ms(&l, 39000, 4000));
}

MT_TEST(ident_restart_and_cancel)
{
  led_logic_t l;
  ready(&l, 0);
  led_set_mode(&l, LED_REQ_IDENT, 1000);
  led_set_mode(&l, LED_REQ_IDENT, 25000);   /* повторная команда — отсчёт заново */
  MT_ASSERT_EQ_INT(LED_REQ_IDENT, led_mode(&l, 54999));
  MT_ASSERT_EQ_INT(LED_REQ_AUTO, led_mode(&l, 55000));
  led_set_mode(&l, LED_REQ_IDENT, 60000);
  led_set_mode(&l, LED_REQ_AUTO, 61000);    /* досрочно по AUTO */
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 61000));
  led_set_mode(&l, LED_REQ_IDENT, 62000);
  led_set_mode(&l, LED_REQ_OFF, 63000);     /* или OFF */
  MT_ASSERT_EQ_INT(LED_ST_DARK, led_state(&l, 63000));
  led_set_mode(&l, 7, 64000);               /* неизвестное значение — AUTO */
  MT_ASSERT_EQ_INT(LED_REQ_AUTO, led_mode(&l, 64000));
}

MT_TEST(off_is_dark)
{
  led_logic_t l;
  ready(&l, 0);
  led_set_mode(&l, LED_REQ_OFF, 0);
  MT_ASSERT_EQ_INT(LED_ST_DARK, led_state(&l, 0));          /* и POST тоже */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 0, 20000));
  l.warning = 1;
  l.usb_configured = 0;
  led_cycle_done(&l, 5000);
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 0, 20000));
  led_set_mode(&l, LED_REQ_AUTO, 20000);
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20000));
}

MT_TEST(meas_flash_80ms_rate_limited)
{
  led_logic_t l;
  unsigned e;
  ready(&l, 0);
  led_cycle_done(&l, 10000);
  MT_ASSERT_EQ_INT(LED_ST_MEAS, led_state(&l, 10000));
  MT_ASSERT(led_level(&l, 10079) && !led_level(&l, 10080));
  /* циклы каждые 500 мс: вспышка не чаще раза в 2 с (10.0, 12.0, ... 18.0 с) */
  ready(&l, 0);
  MT_ASSERT_EQ_INT(400, (int)run_cycles(&l, 10000, 10000, 10000, 500, 19999, &e));
  MT_ASSERT_EQ_INT(5, (int)e);
  /* циклы каждые 3 с: вспышка на каждый */
  ready(&l, 0);
  MT_ASSERT_EQ_INT(320, (int)run_cycles(&l, 1000, 12000, 1000, 3000, 12999, &e));
  MT_ASSERT_EQ_INT(4, (int)e);
  /* циклы каждые 1.5 с: 1.0 (вспышка), 2.5, 4.0 (вспышка), 5.5, 7.0 (вспышка) */
  ready(&l, 0);
  MT_ASSERT_EQ_INT(240, (int)run_cycles(&l, 1000, 7000, 1000, 1500, 7999, &e));
  MT_ASSERT_EQ_INT(3, (int)e);
}

MT_TEST(idle_pulse_follows_last_flash)
{
  led_logic_t l;
  unsigned e;
  ready(&l, 0);
  /* непрерывный цикл 2 с: только вспышки 80 мс, без пульса 50 мс между ними */
  MT_ASSERT_EQ_INT(10 * 80, (int)run_cycles(&l, 2000, 18080, 2000, 2000, 20000, &e));
  MT_ASSERT_EQ_INT(10, (int)e);
  /* после остановки — пульс через 4 с от последней вспышки */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 20080, 3920));
  MT_ASSERT(led_level(&l, 24000) && !led_level(&l, 24050));
  MT_ASSERT(led_level(&l, 28000));
}

MT_TEST(time_wraparound)
{
  led_logic_t l, m, n;
  uint32_t t0 = 0xFFFFFF00UL;
  ready(&l, t0);
  MT_ASSERT_EQ_INT(LED_ST_POST, led_state(&l, t0 + 299U));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, t0 + 300U));
  ready(&m, 0xFFFFF000UL);
  led_cycle_done(&m, 0xFFFFFFF0UL);
  MT_ASSERT_EQ_INT(LED_ST_MEAS, led_state(&m, 0x0000003FUL));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&m, 0x00000040UL));
  led_cycle_done(&m, 0x00000100UL);           /* < 2 с после прошлой — без вспышки */
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&m, 0x00000100UL));
  led_cycle_done(&m, 0x000007F0UL);           /* ровно 2 с — вспышка */
  MT_ASSERT_EQ_INT(LED_ST_MEAS, led_state(&m, 0x000007F0UL));
  ready(&n, 0xFFFF0000UL);
  led_set_mode(&n, LED_REQ_IDENT, 0xFFFFF100UL);
  MT_ASSERT_EQ_INT(LED_REQ_IDENT, led_mode(&n, (uint32_t)(0xFFFFF100U + 29999U)));
  MT_ASSERT_EQ_INT(LED_REQ_AUTO, led_mode(&n, (uint32_t)(0xFFFFF100U + 30000U)));
}

MT_TEST(pin_polarity)
{
  MT_ASSERT_EQ_INT(1, led_pin_level(1, 1));
  MT_ASSERT_EQ_INT(0, led_pin_level(0, 1));
  MT_ASSERT_EQ_INT(0, led_pin_level(1, 0));
  MT_ASSERT_EQ_INT(1, led_pin_level(0, 0));
  MT_ASSERT_EQ_INT(1, led_pin_level(5, 1));
}

MT_TEST(state_names)
{
  for (int s = LED_ST_FATAL; s <= LED_ST_DARK; s++) {
    MT_ASSERT(led_state_name(s)[0] != '?');
  }
  MT_ASSERT(led_state_name(0)[0] == '?');
}

MT_TEST(led_test_parse_args)
{
  uint32_t ms = 0;
  MT_ASSERT_EQ_INT(0, led_test_parse("LEDTEST", &ms));
  MT_ASSERT_EQ_INT(5000, (int)ms);
  ms = 0;
  MT_ASSERT_EQ_INT(0, led_test_parse("LEDTEST MEAS", &ms));
  MT_ASSERT_EQ_INT(5000, (int)ms);
  MT_ASSERT_EQ_INT(0, led_test_parse("LEDTEST MEAS 2", &ms));
  MT_ASSERT_EQ_INT(2000, (int)ms);
  MT_ASSERT_EQ_INT(0, led_test_parse("LEDTEST MEAS  300", &ms));
  MT_ASSERT_EQ_INT(300000, (int)ms);
  MT_ASSERT_EQ_INT(0, led_test_parse("LEDTEST MEAS 600", &ms));
  MT_ASSERT_EQ_INT(600000, (int)ms);
  ms = 77;
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST MEAS 601", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST MEAS 0", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST MEAS 99999999999", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST MEAS -5", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST MEAS 5X", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST MEAS5", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST BP 5", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST 5", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTESTX", &ms));
  MT_ASSERT_EQ_INT(-1, led_test_parse("LEDTEST MEASURE", &ms));
  MT_ASSERT_EQ_INT(77, (int)ms);
}

int main(void)
{
  MT_RUN(post_then_idle);
  MT_RUN(post_shown_even_without_link);
  MT_RUN(nolink_slow_pulse);
  MT_RUN(fatal_triple_flash);
  MT_RUN(warning_double_flash);
  MT_RUN(ident_5hz_and_timeout);
  MT_RUN(ident_restart_and_cancel);
  MT_RUN(off_is_dark);
  MT_RUN(meas_flash_80ms_rate_limited);
  MT_RUN(idle_pulse_follows_last_flash);
  MT_RUN(time_wraparound);
  MT_RUN(pin_polarity);
  MT_RUN(state_names);
  MT_RUN(led_test_parse_args);
  return MT_REPORT();
}
