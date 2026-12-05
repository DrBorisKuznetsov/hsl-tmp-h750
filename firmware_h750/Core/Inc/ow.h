/*
 * Драйвер 1-Wire (open-drain, внешняя подтяжка 4,7 кОм к +3V3), несколько шин:
 * шина 0 — PB10 (датчики DS18B20), шина 1 — PB11 (резерв, по умолчанию выключена).
 * Временные слоты по DWT CYCCNT; прерывания запрещаются только на время слота (до 70 мкс).
 */
#ifndef OW_H
#define OW_H

#include <stdint.h>
#include "ds_sched.h"

#define OW_NBUS     DS_MAX_BUS
#define OW_MAX_DEV  DS_MAX_SENSORS

typedef struct {
  uint8_t rom[8];
  uint8_t bus;
} ow_dev_t;

void ow_init(void);
int  ow_bus_enabled(int bus);
const char *ow_bus_pin(int bus);
int  ow_line_level(int bus);
int  ow_reset(int bus);                       /* 1 — отклик, 0 — нет, -1 — линия в 0 */
/* Поиск устройств на шине (Search ROM); -1 — линия в 0. Найденные дописываются в devs. */
int  ow_scan(int bus, ow_dev_t *devs, int max_devs);

/* Операции шины для ds_sched.c */
extern const ds_bus_ops_t ow_ds_ops;

#endif /* OW_H */
