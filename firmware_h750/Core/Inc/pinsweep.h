/*
 * Сервисная команда PINSWEEP: поиск, к какому выводу модуля припаян провод D2 (MEAS).
 * По очереди на PINSWEEP_STEP_MS выставляет 1 на одном из выводов P1 рядом с P1-18 (PD1),
 * остальные выводы списка в это время — выход 0; после последнего шага все выводы
 * возвращаются в исходный режим. Модуль хранит только таблицу и расписание (без HAL),
 * работа с регистрами — в main.c. Проверяется на ПК: tests/host/test_pinsweep.c.
 *
 * В таблицу входят только выводы, не подключённые по схеме ред. 0.8 ни к чему, кроме PD1.
 * Пропущен P1-14 (PD5, DHT22). PC10..PC12 и PD2 на модуле WeAct идут к гнезду microSD
 * (SDMMC1, прошивка его не использует) — карту на время проверки лучше вынуть.
 */
#ifndef PINSWEEP_H
#define PINSWEEP_H

#include <stdint.h>

#define PINSWEEP_STEP_MS 5000U

typedef struct {
  char    port;       /* 'C', 'D' */
  uint8_t pin;        /* 0..15 */
  uint8_t header;     /* номер вывода на гребёнке P1 */
} pinsweep_pin_t;

extern const pinsweep_pin_t pinsweep_pins[];
extern const unsigned pinsweep_count;

/* Номер шага (0..pinsweep_count-1) через elapsed мс после запуска; -1 — проверка окончена */
int pinsweep_index(uint32_t elapsed);

#endif /* PINSWEEP_H */
