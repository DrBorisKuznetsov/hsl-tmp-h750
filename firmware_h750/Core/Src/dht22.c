/*
 * Драйвер датчика влажности и температуры DHT22 (AM2302) на PD5 (см. dht22.h).
 * Линия данных подтянута к +5V (R25 = 4,7 кОм), вывод PD5 (FT_h, 5 В-толерантный)
 * используется строго в режиме open-drain (GPIO_MODE_OUTPUT_OD); входной тракт вывода
 * работает и в режиме выхода, поэтому EXTI5 (порт D) видит спады, формируемые датчиком.
 */
#include "main.h"
#include "dht22.h"
#include "sensor_math.h"
#include <string.h>

#define DHT_PORT  GPIOD
#define DHT_PIN   GPIO_PIN_5
#define MAX_FALLS 48

static volatile uint32_t falls[MAX_FALLS];
static volatile int      nfalls;

enum { S_IDLE = 0, S_START, S_CAPTURE };
static int      state;
static uint32_t c_start;              /* такты DWT начала старт-импульса */
static uint32_t t_release;            /* мс отпускания линии */
static uint32_t t_last_start;         /* мс последнего старт-импульса */
static int      ever_started;
static uint32_t req_seq, done_seq;
static dht22_reading_t last = { .status = DHT_ERR_NONE };
static dht22_stats_t   stats;

static inline void dht_low(void)
{
  DHT_PORT->BSRR = (uint32_t)DHT_PIN << 16;
}

static inline void dht_high(void)
{
  DHT_PORT->BSRR = DHT_PIN;
}

int dht22_line_level(void)
{
  return (DHT_PORT->IDR & DHT_PIN) ? 1 : 0;
}

void EXTI9_5_IRQHandler(void)
{
  uint32_t now = DWT->CYCCNT;
  if (EXTI_D1->PR1 & EXTI_PR1_PR5) {
    EXTI_D1->PR1 = EXTI_PR1_PR5;
    int n = nfalls;
    if (n < MAX_FALLS) {
      falls[n] = now;
      nfalls = n + 1;
    }
  }
}

void dht22_init(void)
{
  GPIO_InitTypeDef g = {0};

  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_SYSCFG_CLK_ENABLE();
  dht_high();

  g.Pin = DHT_PIN;
  g.Mode = GPIO_MODE_OUTPUT_OD;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_MEDIUM;
  HAL_GPIO_Init(DHT_PORT, &g);

  /* EXTI5 <- PD5, спад; маска снимается только на время приёма кадра */
  SYSCFG->EXTICR[1] = (SYSCFG->EXTICR[1] & ~SYSCFG_EXTICR2_EXTI5) |
                      (3UL << SYSCFG_EXTICR2_EXTI5_Pos);
  EXTI->RTSR1 &= ~EXTI_RTSR1_TR5;
  EXTI->FTSR1 |= EXTI_FTSR1_TR5;
  EXTI_D1->IMR1 &= ~EXTI_IMR1_IM5;
  EXTI_D1->PR1 = EXTI_PR1_PR5;
  HAL_NVIC_SetPriority(EXTI9_5_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  *(volatile uint32_t *)0xE0001FB0UL = 0xC5ACCE55UL;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

const char *dht22_err_str(int status)
{
  switch (status) {
    case DHT_OK:           return "ok";
    case DHT_ERR_LINE_LOW: return "line_low";
    case DHT_ERR_NO_RESP:  return "no_resp";
    case DHT_ERR_TIMEOUT:  return "timeout";
    case DHT_ERR_CRC:      return "crc";
    case DHT_ERR_FRAME:    return "frame";
    case DHT_ERR_NONE:     return "none";
    default:               return "unknown";
  }
}

static void finish(int status, const uint8_t raw[5])
{
  last.status = status;
  if (raw) {
    memcpy(last.raw, raw, 5);
  } else {
    memset(last.raw, 0, 5);
  }
  if (status == DHT_OK) {
    (void)sm_dht22_decode(last.raw, &last.rh, &last.temp_c);
    stats.ok++;
  }
  switch (status) {
    case DHT_ERR_LINE_LOW: stats.line_low++; break;
    case DHT_ERR_NO_RESP:  stats.no_resp++;  break;
    case DHT_ERR_TIMEOUT:  stats.timeout++;  break;
    case DHT_ERR_CRC:      stats.crc++;      break;
    case DHT_ERR_FRAME:    stats.frame++;    break;
    default: break;
  }
  last.t_ms = HAL_GetTick();
  last.seq = ++done_seq;
  state = S_IDLE;
}

void dht22_poll(void)
{
  uint32_t now = HAL_GetTick();
  switch (state) {
    case S_IDLE:
      if (req_seq == done_seq) {
        return;
      }
      if (ever_started && (now - t_last_start) < DHT22_MIN_INTERVAL_MS) {
        return;
      }
      stats.reads++;
      ever_started = 1;
      t_last_start = now;
      dht_high();
      if (dht22_line_level() == 0) {
        finish(DHT_ERR_LINE_LOW, NULL);
        return;
      }
      dht_low();                     /* старт-импульс >= 1 мс */
      c_start = DWT->CYCCNT;
      state = S_START;
      return;

    case S_START:
      if ((uint32_t)(DWT->CYCCNT - c_start) < (SystemCoreClock / 1000000U) * DHT22_START_US) {
        return;
      }
      nfalls = 0;
      EXTI_D1->PR1 = EXTI_PR1_PR5;
      EXTI_D1->IMR1 |= EXTI_IMR1_IM5;
      dht_high();                    /* отпустить линию: дальше ведёт датчик */
      t_release = now;
      state = S_CAPTURE;
      return;

    case S_CAPTURE: {
      if (nfalls < SM_DHT_FALLS && (now - t_release) < DHT22_FRAME_MS) {
        return;
      }
      EXTI_D1->IMR1 &= ~EXTI_IMR1_IM5;
      uint32_t t[MAX_FALLS];
      int n = nfalls;
      for (int i = 0; i < n; i++) {
        t[i] = falls[i];
      }
      stats.last_falls = (uint32_t)n;
      uint8_t raw[5];
      int rc = sm_dht22_from_falls(t, n, SystemCoreClock / 1000000U, raw);
      static const int map[] = { DHT_OK, DHT_ERR_NO_RESP, DHT_ERR_TIMEOUT, DHT_ERR_FRAME,
                                 DHT_ERR_CRC };
      finish(map[rc], raw);
      return;
    }
    default:
      state = S_IDLE;
      return;
  }
}

int dht22_fresh(void)
{
  return last.status == DHT_OK && done_seq > 0U &&
         (HAL_GetTick() - last.t_ms) < DHT22_MIN_INTERVAL_MS;
}

uint32_t dht22_request(void)
{
  if (req_seq == done_seq) {
    req_seq = done_seq + 1U;
  }
  return req_seq;
}

const dht22_reading_t *dht22_last(void)
{
  return &last;
}

const dht22_stats_t *dht22_stats(void)
{
  return &stats;
}
