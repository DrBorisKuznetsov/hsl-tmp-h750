/*
 * Instrument behind the SCPI parser (stage 4, reduced set): executes scpi_table[] commands on
 * the measurement engine, DS18B20 and DHT22. Legacy commands (NTC?, TEMP?, ...) stay in main.c;
 * a line that looks like SCPI (scpi_is_scpi) comes here. Each interface has its own error queue.
 *
 * Values: 101..105 NTC temperature (°C), 106 REF ratio (0..1), 201..208 DS18B20 (°C),
 * 301 DHT22 temperature (°C), 302 humidity (%). No data, channel off or error:
 * 9.91E+37. :MEAS? waits for a new ADC cycle (and DS18B20/DHT22 if listed); :FETC? returns
 * the last cycle at once.
 */
#ifndef SCPI_DEV_H
#define SCPI_DEV_H

#include <stddef.h>
#include <stdint.h>
#include "ds_sched.h"
#include "cal_store.h"

typedef struct {
  void (*write)(int ch, const char *buf, size_t len);   /* reply to interface ch */
  ds_sched_t *ds;
  int  (*ow_scan)(void);                                /* 1-Wire search, number of devices */
  void (*dfu)(void);                                    /* jump to the ST bootloader */
  void (*reboot)(void);                                 /* restart after the reply is sent */
  void (*idn)(char *buf, size_t size);                  /* *IDN? string without CR LF */
  void (*diag)(char *buf, size_t size);                 /* :DIAG? string without CR LF */
  const cal_flash_t *cal;                               /* calibration storage; NULL = none */
  void (*led_set)(int mode);                            /* :SYST:LED, *RST (LED_MODE_*) */
  int  (*led_get)(void);                                /* mode with IDENT expiry applied */
  void (*cycle_done)(void);                             /* cycle by :MEAS?/:INIT/CONT complete */
} scpi_env_t;

#define SCPI_DEV_NCH        2       /* interfaces: 0 = USB, 1 = USART1 */
#define SCPI_DEV_MEAS_MS    8000U   /* :MEAS? wait limit */
#define SCPI_NAN_STR        "9.91E+37"

enum { LED_MODE_AUTO = 0, LED_MODE_OFF, LED_MODE_IDENT };

void scpi_dev_init(const scpi_env_t *env);
/* SCPI line from interface ch (terminator already removed) */
void scpi_dev_line(int ch, const char *line);
/* From the main loop: completes :MEAS?, continuous acquisition (:INIT:CONT ON) */
void scpi_dev_poll(uint32_t now_ms);
/* A deferred query is pending on interface ch */
int  scpi_dev_busy(int ch);
/* New line (any) on interface ch: the deferred query is cancelled with error -410 */
void scpi_dev_interrupt(int ch);
int  scpi_dev_led_mode(void);
/* Storage state and boot load code (CAL_OK, CAL_EMPTY, CAL_ERR_IO; -1 = no flash) */
const cal_state_t *scpi_dev_cal_state(void);
int  scpi_dev_cal_boot(void);
/* Service CALCORRUPT: corrupt copy 0 (A) / 1 (B) in flash; 0 = success */
int  scpi_dev_cal_corrupt(int slot);

#endif /* SCPI_DEV_H */
