/*
 * IWDG1 и причина сброса (см. wdg.h).
 */
#include "main.h"
#include "wdg.h"

static uint32_t rsr;

void reset_cause_capture(void)
{
  rsr = RCC->RSR;
  RCC->RSR |= RCC_RSR_RMVF;
}

uint32_t reset_cause_raw(void)
{
  return rsr;
}

int reset_cause_is_watchdog(void)
{
  return (rsr & (RCC_RSR_IWDG1RSTF | RCC_RSR_WWDG1RSTF)) != 0U;
}

const char *reset_cause_str(void)
{
  /* При любом внутреннем сбросе выставляется и PINRSTF, поэтому он проверяется последним */
  if (rsr & RCC_RSR_IWDG1RSTF) return "IWDG";
  if (rsr & RCC_RSR_WWDG1RSTF) return "WWDG";
  if (rsr & RCC_RSR_LPWRRSTF)  return "LPWR";
  if (rsr & (RCC_RSR_PORRSTF | RCC_RSR_BORRSTF)) return "POR";
  if (rsr & RCC_RSR_SFTRSTF)   return "SW";
  if (rsr & RCC_RSR_PINRSTF)   return "PIN";
  return "UNKNOWN";
}

void wdg_start(uint32_t timeout_ms)
{
  /* Остановка счёта при остановке ядра отладчиком */
  DBGMCU->APB4FZ1 |= DBGMCU_APB4FZ1_DBG_IWDG1;

  /* LSI 32 кГц / 32 = 1 кГц: 1 отсчёт = 1 мс, перезагрузка не больше 4095 */
  uint32_t reload = timeout_ms;
  if (reload < 1U) reload = 1U;
  if (reload > 4096U) reload = 4096U;

  IWDG1->KR = 0xCCCCU;            /* запуск (включает LSI) */
  IWDG1->KR = 0x5555U;            /* доступ к PR, RLR */
  IWDG1->PR = 3U;                 /* /32 */
  IWDG1->RLR = reload - 1U;
  uint32_t t0 = HAL_GetTick();
  while (IWDG1->SR != 0U) {
    if ((HAL_GetTick() - t0) > 100U) {
      break;
    }
  }
  IWDG1->KR = 0xAAAAU;
}

void wdg_kick(void)
{
  IWDG1->KR = 0xAAAAU;
}
