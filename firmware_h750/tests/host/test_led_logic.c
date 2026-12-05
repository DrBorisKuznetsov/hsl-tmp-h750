/*
 * Unit tests of the D2 indication logic (led_logic.c): priorities,
 * timing diagrams, IDENT return after 30 s, host activity flashes, time wraparound.
 */
#include "minitest.h"
#include "led_logic.h"

/* Milliseconds on within [t0, t0 + len) */
static unsigned on_ms(led_logic_t *l, uint32_t t0, uint32_t len)
{
  unsigned n = 0;
  for (uint32_t i = 0; i < len; i++) {
    n += (unsigned)led_level(l, t0 + i);
  }
  return n;
}

/* Number of flashes (0 -> 1 edges) within [t0, t0 + len) */
static unsigned edges(led_logic_t *l, uint32_t t0, uint32_t len)
{
  unsigned n = 0;
  int prev = 0;                       /* do not look into the past: led_mode changes state */
  for (uint32_t i = 0; i < len; i++) {
    int v = led_level(l, t0 + i);
    n += (unsigned)(v && !prev);
    prev = v;
  }
  return n;
}

/* Millisecond run with host commands every period ms starting at first (until last);
 * returns the ms on, *n_edges = number of flashes */
static unsigned run_cmds(led_logic_t *l, uint32_t t0, uint32_t len, uint32_t first,
                           uint32_t period, uint32_t last, unsigned *n_edges)
{
  unsigned on = 0, n = 0;
  int prev = 0;
  for (uint32_t i = 0; i < len; i++) {
    uint32_t t = t0 + i;
    if (t >= first && t <= last && (t - first) % period == 0U) {
      led_activity(l, t);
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

MT_TEST(post_then_dark_idle)
{
  led_logic_t l;
  ready(&l, 1000);
  MT_ASSERT_EQ_INT(LED_ST_POST, led_state(&l, 1000));
  MT_ASSERT_EQ_INT(300, (int)on_ms(&l, 1000, 300));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 1300));
  /* no host traffic: D2 stays off (no heartbeat) */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 1300, 30000));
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
  l.uart_active = 1;                         /* control over USART1 clears NOLINK */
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
  /* FATAL is above everything, including OFF mode and warning */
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
  /* above IDENT, POST, NOLINK and the activity flash */
  led_set_mode(&l, LED_REQ_IDENT, 20000);
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20000));
  l.usb_configured = 0;
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20000));
  led_activity(&l, 20000);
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
  /* above NOLINK and the activity flash */
  l.usb_configured = 0;
  MT_ASSERT_EQ_INT(LED_ST_IDENT, led_state(&l, 6000));
  l.usb_configured = 1;
  MT_ASSERT_EQ_INT(LED_ST_IDENT, led_state(&l, 34999));
  MT_ASSERT_EQ_INT(LED_REQ_AUTO, led_mode(&l, 35000));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 35000));
  /* after the return: off */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 35000, 8000));
}

MT_TEST(ident_restart_and_cancel)
{
  led_logic_t l;
  ready(&l, 0);
  led_set_mode(&l, LED_REQ_IDENT, 1000);
  led_set_mode(&l, LED_REQ_IDENT, 25000);   /* repeated command restarts the countdown */
  MT_ASSERT_EQ_INT(LED_REQ_IDENT, led_mode(&l, 54999));
  MT_ASSERT_EQ_INT(LED_REQ_AUTO, led_mode(&l, 55000));
  led_set_mode(&l, LED_REQ_IDENT, 60000);
  led_set_mode(&l, LED_REQ_AUTO, 61000);    /* early by AUTO */
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, 61000));
  led_set_mode(&l, LED_REQ_IDENT, 62000);
  led_set_mode(&l, LED_REQ_OFF, 63000);     /* or OFF */
  MT_ASSERT_EQ_INT(LED_ST_DARK, led_state(&l, 63000));
  led_set_mode(&l, 7, 64000);               /* unknown value = AUTO */
  MT_ASSERT_EQ_INT(LED_REQ_AUTO, led_mode(&l, 64000));
}

MT_TEST(off_is_dark)
{
  led_logic_t l;
  ready(&l, 0);
  led_set_mode(&l, LED_REQ_OFF, 0);
  MT_ASSERT_EQ_INT(LED_ST_DARK, led_state(&l, 0));          /* POST too */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 0, 20000));
  l.warning = 1;
  l.usb_configured = 0;
  led_activity(&l, 5000);
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 0, 20000));
  led_set_mode(&l, LED_REQ_AUTO, 20000);
  MT_ASSERT_EQ_INT(LED_ST_WARN, led_state(&l, 20000));
}

MT_TEST(act_flash_50ms_per_command)
{
  led_logic_t l;
  unsigned e;
  ready(&l, 0);
  led_activity(&l, 10000);
  MT_ASSERT_EQ_INT(LED_ST_ACT, led_state(&l, 10000));
  MT_ASSERT(led_level(&l, 10049) && !led_level(&l, 10050));
  /* polling every 500 ms: a flash for every command */
  ready(&l, 0);
  MT_ASSERT_EQ_INT(20 * 50, (int)run_cmds(&l, 10000, 10000, 10000, 500, 19999, &e));
  MT_ASSERT_EQ_INT(20, (int)e);
  /* commands every 150 ms: every one flashes too (1000, 1150, ... 1900) */
  ready(&l, 0);
  MT_ASSERT_EQ_INT(7 * 50, (int)run_cmds(&l, 1000, 1000, 1000, 150, 1999, &e));
  MT_ASSERT_EQ_INT(7, (int)e);
  /* continuous stream (every ms): 50/50 ms flicker, 10 flashes per second */
  ready(&l, 0);
  MT_ASSERT_EQ_INT(500, (int)run_cmds(&l, 1000, 1000, 1000, 1, 1999, &e));
  MT_ASSERT_EQ_INT(10, (int)e);
}

MT_TEST(dark_after_traffic)
{
  led_logic_t l;
  unsigned e;
  ready(&l, 0);
  MT_ASSERT_EQ_INT(10 * 50, (int)run_cmds(&l, 2000, 18050, 2000, 2000, 20000, &e));
  MT_ASSERT_EQ_INT(10, (int)e);
  /* traffic stopped: D2 off */
  MT_ASSERT_EQ_INT(0, (int)on_ms(&l, 20050, 20000));
}

MT_TEST(time_wraparound)
{
  led_logic_t l, m, n;
  uint32_t t0 = 0xFFFFFF00UL;
  ready(&l, t0);
  MT_ASSERT_EQ_INT(LED_ST_POST, led_state(&l, t0 + 299U));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&l, t0 + 300U));
  ready(&m, 0xFFFFF000UL);
  led_activity(&m, 0xFFFFFFF0UL);
  MT_ASSERT_EQ_INT(LED_ST_ACT, led_state(&m, 0x00000021UL));
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&m, 0x00000022UL));
  led_activity(&m, 0x00000040UL);             /* < 100 ms after the previous one: no flash */
  MT_ASSERT_EQ_INT(LED_ST_IDLE, led_state(&m, 0x00000040UL));
  led_activity(&m, 0x00000054UL);             /* exactly 100 ms: flash */
  MT_ASSERT_EQ_INT(LED_ST_ACT, led_state(&m, 0x00000054UL));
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

MT_TEST(pwm_duty)
{
  unsigned on = 0;
  for (uint32_t ph = 0; ph < 240000U; ph++) {
    on += (unsigned)led_pwm_level(ph, 240000U, 20U);
  }
  MT_ASSERT_EQ_INT(48000, (int)on);
  MT_ASSERT(led_pwm_level(0, 240000U, 20U) && !led_pwm_level(47999U + 1U, 240000U, 20U));
  MT_ASSERT(led_pwm_level(239999U, 240000U, 100U));
  MT_ASSERT(!led_pwm_level(0, 240000U, 0U));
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
  MT_RUN(post_then_dark_idle);
  MT_RUN(post_shown_even_without_link);
  MT_RUN(nolink_slow_pulse);
  MT_RUN(fatal_triple_flash);
  MT_RUN(warning_double_flash);
  MT_RUN(ident_5hz_and_timeout);
  MT_RUN(ident_restart_and_cancel);
  MT_RUN(off_is_dark);
  MT_RUN(act_flash_50ms_per_command);
  MT_RUN(dark_after_traffic);
  MT_RUN(time_wraparound);
  MT_RUN(pin_polarity);
  MT_RUN(pwm_duty);
  MT_RUN(state_names);
  MT_RUN(led_test_parse_args);
  return MT_REPORT();
}
