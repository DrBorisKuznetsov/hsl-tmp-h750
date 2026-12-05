/*
 * Измерение каналов делителей встроенным АЦП (ADC1) и опорного напряжения VREFINT (ADC3).
 *
 * Каналы по ред. 0.6–0.8: T1 PA0 INP16, T2 PA1 INP17, T3 PA2 INP14, T4 PA3 INP15,
 * T5 PA4 INP18, REF PA5 INP19. Делители питаются от VREF_A = VREF+ модуля (через R9
 * связан с VDDA), поэтому код АЦП / 65536 = отношение напряжения узла к VREF+.
 *
 * ADC1 (каналы делителей): 16 бит, запуск от TIM6, DMA, время выборки и передискретизацию
 * задаёт adc_engine.c. ADC3 (VREFINT, датчик температуры кристалла): программный запуск,
 * выборка 810,5 такта (101 мкс при 8 МГц; по техническому описанию нужно не меньше
 * 4,3 мкс для VREFINT и 9 мкс для датчика температуры).
 * Калибровка смещения и линейности (ADC_CALIB_OFFSET_LINEARITY, однофазный вход) при запуске;
 * повторная — adc_engine.c между циклами опроса.
 * Тактирование АЦП: ядро per_ck = HSI 64 МГц, предделитель 4 (16 МГц), на ред. V внутри
 * АЦП ещё деление на 2: fADC = 8 МГц; BOOST выставляет HAL по частоте (01: до 12,5 МГц).
 *
 * Заводские константы (системная память, 16 бит при VREF+ = 3,3 В, stm32h7xx_ll_adc.h):
 * VREFINT_CAL 0x1FF1E860; TS_CAL1 0x1FF1E820 (30 °C); TS_CAL2 0x1FF1E840 (110 °C на ред. Y,
 * 130 °C на ред. V — по REV_ID из DBGMCU->IDCODE, как TEMPSENSOR_CAL2_TEMP в LL).
 */
#include "main.h"
#include "meas.h"
#include "sensor_math.h"
#include "stm32h7xx_ll_adc.h"

static ADC_HandleTypeDef hadc1;
static ADC_HandleTypeDef hadc3;
static int meas_ready;

const meas_channel_t meas_channels[MEAS_NCH] = {
  { "T1",  "PA0", 16, ADC_CHANNEL_16 },
  { "T2",  "PA1", 17, ADC_CHANNEL_17 },
  { "T3",  "PA2", 14, ADC_CHANNEL_14 },
  { "T4",  "PA3", 15, ADC_CHANNEL_15 },
  { "T5",  "PA4", 18, ADC_CHANNEL_18 },
  { "REF", "PA5", 19, ADC_CHANNEL_19 },
};

void HAL_ADC_MspInit(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1) {
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_ADC12_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    g.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5;
    g.Mode = GPIO_MODE_ANALOG;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &g);
  } else if (hadc->Instance == ADC3) {
    __HAL_RCC_ADC3_CLK_ENABLE();
  }
}

/* timer_dma: 1 — запуск от TIM6 TRGO, данные через DMA (кольцевые запросы) — ADC1 для
 * измерительного движка; 0 — программный запуск и опрос — ADC3 (VREFINT) */
static int adc_init_one(ADC_HandleTypeDef *h, ADC_TypeDef *inst, int timer_dma)
{
  h->Instance = inst;
  h->Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV4;
  h->Init.Resolution = ADC_RESOLUTION_16B;
  h->Init.ScanConvMode = ADC_SCAN_DISABLE;
  h->Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  h->Init.LowPowerAutoWait = DISABLE;
  h->Init.ContinuousConvMode = DISABLE;
  h->Init.NbrOfConversion = 1;
  h->Init.DiscontinuousConvMode = DISABLE;
  if (timer_dma) {
    h->Init.ExternalTrigConv = ADC_EXTERNALTRIG_T6_TRGO;
    h->Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
    h->Init.ConversionDataManagement = ADC_CONVERSIONDATA_DMA_CIRCULAR;
  } else {
    h->Init.ExternalTrigConv = ADC_SOFTWARE_START;
    h->Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    h->Init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
  }
  h->Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
  h->Init.LeftBitShift = ADC_LEFTBITSHIFT_NONE;
  h->Init.OversamplingMode = DISABLE;
  if (HAL_ADC_Init(h) != HAL_OK) {
    return 0;
  }
  if (HAL_ADCEx_Calibration_Start(h, ADC_CALIB_OFFSET_LINEARITY, ADC_SINGLE_ENDED) != HAL_OK) {
    return 0;
  }
  return 1;
}

int meas_init(void)
{
  __HAL_RCC_CLKP_CONFIG(RCC_CLKPSOURCE_HSI);
  __HAL_RCC_ADC_CONFIG(RCC_ADCCLKSOURCE_CLKP);
  if (!adc_init_one(&hadc1, ADC1, 1)) {
    return 0;
  }
  if (!adc_init_one(&hadc3, ADC3, 0)) {
    return 0;
  }
  /* Внутренние каналы ADC3 включаются только при выключенном АЦП (так делает и HAL):
   * VREFINT и датчик температуры — сразу оба, затем время установления датчика */
  LL_ADC_SetCommonPathInternalCh(ADC3_COMMON,
                                 LL_ADC_PATH_INTERNAL_VREFINT | LL_ADC_PATH_INTERNAL_TEMPSENSOR);
  HAL_Delay(1);
  meas_ready = 1;
  return 1;
}

static int channel_config(ADC_HandleTypeDef *h, uint32_t channel)
{
  ADC_ChannelConfTypeDef c = {0};
  c.Channel = channel;
  c.Rank = ADC_REGULAR_RANK_1;
  c.SamplingTime = ADC_SAMPLETIME_810CYCLES_5;
  c.SingleDiff = ADC_SINGLE_ENDED;
  c.OffsetNumber = ADC_OFFSET_NONE;
  c.Offset = 0;
  c.OffsetSignedSaturation = DISABLE;
  return HAL_ADC_ConfigChannel(h, &c) == HAL_OK;
}

void *meas_adc1(void)
{
  return meas_ready ? &hadc1 : NULL;
}

int meas_adc1_select(int idx, uint32_t sampling_time)
{
  if (!meas_ready || idx < 0 || idx >= MEAS_NCH) {
    return 0;
  }
  ADC_ChannelConfTypeDef c = {0};
  c.Channel = meas_channels[idx].adc_channel;
  c.Rank = ADC_REGULAR_RANK_1;
  c.SamplingTime = sampling_time;
  c.SingleDiff = ADC_SINGLE_ENDED;
  c.OffsetNumber = ADC_OFFSET_NONE;
  c.Offset = 0;
  c.OffsetSignedSaturation = DISABLE;
  return HAL_ADC_ConfigChannel(&hadc1, &c) == HAL_OK;
}

void *meas_adc3(void)
{
  return meas_ready ? &hadc3 : NULL;
}

uint32_t meas_adc_kernel_hz(void)
{
  return HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_ADC);
}

uint32_t meas_adc_presc(void)
{
  return 4U;     /* ADC_CLOCK_ASYNC_DIV4 */
}

uint32_t meas_adc_hz(void)
{
  uint32_t f = meas_adc_kernel_hz() / meas_adc_presc();
  return (HAL_GetREVID() > REV_ID_Y) ? f / 2U : f;   /* ред. V: внутреннее деление на 2 */
}

/* ADC3: настройка канала и отбрасывание первых отсчётов после переключения */
static int sample_setup(ADC_HandleTypeDef *h, uint32_t channel)
{
  if (!channel_config(h, channel)) {
    return 0;
  }
  for (int i = 0; i < 4; i++) {
    HAL_ADC_Start(h);
    if (HAL_ADC_PollForConversion(h, 10) != HAL_OK) {
      return 0;
    }
    (void)HAL_ADC_GetValue(h);
  }
  return 1;
}

static int job_begin(meas_job_t *j, ADC_HandleTypeDef *h, uint32_t channel, uint32_t n)
{
  j->h = h;
  j->n = n;
  j->i = 0;
  j->sum = 0.0;
  j->sum2 = 0.0;
  j->mn = 0xFFFFFFFFU;
  j->mx = 0;
  j->state = 0;
  if (!meas_ready || n == 0U || !sample_setup(h, channel)) {
    j->state = -1;
    return 0;
  }
  return 1;
}

int meas_begin_vrefint(meas_job_t *j, uint32_t n)
{
  return job_begin(j, &hadc3, ADC_CHANNEL_VREFINT, n);
}

int meas_begin_tsense(meas_job_t *j, uint32_t n)
{
  return job_begin(j, &hadc3, ADC_CHANNEL_TEMPSENSOR, n);
}

int meas_step(meas_job_t *j, uint32_t max_samples, meas_result_t *r)
{
  if (j->state != 0) {
    return j->state;
  }
  ADC_HandleTypeDef *h = (ADC_HandleTypeDef *)j->h;
  for (uint32_t k = 0; k < max_samples && j->i < j->n; k++) {
    HAL_ADC_Start(h);
    if (HAL_ADC_PollForConversion(h, 10) != HAL_OK) {
      j->state = -1;
      return -1;
    }
    uint32_t v = HAL_ADC_GetValue(h);
    j->sum += v;
    j->sum2 += (double)v * v;
    if (v < j->mn) j->mn = v;
    if (v > j->mx) j->mx = v;
    j->i++;
  }
  if (j->i < j->n) {
    return 0;
  }
  sm_stats(j->sum, j->sum2, j->n, &r->mean, &r->sd);
  r->min = j->mn;
  r->max = j->mx;
  r->n = j->n;
  j->state = 1;
  return 1;
}

double meas_vdda_from(const meas_result_t *r)
{
  return sm_vdda(VREFINT_CAL_VREF, meas_vrefint_cal(), r->mean);
}

static uint16_t sysmem16(uint32_t addr)
{
  /* Выровненное 32-битное чтение области системных констант STM32H7 */
  return (uint16_t)((*(const volatile uint32_t *)addr) & 0xFFFFU);
}

uint16_t meas_ts_cal1(void)
{
  return sysmem16((uint32_t)TEMPSENSOR_CAL1_ADDR);
}

uint16_t meas_ts_cal2(void)
{
  return sysmem16((uint32_t)TEMPSENSOR_CAL2_ADDR);
}

int meas_ts_cal1_temp(void)
{
  return (int)TEMPSENSOR_CAL1_TEMP;
}

int meas_ts_cal2_temp(void)
{
  return (int)TEMPSENSOR_CAL2_TEMP;
}

double meas_mcu_temp_from(const meas_result_t *ts, double vdda)
{
  return sm_mcu_temp(ts->mean, vdda, TEMPSENSOR_CAL_VREFANALOG / 1000.0, meas_ts_cal1(),
                     meas_ts_cal2(), (double)meas_ts_cal1_temp(), (double)meas_ts_cal2_temp());
}

uint16_t meas_vrefint_cal(void)
{
  /* Выровненное 32-битное чтение области системных констант STM32H7 */
  return (uint16_t)((*(const volatile uint32_t *)VREFINT_CAL_ADDR) & 0xFFFFU);
}
