/*
 * External W25Q64 flash on the WeAct module (QUADSPI bank 1): PB2 CLK (AF9), PB6 NCS (AF10),
 * PD11 IO0 (AF9), PD12 IO1 (AF9); IO2 (PE2) and IO3 (PD13) are GPIO outputs at 1 (WP#, HOLD#
 * inactive), single-line 1-1-1 mode. QUADSPI registers directly, no HAL.
 * QUADSPI kernel clock: HCLK3 120 MHz / 4 = 30 MHz.
 *
 * Sector erase blocks for up to 400 ms (the watchdog is refreshed while waiting); called
 * only by :CAL:STOR / :CAL:DEF.
 */
#ifndef QSPI_FLASH_H
#define QSPI_FLASH_H

#include <stddef.h>
#include <stdint.h>
#include "cal_store.h"

#define QF_SIZE          (8UL * 1024UL * 1024UL)
#define QF_PAGE          256U
#define QF_SECTOR        4096U
#define QF_CAL_BASE      (QF_SIZE - 2U * QF_SECTOR)   /* last two sectors: copies A and B */
#define QF_JEDEC_W25Q64  0xEF4017UL

/* 0 = no answer; otherwise JEDEC ID (manufacturer << 16 | type << 8 | capacity) */
uint32_t qf_init(void);
uint32_t qf_jedec(void);
int      qf_read(uint32_t addr, uint8_t *buf, size_t len);
int      qf_erase_sector(uint32_t addr);
int      qf_program(uint32_t addr, const uint8_t *buf, size_t len);

extern const cal_flash_t qf_cal_flash;

#endif /* QSPI_FLASH_H */
