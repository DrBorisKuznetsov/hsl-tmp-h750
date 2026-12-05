/*
 * D2 indication logic (see led_logic.h). Time in ms with wraparound (uint32_t).
 */
#include "led_logic.h"

#include <string.h>

void led_init(led_logic_t *l, uint32_t now)
{
  l->fatal = 0;
  l->warning = 0;
  l->usb_configured = 0;
  l->uart_active = 0;
  l->mode = LED_REQ_AUTO;
  l->boot_t = now;
  l->ident_t0 = now;
  l->flash_t = now;
  l->flash_valid = 0;
  l->anchor_t = now + LED_POST_MS;
}

void led_set_mode(led_logic_t *l, int mode, uint32_t now)
{
  if (mode != LED_REQ_OFF && mode != LED_REQ_IDENT) {
    mode = LED_REQ_AUTO;
  }
  l->mode = mode;
  if (mode == LED_REQ_IDENT) {
    l->ident_t0 = now;
  } else {
    l->anchor_t = now;          /* after IDENT/OFF the IDLE pulse comes after a full period */
  }
}

int led_mode(led_logic_t *l, uint32_t now)
{
  if (l->mode == LED_REQ_IDENT && (uint32_t)(now - l->ident_t0) >= LED_IDENT_MS) {
    l->mode = LED_REQ_AUTO;
    l->anchor_t = now;
  }
  return l->mode;
}

void led_cycle_done(led_logic_t *l, uint32_t now)
{
  if (!l->flash_valid || (uint32_t)(now - l->flash_t) >= LED_MEAS_MIN_GAP_MS) {
    l->flash_t = now;
    l->flash_valid = 1;
    l->anchor_t = now;
  }
}

int led_state(led_logic_t *l, uint32_t now)
{
  int mode = led_mode(l, now);
  if (l->fatal) {
    return LED_ST_FATAL;
  }
  if (mode == LED_REQ_OFF) {
    return LED_ST_DARK;
  }
  if (l->warning) {
    return LED_ST_WARN;
  }
  if (mode == LED_REQ_IDENT) {
    return LED_ST_IDENT;
  }
  if ((uint32_t)(now - l->boot_t) < LED_POST_MS) {
    return LED_ST_POST;
  }
  if (!l->usb_configured && !l->uart_active) {
    return LED_ST_NOLINK;
  }
  if (l->flash_valid && (uint32_t)(now - l->flash_t) < LED_MEAS_FLASH_MS) {
    return LED_ST_MEAS;
  }
  return LED_ST_IDLE;
}

int led_level(led_logic_t *l, uint32_t now)
{
  uint32_t t;
  switch (led_state(l, now)) {
    case LED_ST_FATAL:
      t = now % 1600U;
      return t < 500U && (t % 200U) < 100U;
    case LED_ST_WARN:
      t = now % 2000U;
      return t < 100U || (t >= 250U && t < 350U);
    case LED_ST_IDENT:
      return ((uint32_t)(now - l->ident_t0) % 200U) < 100U;
    case LED_ST_POST:
      return 1;
    case LED_ST_NOLINK:
      return (now % 2000U) < 500U;
    case LED_ST_MEAS:
      return 1;
    case LED_ST_IDLE:
      t = (uint32_t)(now - l->anchor_t);
      return t >= LED_IDLE_PERIOD_MS && (t % LED_IDLE_PERIOD_MS) < LED_IDLE_ON_MS;
    default:
      return 0;
  }
}

const char *led_state_name(int st)
{
  switch (st) {
    case LED_ST_FATAL:  return "FATAL";
    case LED_ST_WARN:   return "WARN";
    case LED_ST_IDENT:  return "IDENT";
    case LED_ST_POST:   return "POST";
    case LED_ST_NOLINK: return "NOLINK";
    case LED_ST_MEAS:   return "MEAS";
    case LED_ST_IDLE:   return "IDLE";
    case LED_ST_DARK:   return "DARK";
    default:            return "?";
  }
}

int led_test_parse(const char *line, uint32_t *ms)
{
  uint32_t sec = LED_TEST_DEFAULT_S;
  if (strncmp(line, "LEDTEST", 7) != 0) {
    return -1;
  }
  const char *p = line + 7;
  if (*p != 0) {
    if (strncmp(p, " MEAS", 5) != 0) {
      return -1;
    }
    p += 5;
    if (*p != 0) {
      if (*p != ' ') {
        return -1;
      }
      while (*p == ' ') {
        p++;
      }
      if (*p < '0' || *p > '9') {
        return -1;
      }
      sec = 0U;
      while (*p >= '0' && *p <= '9') {
        sec = sec * 10U + (uint32_t)(*p - '0');
        if (sec > LED_TEST_MAX_S) {
          return -1;
        }
        p++;
      }
      if (*p != 0 || sec == 0U) {
        return -1;
      }
    }
  }
  *ms = sec * 1000U;
  return 0;
}
