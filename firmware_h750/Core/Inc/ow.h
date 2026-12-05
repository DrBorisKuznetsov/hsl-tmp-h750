/*
 * 1-Wire driver (open-drain, external 4.7 kΩ pull-up to +3V3), several buses:
 * bus 0 = PB10 (DS18B20 sensors), bus 1 = PB11 (spare, disabled by default).
 * Time slots by DWT CYCCNT; interrupts are disabled only for the duration of a slot (up to 70 µs).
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
int  ow_reset(int bus);                       /* 1 = presence, 0 = none, -1 = line held low */
/* Search devices on the bus (Search ROM); -1 = line held low. Found devices are appended to devs. */
int  ow_scan(int bus, ow_dev_t *devs, int max_devs);

/* Bus operations for ds_sched.c */
extern const ds_bus_ops_t ow_ds_ops;

#endif /* OW_H */
