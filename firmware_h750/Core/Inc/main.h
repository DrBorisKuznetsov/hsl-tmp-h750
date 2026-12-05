/*
 * HSL-TMP — многоканальный термометр стенда MLCC
 * WeAct MiniSTM32H7xx (STM32H750VBT6), ред. схемы 0.6
 */
#ifndef MAIN_H
#define MAIN_H

#include "stm32h7xx_hal.h"

#define FW_NAME     "HSL-TMP-H750"
#define FW_VERSION  "0.11"

/* Описание версии из git (git describe), задаётся CMake; для сборки Keil — "nogit" */
#ifndef FW_GIT
#define FW_GIT      "nogit"
#endif
#define FW_VERSION_FULL  FW_VERSION "+" FW_GIT

/* Полярность светодиодов: 1 — горит при высоком уровне на выводе (active-high), 0 — при низком.
 * Единственное место, где она задаётся; при несовпадении на плате менять только здесь. */

/* Светодиод модуля WeAct: PE3 (по примерам WeAct 01-GPIO). На плате прибора вывод NC, схема
 * модуля в проекте не хранится: полярность подтвердить визуальным тестом. */
#define LED_BP_PORT     GPIOE
#define LED_BP_PIN      GPIO_PIN_3
#define LED_BP_ACTIVE_HIGH    1

/* D2 MEAS, ред. 0.8 (hardware/kicad_rev0.8_H750): PD1 (P1-18) -> R35 1 кОм -> анод D2 (LED_MEAS_A),
 * катод D2 (вывод 1) на GND — active-high. Светодиоды перепаяны пользователем 03.12 по схеме. */
/* 04.12.2026: на плате провод D2 оказался на штыре P1-17 (PD2, внешний ряд), а не на P1-18
 * (PD1): при PD1 = 1 на этом штыре 0. До перепайки или правки карты монтажа D2 ведёт PD2;
 * PD2 в прошивке больше ничем не занят (microSD не используется). */
#define LED_MEAS_PORT   GPIOD
#define LED_MEAS_PIN_NUM  2U
#define LED_MEAS_PIN    ((uint16_t)(1U << LED_MEAS_PIN_NUM))
#define LED_MEAS_ACTIVE_HIGH  1

void Error_Handler(void);

#endif /* MAIN_H */
