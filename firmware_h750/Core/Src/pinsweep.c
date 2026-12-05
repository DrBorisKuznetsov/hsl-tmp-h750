/*
 * Таблица и расписание PINSWEEP (см. pinsweep.h).
 * Порядок — по номеру вывода P1; гнёзда платы ред. 0.8: чётные выводы — колонка R,
 * нечётные — колонка S, ряд = 7 + (n - 1) / 2.
 */
#include "pinsweep.h"

const pinsweep_pin_t pinsweep_pins[] = {
  { 'D', 6, 13 },     /* S13 */
  { 'D', 4, 15 },     /* S14 */
  { 'D', 3, 16 },     /* R14 */
  { 'D', 2, 17 },     /* S15, microSD CMD */
  { 'D', 1, 18 },     /* R15, штатно LED_MEAS_PD1 */
  { 'D', 0, 19 },     /* S16 */
  { 'C', 12, 20 },    /* R16, microSD CK */
  { 'C', 11, 21 },    /* S17, microSD D3 */
  { 'C', 10, 22 },    /* R17, microSD D2 */
};

const unsigned pinsweep_count = sizeof(pinsweep_pins) / sizeof(pinsweep_pins[0]);

int pinsweep_index(uint32_t elapsed)
{
  uint32_t i = elapsed / PINSWEEP_STEP_MS;
  return (i < pinsweep_count) ? (int)i : -1;
}
