/*
 * Service command PINSWEEP: finds which module pin the D2 (MEAS) wire is soldered to.
 * In turn, for PINSWEEP_STEP_MS each, drives 1 on one of the P1 pins near P1-18 (PD1);
 * the other pins of the list are outputs at 0 meanwhile; after the last step all pins
 * return to their original mode. The module only holds the table and schedule (no HAL);
 * register access is in main.c. Tested on the host: tests/host/test_pinsweep.c.
 *
 * The table contains only pins that the rev 0.8 schematic connects to nothing except PD1.
 * P1-14 (PD5, DHT22) is skipped. PC10..PC12 and PD2 go to the microSD socket on the WeAct module
 * (SDMMC1, unused by the firmware): better remove the card during the test.
 */
#ifndef PINSWEEP_H
#define PINSWEEP_H

#include <stdint.h>

#define PINSWEEP_STEP_MS 5000U

typedef struct {
  char    port;       /* 'C', 'D' */
  uint8_t pin;        /* 0..15 */
  uint8_t header;     /* pin number on header P1 */
} pinsweep_pin_t;

extern const pinsweep_pin_t pinsweep_pins[];
extern const unsigned pinsweep_count;

/* Step number (0..pinsweep_count-1) elapsed ms after start; -1 = test finished */
int pinsweep_index(uint32_t elapsed);

#endif /* PINSWEEP_H */
