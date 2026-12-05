/*
 * Драйвер 1-Wire (см. ow.h): шины на выводах open-drain с внешней подтяжкой 4,7 кОм к +3V3.
 * Микросекундные задержки реализованы на счётчике тактов DWT->CYCCNT.
 */
#include "main.h"
#include "ow.h"
#include "sensor_math.h"
#include <string.h>

typedef struct {
  GPIO_TypeDef *port;
  uint16_t      pin;
  uint8_t       enabled;
  const char   *name;
} ow_bus_hw_t;

/* PB11 — резерв: вывод не настраивается, пока шина не включена здесь */
static const ow_bus_hw_t buses[OW_NBUS] = {
  { GPIOB, GPIO_PIN_10, 1U, "PB10" },
  { GPIOB, GPIO_PIN_11, 0U, "PB11" },
};

static inline void ow_low(const ow_bus_hw_t *b)
{
  b->port->BSRR = (uint32_t)b->pin << 16;
}

static inline void ow_high(const ow_bus_hw_t *b)
{
  b->port->BSRR = b->pin;
}

static inline int level(const ow_bus_hw_t *b)
{
  return (b->port->IDR & b->pin) ? 1 : 0;
}

int ow_bus_enabled(int bus)
{
  return bus >= 0 && bus < OW_NBUS && buses[bus].enabled;
}

const char *ow_bus_pin(int bus)
{
  return (bus >= 0 && bus < OW_NBUS) ? buses[bus].name : "?";
}

int ow_line_level(int bus)
{
  return ow_bus_enabled(bus) ? level(&buses[bus]) : 0;
}

static void delay_us(uint32_t us)
{
  uint32_t t0 = DWT->CYCCNT;
  uint32_t ticks = (SystemCoreClock / 1000000U) * us;
  while ((uint32_t)(DWT->CYCCNT - t0) < ticks) {}
}

void ow_init(void)
{
  __HAL_RCC_GPIOB_CLK_ENABLE();
  for (int i = 0; i < OW_NBUS; i++) {
    const ow_bus_hw_t *b = &buses[i];
    if (!b->enabled) {
      continue;
    }
    GPIO_InitTypeDef g = {0};
    ow_high(b);
    g.Pin = b->pin;
    g.Mode = GPIO_MODE_OUTPUT_OD;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_MEDIUM;
    HAL_GPIO_Init(b->port, &g);
  }

  /* Разрешаем счётчик циклов DWT (на Cortex-M7 требуется разблокировка LAR) */
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  *(volatile uint32_t *)0xE0001FB0UL = 0xC5ACCE55UL;
  DWT->CYCCNT = 0U;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

int ow_reset(int bus)
{
  if (!ow_bus_enabled(bus)) {
    return 0;
  }
  const ow_bus_hw_t *b = &buses[bus];
  ow_high(b);
  delay_us(2);
  if (level(b) == 0) {
    return -1;  /* линия удерживается в 0 (КЗ или нет подтяжки) */
  }
  ow_low(b);
  delay_us(480);

  __disable_irq();
  ow_high(b);
  delay_us(70);
  int pres = !level(b);
  __enable_irq();

  delay_us(410);
  return pres;
}

static void write_bit(const ow_bus_hw_t *b, int v)
{
  if (v) {
    __disable_irq();
    ow_low(b);
    delay_us(6);
    ow_high(b);
    __enable_irq();
    delay_us(64);
  } else {
    __disable_irq();
    ow_low(b);
    delay_us(60);
    ow_high(b);
    __enable_irq();
    delay_us(10);
  }
}

static int read_bit(const ow_bus_hw_t *b)
{
  __disable_irq();
  ow_low(b);
  delay_us(6);
  ow_high(b);
  delay_us(9);
  int v = level(b);
  __enable_irq();
  delay_us(55);
  return v;
}

static void write_byte(const ow_bus_hw_t *b, uint8_t byte)
{
  for (int i = 0; i < 8; i++) {
    write_bit(b, byte & 1U);
    byte >>= 1;
  }
}

static uint8_t read_byte(const ow_bus_hw_t *b)
{
  uint8_t v = 0;
  for (int i = 0; i < 8; i++) {
    if (read_bit(b)) {
      v |= (uint8_t)(1U << i);
    }
  }
  return v;
}

/* Поиск устройств на шине по алгоритму Maxim AN187 (Search ROM 0xF0) */
int ow_scan(int bus, ow_dev_t *devs, int max_devs)
{
  uint8_t rom[8] = {0};
  int count = 0;
  int last_discrepancy = 0;
  int last_device_flag = 0;
  if (!ow_bus_enabled(bus)) {
    return 0;
  }
  const ow_bus_hw_t *b = &buses[bus];

  while (!last_device_flag && count < max_devs) {
    int rst = ow_reset(bus);
    if (rst < 0) {
      return -1;
    }
    if (rst == 0) {
      break;
    }

    write_byte(b, 0xF0U);

    int id_bit_number = 1;
    int last_zero = 0;
    int rom_byte_number = 0;
    uint8_t rom_byte_mask = 1U;
    int search_ok = 1;

    while (rom_byte_number < 8) {
      int id_bit = read_bit(b);
      int cmp_id_bit = read_bit(b);

      if (id_bit && cmp_id_bit) {
        search_ok = 0;
        break;
      }

      int search_dir;
      if (id_bit != cmp_id_bit) {
        search_dir = id_bit;
      } else {
        if (id_bit_number < last_discrepancy) {
          search_dir = (rom[rom_byte_number] & rom_byte_mask) ? 1 : 0;
        } else {
          search_dir = (id_bit_number == last_discrepancy) ? 1 : 0;
        }
        if (search_dir == 0) {
          last_zero = id_bit_number;
        }
      }

      if (search_dir) {
        rom[rom_byte_number] |= rom_byte_mask;
      } else {
        rom[rom_byte_number] &= (uint8_t)~rom_byte_mask;
      }

      write_bit(b, search_dir);

      id_bit_number++;
      rom_byte_mask <<= 1;
      if (rom_byte_mask == 0U) {
        rom_byte_number++;
        rom_byte_mask = 1U;
      }
    }

    if (!search_ok) {
      break;
    }

    last_discrepancy = last_zero;
    if (last_discrepancy == 0) {
      last_device_flag = 1;
    }

    if (rom[0] != 0U && sm_crc8_maxim(rom, 8) == 0U) {
      memcpy(devs[count].rom, rom, 8);
      devs[count].bus = (uint8_t)bus;
      count++;
    }
  }

  return count;
}

/* ---------- операции для ds_sched.c ---------- */

static int ops_reset(void *ctx, int bus)
{
  (void)ctx;
  return ow_reset(bus);
}

static void ops_write(void *ctx, int bus, uint8_t v)
{
  (void)ctx;
  if (ow_bus_enabled(bus)) {
    write_byte(&buses[bus], v);
  }
}

static uint8_t ops_read_byte(void *ctx, int bus)
{
  (void)ctx;
  return ow_bus_enabled(bus) ? read_byte(&buses[bus]) : 0xFFU;
}

static int ops_read_bit(void *ctx, int bus)
{
  (void)ctx;
  return ow_bus_enabled(bus) ? read_bit(&buses[bus]) : 0;
}

const ds_bus_ops_t ow_ds_ops = { ops_reset, ops_write, ops_read_byte, ops_read_bit, NULL };
