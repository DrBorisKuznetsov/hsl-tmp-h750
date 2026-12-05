/*
 * Independent watchdog IWDG1 (LSI 32 kHz) and the cause of the last reset (RCC_RSR).
 * Option bytes are not changed: IWDG is started by software (IWDG1_SW = 1 by default)
 * and is stopped by any reset, including a jump to the DFU bootloader.
 */
#ifndef WDG_H
#define WDG_H

#include <stdint.h>

/* Call at the start of main: save RCC_RSR and clear the flags */
void        reset_cause_capture(void);
uint32_t    reset_cause_raw(void);
/* IWDG, WWDG, LPWR, POR, SW, PIN or UNKNOWN */
const char *reset_cause_str(void);
int         reset_cause_is_watchdog(void);

/* Start IWDG1 with period timeout_ms (up to 4000 ms); frozen while debugging over SWD */
void wdg_start(uint32_t timeout_ms);
void wdg_kick(void);

#endif /* WDG_H */
