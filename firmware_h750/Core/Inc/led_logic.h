/*
 * Indication on D2 (MEAS, PD1) and LED_BP (PE3), front-panel indication scheme
 * (stage 6). The module only computes the level from instrument state and time and does not
 * touch hardware (tested on the host, tests/host/test_led_logic.c).
 *
 * Priorities (1 = highest):
 *   1 FATAL  3 flashes 100/100 ms, 1000 ms pause (period 1600 ms)
 *   2 WARN   double flash 100/150/100/1650 ms (period 2000 ms)
 *   3 IDENT  5 Hz 100/100 ms from activation; returns to AUTO by itself after 30 s
 *   4 POST   on for 300 ms right after start
 *   5 NOLINK USB not configured and no SCPI on USART1: 500/1500 ms
 *   6 MEAS   80 ms after a cycle completes, at most once per 2 s
 *   7 IDLE   AUTO: 50 ms every 4 s (counted from the last cycle flash or the end of POST)
 *     OFF    everything off except FATAL (design decision: a "dark rack" must not hide an MCU failure)
 *
 * Four main states for the operator: failure (FATAL/WARN), locate (IDENT), no link
 * (NOLINK), running (MEAS/IDLE).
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
  LED_ST_DARK,          /* OFF mode */
};

enum { LED_REQ_AUTO = 0, LED_REQ_OFF, LED_REQ_IDENT };   /* same as LED_MODE_* in scpi_dev.h */

typedef struct {
  /* inputs, updated by the main loop */
  int      fatal;
  int      warning;         /* STAT:QUES != 0 */
  int      usb_configured;
  int      uart_active;     /* a valid SCPI command came over USART1 */
  /* internal state */
  int      mode;            /* LED_REQ_* */
  uint32_t boot_t;
  uint32_t ident_t0;
  uint32_t flash_t;         /* start of the last cycle flash */
  int      flash_valid;
  uint32_t anchor_t;        /* IDLE pulse reference */
} led_logic_t;

void led_init(led_logic_t *l, uint32_t now);
/* :SYST:LED mode; IDENT restarts the 30-second countdown */
void led_set_mode(led_logic_t *l, int mode, uint32_t now);
/* Current mode with IDENT expiry applied (returns LED_REQ_*) */
int  led_mode(led_logic_t *l, uint32_t now);
/* Measurement cycle complete: flash if the previous one was at least LED_MEAS_MIN_GAP_MS ago */
void led_cycle_done(led_logic_t *l, uint32_t now);
/* Highest-priority state (LED_ST_*) */
int  led_state(led_logic_t *l, uint32_t now);
/* D2 level: 1 = on */
int  led_level(led_logic_t *l, uint32_t now);
const char *led_state_name(int st);

/* Service command LEDTEST: keeps only D2 (PD1) on for the given time, LED_BP (PE3)
 * keeps normal indication. Parses the line after upper-casing:
 *   "LEDTEST", "LEDTEST MEAS" = LED_TEST_DEFAULT_S; "LEDTEST MEAS n" = n s, 1..LED_TEST_MAX_S.
 * Returns 0 and the duration in ms, -1 on error (output unchanged). */
#define LED_TEST_DEFAULT_S   5U
#define LED_TEST_MAX_S       600U
int  led_test_parse(const char *line, uint32_t *ms);

/* Pin level (1 = high) for on/off, taking LED polarity into account */
static inline int led_pin_level(int on, int active_high)
{
  return active_high ? (on != 0) : (on == 0);
}

#endif /* LED_LOGIC_H */
