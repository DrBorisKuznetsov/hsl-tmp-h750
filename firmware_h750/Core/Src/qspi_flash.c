/*
 * W25Q64 через QUADSPI, косвенный режим, 1-1-1 (см. qspi_flash.h).
 */
#include "qspi_flash.h"
#include "stm32h7xx_hal.h"
#include "wdg.h"

#define CMD_WREN     0x06U
#define CMD_RDSR1    0x05U
#define CMD_READ     0x03U
#define CMD_PP       0x02U
#define CMD_SE       0x20U
#define CMD_JEDEC    0x9FU
#define CMD_RELEASE  0xABU     /* выход из глубокого сна */

#define SR_BUSY      0x01U
#define SR_WEL       0x02U

#define FMODE_WRITE  (0U << QUADSPI_CCR_FMODE_Pos)
#define FMODE_READ   (1U << QUADSPI_CCR_FMODE_Pos)
#define IMODE_1      (1U << QUADSPI_CCR_IMODE_Pos)
#define ADMODE_1     (1U << QUADSPI_CCR_ADMODE_Pos)
#define ADSIZE_24    (2U << QUADSPI_CCR_ADSIZE_Pos)
#define DMODE_1      (1U << QUADSPI_CCR_DMODE_Pos)

#define T_CMD_MS     10U
#define T_PP_MS      10U       /* программирование страницы: тип. 0,4 мс, макс. 3 мс */
#define T_SE_MS      500U      /* стирание сектора: тип. 45 мс, макс. 400 мс */

static uint32_t jedec;

static int wait_flag(uint32_t flag, uint32_t ms)
{
  uint32_t t0 = HAL_GetTick();
  while (!(QUADSPI->SR & flag)) {
    if ((HAL_GetTick() - t0) > ms) {
      return -1;
    }
  }
  return 0;
}

static int wait_idle(void)
{
  uint32_t t0 = HAL_GetTick();
  while (QUADSPI->SR & QUADSPI_SR_BUSY) {
    if ((HAL_GetTick() - t0) > T_CMD_MS) {
      QUADSPI->CR |= QUADSPI_CR_ABORT;
      while (QUADSPI->CR & QUADSPI_CR_ABORT) {}
      return -1;
    }
  }
  return 0;
}

static int done(void)
{
  int rc = wait_flag(QUADSPI_SR_TCF, T_CMD_MS);
  QUADSPI->FCR = QUADSPI_FCR_CTCF;
  return rc;
}

/* Команда без адреса и данных */
static int cmd(uint8_t ins)
{
  if (wait_idle() != 0) return -1;
  QUADSPI->CCR = FMODE_WRITE | IMODE_1 | ins;
  return done();
}

/* Чтение: команда, [адрес 24 бит], n байт */
static int cmd_read(uint8_t ins, int with_addr, uint32_t addr, uint8_t *buf, size_t n)
{
  if (n == 0U || wait_idle() != 0) return -1;
  QUADSPI->DLR = (uint32_t)(n - 1U);
  QUADSPI->CCR = FMODE_READ | DMODE_1 | IMODE_1 | (with_addr ? (ADMODE_1 | ADSIZE_24) : 0U) | ins;
  if (with_addr) {
    QUADSPI->AR = addr;
  }
  volatile uint8_t *dr = (volatile uint8_t *)&QUADSPI->DR;
  for (size_t i = 0; i < n; i++) {
    if (wait_flag(QUADSPI_SR_FTF | QUADSPI_SR_TCF, T_CMD_MS) != 0) {
      return -1;
    }
    buf[i] = *dr;
  }
  return done();
}

/* Запись: команда, адрес, n байт (n >= 1) */
static int cmd_write(uint8_t ins, uint32_t addr, const uint8_t *buf, size_t n)
{
  if (wait_idle() != 0) return -1;
  QUADSPI->DLR = (uint32_t)(n - 1U);
  QUADSPI->CCR = FMODE_WRITE | DMODE_1 | IMODE_1 | ADMODE_1 | ADSIZE_24 | ins;
  QUADSPI->AR = addr;
  volatile uint8_t *dr = (volatile uint8_t *)&QUADSPI->DR;
  for (size_t i = 0; i < n; i++) {
    if (wait_flag(QUADSPI_SR_FTF, T_CMD_MS) != 0) {
      return -1;
    }
    *dr = buf[i];
  }
  return done();
}

/* Команда с адресом без данных (стирание) */
static int cmd_addr(uint8_t ins, uint32_t addr)
{
  if (wait_idle() != 0) return -1;
  QUADSPI->CCR = FMODE_WRITE | IMODE_1 | ADMODE_1 | ADSIZE_24 | ins;
  QUADSPI->AR = addr;
  return done();
}

static int wait_ready(uint32_t ms)
{
  uint32_t t0 = HAL_GetTick();
  uint8_t sr;
  for (;;) {
    if (cmd_read(CMD_RDSR1, 0, 0, &sr, 1) != 0) return -1;
    if (!(sr & SR_BUSY)) return 0;
    if ((HAL_GetTick() - t0) > ms) return -1;
    wdg_kick();
  }
}

static int write_enable(void)
{
  uint8_t sr;
  if (cmd(CMD_WREN) != 0) return -1;
  if (cmd_read(CMD_RDSR1, 0, 0, &sr, 1) != 0) return -1;
  return (sr & SR_WEL) ? 0 : -1;
}

static void gpio_init(void)
{
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOE_CLK_ENABLE();
  GPIO_InitTypeDef g = { 0 };
  g.Mode = GPIO_MODE_AF_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  g.Pin = GPIO_PIN_2;
  g.Alternate = GPIO_AF9_QUADSPI;
  HAL_GPIO_Init(GPIOB, &g);                 /* CLK */
  g.Pin = GPIO_PIN_6;
  g.Alternate = GPIO_AF10_QUADSPI;
  g.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOB, &g);                 /* NCS */
  g.Pin = GPIO_PIN_11 | GPIO_PIN_12;
  g.Alternate = GPIO_AF9_QUADSPI;
  g.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOD, &g);                 /* IO0, IO1 */
  /* IO2 = WP#, IO3 = HOLD#: держать в 1 */
  HAL_GPIO_WritePin(GPIOE, GPIO_PIN_2, GPIO_PIN_SET);
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_13, GPIO_PIN_SET);
  g.Mode = GPIO_MODE_OUTPUT_PP;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  g.Pin = GPIO_PIN_2;
  HAL_GPIO_Init(GPIOE, &g);
  g.Pin = GPIO_PIN_13;
  HAL_GPIO_Init(GPIOD, &g);
}

uint32_t qf_init(void)
{
  gpio_init();
  __HAL_RCC_QSPI_CLK_ENABLE();
  __HAL_RCC_QSPI_FORCE_RESET();
  __HAL_RCC_QSPI_RELEASE_RESET();
  QUADSPI->CR = 0U;
  /* 8 МБ: FSIZE = 22 (2^(22+1)); CS в 1 не меньше 2 тактов между командами */
  QUADSPI->DCR = (22U << QUADSPI_DCR_FSIZE_Pos) | (1U << QUADSPI_DCR_CSHT_Pos);
  QUADSPI->CR = (3U << QUADSPI_CR_PRESCALER_Pos) | (0U << QUADSPI_CR_FTHRES_Pos) | QUADSPI_CR_EN;

  (void)cmd(CMD_RELEASE);
  HAL_Delay(1);
  uint8_t id[3];
  jedec = 0;
  if (cmd_read(CMD_JEDEC, 0, 0, id, 3) == 0) {
    uint32_t v = ((uint32_t)id[0] << 16) | ((uint32_t)id[1] << 8) | id[2];
    if (v != 0U && v != 0xFFFFFFU) {
      jedec = v;
    }
  }
  return jedec;
}

uint32_t qf_jedec(void)
{
  return jedec;
}

int qf_read(uint32_t addr, uint8_t *buf, size_t len)
{
  if (jedec == 0U || addr + len > QF_SIZE) return -1;
  while (len) {
    size_t n = len > 32768U ? 32768U : len;
    if (cmd_read(CMD_READ, 1, addr, buf, n) != 0) return -1;
    addr += (uint32_t)n;
    buf += n;
    len -= n;
  }
  return 0;
}

int qf_erase_sector(uint32_t addr)
{
  if (jedec == 0U || addr % QF_SECTOR || addr >= QF_SIZE) return -1;
  if (write_enable() != 0) return -1;
  if (cmd_addr(CMD_SE, addr) != 0) return -1;
  return wait_ready(T_SE_MS);
}

int qf_program(uint32_t addr, const uint8_t *buf, size_t len)
{
  if (jedec == 0U || addr + len > QF_SIZE) return -1;
  while (len) {
    size_t n = QF_PAGE - (addr % QF_PAGE);   /* не переходить границу страницы */
    if (n > len) n = len;
    if (write_enable() != 0) return -1;
    if (cmd_write(CMD_PP, addr, buf, n) != 0) return -1;
    if (wait_ready(T_PP_MS) != 0) return -1;
    addr += (uint32_t)n;
    buf += n;
    len -= n;
  }
  return 0;
}

/* ---------- адаптер для cal_store ---------- */

static int a_read(void *ctx, uint32_t addr, uint8_t *buf, size_t len)
{
  (void)ctx;
  return qf_read(addr, buf, len);
}

static int a_erase(void *ctx, uint32_t addr)
{
  (void)ctx;
  return qf_erase_sector(addr);
}

static int a_program(void *ctx, uint32_t addr, const uint8_t *buf, size_t len)
{
  (void)ctx;
  return qf_program(addr, buf, len);
}

const cal_flash_t qf_cal_flash = { a_read, a_erase, a_program, NULL, QF_CAL_BASE };
