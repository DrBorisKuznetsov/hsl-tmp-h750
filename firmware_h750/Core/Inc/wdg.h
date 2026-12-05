/*
 * Независимый сторожевой таймер IWDG1 (LSI 32 кГц) и причина последнего сброса (RCC_RSR).
 * Опционные байты не меняются: IWDG запускается программно (IWDG1_SW = 1 по умолчанию)
 * и останавливается любым сбросом, в том числе переходом в загрузчик DFU.
 */
#ifndef WDG_H
#define WDG_H

#include <stdint.h>

/* Вызвать в начале main: запомнить RCC_RSR и сбросить флаги */
void        reset_cause_capture(void);
uint32_t    reset_cause_raw(void);
/* IWDG, WWDG, LPWR, POR, SW, PIN или UNKNOWN */
const char *reset_cause_str(void);
int         reset_cause_is_watchdog(void);

/* Запуск IWDG1 с периодом timeout_ms (до 4000 мс); при отладке по SWD таймер замораживается */
void wdg_start(uint32_t timeout_ms);
void wdg_kick(void);

#endif /* WDG_H */
