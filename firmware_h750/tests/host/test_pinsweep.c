/*
 * Unit tests of PINSWEEP (pinsweep.c): step schedule and table contents; the table has no
 * pins used by the rev 0.8 schematic or by module peripherals (USB, SWD, QSPI, ADC, 1-Wire,
 * DHT22, USART1, crystals).
 */
#include "minitest.h"
#include "pinsweep.h"

typedef struct {
  char    port;
  uint8_t pin;
} pin_t;

static const pin_t busy[] = {
  { 'A', 0 }, { 'A', 1 }, { 'A', 2 }, { 'A', 3 }, { 'A', 4 }, { 'A', 5 },   /* ADC */
  { 'A', 9 }, { 'A', 10 },                                                  /* USART1 */
  { 'A', 11 }, { 'A', 12 },                                                 /* USB */
  { 'A', 13 }, { 'A', 14 },                                                 /* SWD */
  { 'B', 10 }, { 'B', 11 },                                                 /* 1-Wire */
  { 'D', 5 },                                                               /* DHT22 */
  { 'B', 2 }, { 'B', 6 }, { 'D', 11 }, { 'D', 12 }, { 'D', 13 }, { 'E', 2 }, /* QSPI */
  { 'E', 3 },                                                               /* LED_BP */
  { 'H', 0 }, { 'H', 1 }, { 'C', 14 }, { 'C', 15 },                         /* crystals */
};

MT_TEST(schedule)
{
  MT_ASSERT_EQ_INT(9, (int)pinsweep_count);
  MT_ASSERT_EQ_INT(0, pinsweep_index(0));
  MT_ASSERT_EQ_INT(0, pinsweep_index(PINSWEEP_STEP_MS - 1U));
  MT_ASSERT_EQ_INT(1, pinsweep_index(PINSWEEP_STEP_MS));
  MT_ASSERT_EQ_INT((int)pinsweep_count - 1, pinsweep_index(pinsweep_count * PINSWEEP_STEP_MS - 1U));
  MT_ASSERT_EQ_INT(-1, pinsweep_index(pinsweep_count * PINSWEEP_STEP_MS));
  MT_ASSERT_EQ_INT(-1, pinsweep_index(0xFFFFFFFFUL));
}

MT_TEST(table_has_pd1_and_no_busy_pins)
{
  int pd1 = 0;
  for (unsigned i = 0; i < pinsweep_count; i++) {
    const pinsweep_pin_t *p = &pinsweep_pins[i];
    MT_ASSERT(p->pin < 16U);
    MT_ASSERT(p->header >= 13U && p->header <= 22U);
    if (p->port == 'D' && p->pin == 1U) {
      pd1 = 1;
      MT_ASSERT_EQ_INT(18, p->header);
    }
    for (unsigned k = 0; k < sizeof(busy) / sizeof(busy[0]); k++) {
      MT_ASSERT(!(p->port == busy[k].port && p->pin == busy[k].pin));
    }
    for (unsigned j = i + 1U; j < pinsweep_count; j++) {
      MT_ASSERT(!(p->port == pinsweep_pins[j].port && p->pin == pinsweep_pins[j].pin));
      MT_ASSERT(p->header < pinsweep_pins[j].header);
    }
  }
  MT_ASSERT(pd1);
}

int main(void)
{
  MT_RUN(schedule);
  MT_RUN(table_has_pd1_and_no_busy_pins);
  return MT_REPORT();
}
