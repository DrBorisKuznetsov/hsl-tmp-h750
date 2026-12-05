/*
 * Внешняя flash W25Q64 модуля WeAct (QUADSPI банк 1): PB2 CLK (AF9), PB6 NCS (AF10),
 * PD11 IO0 (AF9), PD12 IO1 (AF9); IO2 (PE2) и IO3 (PD13) — выходы GPIO в 1 (WP#, HOLD#
 * неактивны), обмен в однопроводном режиме 1-1-1. Регистры QUADSPI напрямую, без HAL.
 * Ядро QUADSPI — HCLK3 120 МГц / 4 = 30 МГц.
 *
 * Стирание сектора блокирует до 400 мс (сторожевой таймер обновляется в ожидании); вызывается
 * только по :CAL:STOR / :CAL:DEF.
 */
#ifndef QSPI_FLASH_H
#define QSPI_FLASH_H

#include <stddef.h>
#include <stdint.h>
#include "cal_store.h"

#define QF_SIZE          (8UL * 1024UL * 1024UL)
#define QF_PAGE          256U
#define QF_SECTOR        4096U
#define QF_CAL_BASE      (QF_SIZE - 2U * QF_SECTOR)   /* два последних сектора: копии A и B */
#define QF_JEDEC_W25Q64  0xEF4017UL

/* 0 — нет ответа; иначе JEDEC ID (производитель << 16 | тип << 8 | ёмкость) */
uint32_t qf_init(void);
uint32_t qf_jedec(void);
int      qf_read(uint32_t addr, uint8_t *buf, size_t len);
int      qf_erase_sector(uint32_t addr);
int      qf_program(uint32_t addr, const uint8_t *buf, size_t len);

extern const cal_flash_t qf_cal_flash;

#endif /* QSPI_FLASH_H */
