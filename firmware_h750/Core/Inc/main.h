/*
 * HSL-TMP multichannel thermometer for the MLCC test bench
 * WeAct MiniSTM32H7xx (STM32H750VBT6), schematic rev 0.6
 */
#ifndef MAIN_H
#define MAIN_H

#include "stm32h7xx_hal.h"

#define FW_NAME     "HSL-TMP-H750"
#define FW_VERSION  "0.11"

/* Version description from git (git describe), set by CMake; "nogit" for the Keil build */
#ifndef FW_GIT
#define FW_GIT      "nogit"
#endif
#define FW_VERSION_FULL  FW_VERSION "+" FW_GIT

/* LED polarity: 1 = on when the pin is high (active-high), 0 = on when low.
 * This is the only place where it is set; if the board differs, change it here only. */

/* WeAct module LED: PE3 (per WeAct example 01-GPIO). The pin is NC on the instrument board; the module
 * schematic is not stored in the project: confirm polarity with a visual test. */
#define LED_BP_PORT     GPIOE
#define LED_BP_PIN      GPIO_PIN_3
#define LED_BP_ACTIVE_HIGH    1

/* D2 MEAS, rev 0.8 (hardware/kicad_rev0.8_H750): PD1 (P1-18) -> R35 1 kΩ -> D2 anode (LED_MEAS_A),
 * D2 cathode (pin 1) to GND: active-high. LEDs re-soldered per schematic on 2026-12-03. */
/* 2026-12-04: on the board the D2 wire turned out to be on pin P1-17 (PD2, outer row), not P1-18
 * (PD1): with PD1 = 1 this pin reads 0. Until the wire is moved or the wiring map is fixed, D2 is driven by PD2;
 * PD2 has no other use in the firmware (microSD is not used). */
#define LED_MEAS_PORT   GPIOD
#define LED_MEAS_PIN_NUM  2U
#define LED_MEAS_PIN    ((uint16_t)(1U << LED_MEAS_PIN_NUM))
#define LED_MEAS_ACTIVE_HIGH  1
/* D2 brightness: 1 kHz software PWM on CYCCNT in the main loop, duty in % (100 = no PWM).
 * PD2 has no timer channel output. */
#define LED_MEAS_DUTY_PCT     20U
#define LED_MEAS_PWM_HZ       1000U

void Error_Handler(void);

#endif /* MAIN_H */
