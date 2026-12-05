/*
 * Measurement engine ADC1 + TIM6 + DMA1 Stream1 and the ADC3 internal channels
 * (see adc_engine.h).
 *
 * One channel window:
 *   1. ADC1 is stopped (ADSTART = 0), channel and sampling time are selected
 *      (HAL_ADC_ConfigChannel), oversampling via CFGR2 (OVSR = ratio - 1, shift 0,
 *      ROVSE; TROVS = 0: one trigger gives the whole burst).
 *   2. TIM6: PSC = 0, ARR = ticks_per_sample - 1, TRGO on update; counter stopped.
 *   3. DMA (32 bit): ENG_DISCARD results into disc_buf (phase 1), ADSTART, TIM6 start.
 *   4. End of phase 1 (DMA TC interrupt): stamp t0 = CYCCNT, DMA is immediately reprogrammed
 *      for `samples` results into win_buf (phase 2). ADC requests run continuously (DMNGT = 11),
 *      trigger period 130..156 µs, reprogramming takes about 1 µs.
 *   5. End of phase 2: t1 = CYCCNT, TIM6 stop, ADSTP. Window length = t1 - t0: between the end
 *      of trigger D and the end of trigger D + N there are exactly N timer periods.
 *   6. eng_poll() computes the mean, SD, per-mains-period means and physical values.
 * If interrupts were disabled, the DMA reprogramming is late: the window still consists of
 * N consecutive triggers, and the inaccurate timestamp is counted in `late`.
 *
 * Calibration between cycles (ADC1 and ADC3 disabled): ADCAL with offset and linearity
 * (16384 ADC clocks, about 2 ms at 8 MHz), waiting in main-loop steps.
 */
#include "main.h"
#include "adc_engine.h"
#include "sensor_math.h"
#include "stm32h7xx_ll_adc.h"
#include <math.h>
#include <string.h>

#define ENG_NCH        MEAS_NCH
#define INT_SAMPLES    256U        /* VREFINT and temperature sensor, ADC3 */
#define INT_STEP       16U
#define CAL_TIMEOUT_MS 200U

__attribute__((section(".dma_buffer"), aligned(32)))
static volatile uint32_t win_buf[ENG_MAX_SAMPLES];
__attribute__((section(".dma_buffer"), aligned(32)))
static volatile uint32_t disc_buf[ENG_DISCARD];

enum { PH_IDLE = 0, PH_DISCARD, PH_WINDOW, PH_DONE };
static volatile int      phase;
static volatile uint32_t t0, t1;
/* CPU cycles per TIM6 counter tick (0 = no correction). Stamps t0/t1 are referred to the moment
 * of the last TIM6 update (ADC trigger): interrupt entry latency (1-Wire critical sections
 * of up to 70 µs with interrupts disabled) does not distort the measured window length. */
static volatile uint32_t cyc_per_tick;
static volatile uint32_t win_n;          /* triggers in the current window */
static volatile int      win_ovr;

enum {
  ST_START_CH = 0, ST_WAIT_CH, ST_VREF_START, ST_VREF_RUN, ST_TS_START, ST_TS_RUN,
  ST_CAL_CHECK, ST_CAL_DISABLE, ST_CAL_RUN, ST_CAL_ENABLE
};
static int      state;
static int      cur_ch;                  /* 0..5 */
static int      cur_long;                /* current window is REF? (long) */
static uint32_t cur_nplc;
static uint32_t cur_ovs;
static uint32_t cycle_t0;
static uint32_t win_start_ms, win_limit_ms;
static uint32_t cal_t0;
static int      cal_forced;

static uint32_t nplc = ENG_NPLC_DEFAULT;
static uint32_t line_hz = ENG_LINE_DEFAULT;
static uint32_t ovs_ratio = ENG_OVS_DEFAULT;
static uint32_t spp = ENG_SAMPLES_PER_PLC;
static uint32_t tim_psc;                 /* TIM6 prescaler of the last plan */
static double   rtop[ENG_NCH];
static int      corr_on;
static double   corr_cs = SM_ADC_CS_DEFAULT;
static double   corr_qr = SM_ADC_QR_DEFAULT;
static double   beta[ENG_NCH], r25[ENG_NCH];
static uint32_t spikes[ENG_NCH];
static int      ready;

static eng_result_t res[ENG_NCH];        /* cache of the last completed cycle */
static eng_result_t res_work[ENG_NCH];   /* current cycle */
static uint32_t     seq;

static meas_job_t    vj;
static meas_result_t vref, vref_work, ts_work;
static double        vdda, vdda_work;
static double        tmcu = NAN;

static uint32_t     ref_long_req, ref_long_done;
static eng_result_t ref_long_res;

static eng_diag_t diag;

/* ---------- DMA ---------- */

static void dma_arm(volatile uint32_t *dst, uint32_t n)
{
  DMA_Stream_TypeDef *s = DMA1_Stream1;
  s->CR &= ~DMA_SxCR_EN;
  while (s->CR & DMA_SxCR_EN) {}
  DMA1->LIFCR = DMA_LIFCR_CTCIF1 | DMA_LIFCR_CHTIF1 | DMA_LIFCR_CTEIF1 |
                DMA_LIFCR_CDMEIF1 | DMA_LIFCR_CFEIF1;
  s->M0AR = (uint32_t)dst;
  s->NDTR = n;
  s->CR |= DMA_SxCR_EN;
}

static void adc_stop(void)
{
  if (ADC1->CR & ADC_CR_ADSTART) {
    ADC1->CR |= ADC_CR_ADSTP;
    while (ADC1->CR & ADC_CR_ADSTART) {}
  }
}

void DMA1_Stream1_IRQHandler(void)
{
  uint32_t now = DWT->CYCCNT;
  now -= TIM6->CNT * cyc_per_tick;
  if (DMA1->LISR & DMA_LISR_TCIF1) {
    DMA1->LIFCR = DMA_LIFCR_CTCIF1;
    if (phase == PH_DISCARD) {
      t0 = now;
      ADC1->ISR = ADC_ISR_OVR;
      dma_arm(win_buf, win_n);
      phase = PH_WINDOW;
    } else if (phase == PH_WINDOW) {
      t1 = now;
      TIM6->CR1 = 0U;
      win_ovr = (ADC1->ISR & ADC_ISR_OVR) != 0U;
      ADC1->CR |= ADC_CR_ADSTP;
      phase = PH_DONE;
    }
  }
  if (DMA1->LISR & (DMA_LISR_TEIF1 | DMA_LISR_DMEIF1 | DMA_LISR_FEIF1)) {
    DMA1->LIFCR = DMA_LIFCR_CTEIF1 | DMA_LIFCR_CDMEIF1 | DMA_LIFCR_CFEIF1;
  }
}

/* ---------- window and oversampling plan ---------- */

static uint32_t timer_clock(void)
{
  /* TIM6 is on APB1: with an APB1 divider > 1 the timer clock is twice PCLK1 */
  uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
  return (RCC->D2CFGR & RCC_D2CFGR_D2PPRE1) ? 2U * pclk1 : pclk1;
}

static void plan(uint32_t n_plc, uint32_t hz, sm_window_t *w, int *exact)
{
  uint32_t th = timer_clock();
  /* Minimum period: a burst without oversampling at the longest sampling time */
  sm_ovs_t o1;
  uint32_t min_ticks = 0;
  if (sm_ovs_plan(meas_adc_hz(), 1U, 1.0, SM_SMP_N - 1, &o1)) {
    min_ticks = (uint32_t)(o1.burst_s / ENG_BURST_BUDGET * th) + 1U;
  }
  /* TIM6 prescaler 1..8: for SPP < 128 the trigger period exceeds 16 bits */
  *exact = 0;
  for (uint32_t d = 1U; d <= 8U && !*exact; d++) {
    if (th % d == 0U &&
        sm_window_plan(th / d, hz, n_plc, spp, (min_ticks + d - 1U) / d, w)) {
      *exact = 1;
      tim_psc = d - 1U;
    }
  }
  if (!*exact) {
    tim_psc = 0U;
  }
  if (!*exact) {
    /* No exact plan (e.g. HSI 64 MHz at 60 Hz): nearest period */
    uint32_t tps = (uint32_t)((double)th / hz / spp + 0.5);
    if (tps < min_ticks) tps = min_ticks;
    if (tps > 65536U) tps = 65536U;
    w->ticks_per_sample = tps;
    w->samples = n_plc * spp;
    w->window_ticks = (uint64_t)tps * w->samples;
    w->window_s = (double)w->window_ticks / th;
  }
}

/* The burst must fit into the shortest trigger period (60 Hz), so the plan does not depend on LINE */
static int ovs_plan_for(uint32_t ratio, sm_ovs_t *o)
{
  double period60 = 1.0 / 60.0 / ENG_SAMPLES_PER_PLC;
  return sm_ovs_plan(meas_adc_hz(), ratio, ENG_BURST_BUDGET * period60, SM_SMP_N - 1, o);
}

static const uint32_t smp_hal[SM_SMP_N] = {
  ADC_SAMPLETIME_1CYCLE_5, ADC_SAMPLETIME_2CYCLES_5, ADC_SAMPLETIME_8CYCLES_5,
  ADC_SAMPLETIME_16CYCLES_5, ADC_SAMPLETIME_32CYCLES_5, ADC_SAMPLETIME_64CYCLES_5,
  ADC_SAMPLETIME_387CYCLES_5, ADC_SAMPLETIME_810CYCLES_5,
};

static int window_start(int ch, uint32_t n_plc)
{
  sm_window_t w;
  sm_ovs_t o;
  int exact;
  plan(n_plc, line_hz, &w, &exact);
  if (w.samples > ENG_MAX_SAMPLES || !ovs_plan_for(ovs_ratio, &o)) {
    return 0;
  }
  adc_stop();
  if (!meas_adc1_select(ch, smp_hal[o.smp])) {
    return 0;
  }
  uint32_t cfgr2 = ADC1->CFGR2 & ~(ADC_CFGR2_OVSR | ADC_CFGR2_OVSS | ADC_CFGR2_ROVSE |
                                   ADC_CFGR2_TROVS | ADC_CFGR2_ROVSM | ADC_CFGR2_JOVSE);
  if (o.ratio > 1U) {
    cfgr2 |= ((o.ratio - 1U) << ADC_CFGR2_OVSR_Pos) | ADC_CFGR2_ROVSE;
  }
  ADC1->CFGR2 = cfgr2;
  cur_ovs = o.ratio;

  TIM6->CR1 = 0U;
  TIM6->PSC = tim_psc;
  {
    uint32_t th = timer_clock();
    cyc_per_tick = (th != 0U && SystemCoreClock % th == 0U) ? (SystemCoreClock / th) * (tim_psc + 1U)
                                                            : 0U;
  }
  TIM6->ARR = w.ticks_per_sample - 1U;
  TIM6->CNT = 0U;
  TIM6->EGR = TIM_EGR_UG;             /* load PSC immediately */
  TIM6->CR2 = TIM_CR2_MMS_1;          /* TRGO = update */
  TIM6->SR = 0U;

  win_n = w.samples;
  win_ovr = 0;
  phase = PH_DISCARD;
  dma_arm(disc_buf, ENG_DISCARD);
  ADC1->ISR = ADC_ISR_OVR | ADC_ISR_EOC | ADC_ISR_EOS;
  ADC1->CR |= ADC_CR_ADSTART;         /* waits for TRGO */
  TIM6->CR1 = TIM_CR1_CEN;
  win_start_ms = HAL_GetTick();
  win_limit_ms = (uint32_t)(w.window_s * 2000.0) + 50U;

  if (!cur_long) {
    diag.timer_hz = timer_clock();
    diag.ticks_per_sample = w.ticks_per_sample;
    diag.samples = w.samples;
    diag.nplc = n_plc;
    diag.line_hz = line_hz;
    diag.exact = exact;
    diag.win_nom_us = w.window_s * 1e6;
    diag.ovs = o.ratio;
    diag.smp = o.smp;
    diag.burst_us = o.burst_s * 1e6;
  }
  return 1;
}

static void window_finish(eng_result_t *r, int ch, uint32_t n_plc)
{
  uint32_t n = win_n;
  uint32_t ovs = cur_ovs;
  double sum = 0.0, sum2 = 0.0;
  double mn = 1e30, mx = -1e30;
  double sub[ENG_MAX_SUB];
  uint32_t nsub = n / spp;
  if (nsub > ENG_MAX_SUB) {
    nsub = ENG_MAX_SUB;
  }
  for (uint32_t b = 0; b < nsub; b++) {
    double bs = 0.0;
    for (uint32_t i = b * spp; i < (b + 1U) * spp; i++) {
      double v = sm_ovs_code(win_buf[i], ovs);
      bs += v;
      sum2 += v * v;
      if (v < mn) mn = v;
      if (v > mx) mx = v;
    }
    sub[b] = bs / spp;
    sum += bs;
  }
  sm_stats(sum, sum2, n, &r->raw.mean, &r->raw.sd);
  r->raw.min = (uint32_t)(mn + 0.5);
  r->raw.max = (uint32_t)(mx + 0.5);
  r->raw.n = n;

  /* Per-mains-period means: SD and outlier rejection (at most 16 periods) */
  double sm, ssd;
  sm_mean_sd(sub, (int)nsub, &sm, &ssd);
  r->sub_sd = ssd;
  r->sub_n = nsub;
  r->sub_rej = 0;
  if (nsub >= 3U && nsub <= 16U) {
    double kept;
    int rej = sm_hampel(sub, (int)nsub, SM_HAMPEL_K, SM_HAMPEL_FLOOR, NULL, &kept);
    if (rej > 0) {
      r->sub_rej = (uint32_t)rej;
      r->raw.mean = kept;
      spikes[ch]++;
    }
  }
  r->spikes = spikes[ch];
  r->ovs = ovs;

  r->q = sm_adc_ratio(r->raw.mean);
  r->dq = 0.0;
  if (corr_on) {
    /* conversions per second within the channel window: triggers per period · mains frequency · OVS */
    double f = (double)spp * (double)line_hz * (double)ovs;
    double qc = sm_adc_corr_q(r->q, f, corr_cs, corr_qr, rtop[ch], SM_ADC_RSER);
    r->dq = qc - r->q;
    r->q = qc;
  }
  r->r_ohm = sm_ntc_resistance(r->q, rtop[ch]);
  r->dev_ppm = sm_ppm_from_half(r->q);
  r->status = sm_channel_status(r->q, ch == MEAS_REF);
  r->t_c = (ch != MEAS_REF && r->status == SM_ST_OK)
               ? sm_ntc_beta_temp(r->r_ohm, r25[ch], beta[ch]) : NAN;
  r->nplc = n_plc;
  r->valid = 1;

  /* Window length by DWT */
  uint32_t cpm = SystemCoreClock / 1000000U;
  double us = (double)(uint32_t)(t1 - t0) / (double)cpm;
  sm_window_t w;
  int exact;
  plan(n_plc, line_hz, &w, &exact);
  double nom = w.window_s * 1e6;
  diag.windows++;
  if (win_ovr) {
    diag.ovr++;
  }
  if (fabs(us - nom) > nom * 0.005) {
    diag.late++;
  } else if (!cur_long) {
    diag.win_last_us = us;
    if (diag.win_min_us == 0.0 || us < diag.win_min_us) diag.win_min_us = us;
    if (us > diag.win_max_us) diag.win_max_us = us;
  }
}

/* ---------- calibration ---------- */

static void cal_read_factors(void)
{
  diag.ofs1 = LL_ADC_GetCalibrationOffsetFactor(ADC1, LL_ADC_SINGLE_ENDED);
  diag.ofs3 = LL_ADC_GetCalibrationOffsetFactor(ADC3, LL_ADC_SINGLE_ENDED);
  if (LL_ADC_IsEnabled(ADC1) && !LL_ADC_REG_IsConversionOngoing(ADC1)) {
    (void)HAL_ADCEx_LinearCalibration_GetValue((ADC_HandleTypeDef *)meas_adc1(), diag.lin1);
  }
}

static int cal_due(void)
{
  if (cal_forced) {
    return 1;
  }
  if ((HAL_GetTick() - diag.cal_ms) >= ENG_RECAL_MS) {
    return 1;
  }
  return !isnan(tmcu) && !isnan(diag.cal_temp) && fabs(tmcu - diag.cal_temp) > ENG_RECAL_DT;
}

static void adc_disable(ADC_TypeDef *a)
{
  if (LL_ADC_IsEnabled(a) && !LL_ADC_IsDisableOngoing(a)) {
    LL_ADC_Disable(a);
  }
}

static void adc_enable(ADC_TypeDef *a)
{
  LL_ADC_ClearFlag_ADRDY(a);
  LL_ADC_Enable(a);
}

/* ---------- interface ---------- */

int eng_init(void)
{
  for (int i = 0; i < ENG_NCH; i++) {
    rtop[i] = ENG_RTOP_DEFAULT;
    beta[i] = ENG_BETA_DEFAULT;
    r25[i] = ENG_R25_DEFAULT;
  }
  if (meas_adc1() == NULL) {
    return 0;
  }
  /* DWT cycle counter for measuring the window length */
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  *(volatile uint32_t *)0xE0001FB0UL = 0xC5ACCE55UL;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  __HAL_RCC_TIM6_CLK_ENABLE();
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* ADC1 must be enabled (ADEN) before ADSTART */
  ADC_HandleTypeDef *h = (ADC_HandleTypeDef *)meas_adc1();
  if (!(h->Instance->CR & ADC_CR_ADEN)) {
    if (HAL_ADC_Start(h) != HAL_OK) {    /* enables the ADC; no conversions without TRGO */
      return 0;
    }
    adc_stop();
  }

  DMA_Stream_TypeDef *s = DMA1_Stream1;
  s->CR = 0U;
  while (s->CR & DMA_SxCR_EN) {}
  DMAMUX1_Channel1->CCR = DMA_REQUEST_ADC1;
  s->PAR = (uint32_t)&ADC1->DR;
  s->FCR = 0U;
  /* 32 bit: oversampling sum up to 26 bits */
  s->CR = DMA_SxCR_MINC | DMA_SxCR_PSIZE_1 | DMA_SxCR_MSIZE_1 | DMA_SxCR_TCIE |
          DMA_SxCR_PL_1 | DMA_SxCR_PL_0;
  HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream1_IRQn);

  diag.kernel_hz = meas_adc_kernel_hz();
  diag.presc = meas_adc_presc();
  diag.adc_hz = meas_adc_hz();
  diag.boost = (ADC1->CR & ADC_CR_BOOST) >> ADC_CR_BOOST_Pos;
  diag.cal_ms = HAL_GetTick();          /* calibration at start is done by meas_init() */
  diag.cal_temp = NAN;
  diag.tmcu = NAN;
  cal_read_factors();

  state = ST_START_CH;
  cur_ch = 0;
  cycle_t0 = HAL_GetTick();
  ready = 1;
  return 1;
}

static void cycle_done(void)
{
  seq++;
  for (int i = 0; i < ENG_NCH; i++) {
    res_work[i].seq = seq;
    res[i] = res_work[i];
  }
  vref = vref_work;
  vdda = vdda_work;
  uint32_t now = HAL_GetTick();
  diag.cycle_ms = now - cycle_t0;
  diag.cycles++;
  cycle_t0 = now;
}

void eng_poll(void)
{
  if (!ready) {
    return;
  }
  switch (state) {
    case ST_START_CH:
      /* out-of-turn REF? at a window boundary */
      cur_long = (ref_long_req != ref_long_done);
      if (cur_long) {
        cur_nplc = ENG_REF_LONG_NPLC;
        if (!window_start(MEAS_REF, cur_nplc)) {
          ref_long_res.valid = 0;
          ref_long_done = ref_long_req;
          cur_long = 0;
          return;
        }
      } else {
        cur_nplc = nplc;
        if (!window_start(cur_ch, cur_nplc)) {
          res_work[cur_ch].valid = 0;
          cur_ch++;
          state = (cur_ch >= ENG_NCH) ? ST_VREF_START : ST_START_CH;
          return;
        }
      }
      state = ST_WAIT_CH;
      return;

    case ST_WAIT_CH:
      if (phase != PH_DONE) {
        /* Protection against lost triggers: a window cannot last twice the plan */
        if ((HAL_GetTick() - win_start_ms) > win_limit_ms) {
          __disable_irq();
          TIM6->CR1 = 0U;
          DMA1_Stream1->CR &= ~DMA_SxCR_EN;
          phase = PH_IDLE;
          __enable_irq();
          adc_stop();
          diag.timeouts++;
          if (cur_long) {
            ref_long_res.valid = 0;
            ref_long_res.seq = ref_long_req;
            ref_long_done = ref_long_req;
            cur_long = 0;
          } else {
            res_work[cur_ch].valid = 0;
            cur_ch++;
            state = (cur_ch >= ENG_NCH) ? ST_VREF_START : ST_START_CH;
            return;
          }
          state = ST_START_CH;
        }
        return;
      }
      phase = PH_IDLE;
      adc_stop();
      if (cur_long) {
        window_finish(&ref_long_res, MEAS_REF, cur_nplc);
        ref_long_res.seq = ref_long_req;
        ref_long_done = ref_long_req;
        cur_long = 0;
        state = ST_START_CH;            /* the same scan channel is not measured yet */
        return;
      }
      window_finish(&res_work[cur_ch], cur_ch, cur_nplc);
      cur_ch++;
      state = (cur_ch >= ENG_NCH) ? ST_VREF_START : ST_START_CH;
      return;

    case ST_VREF_START:
      meas_begin_vrefint(&vj, INT_SAMPLES);
      state = ST_VREF_RUN;
      return;

    case ST_VREF_RUN: {
      int rc = meas_step(&vj, INT_STEP, &vref_work);
      if (rc == 0) {
        return;
      }
      vdda_work = (rc > 0) ? meas_vdda_from(&vref_work) : 0.0;
      if (rc < 0) {
        memset(&vref_work, 0, sizeof(vref_work));
      }
      state = ST_TS_START;
      return;
    }

    case ST_TS_START:
      meas_begin_tsense(&vj, INT_SAMPLES);
      state = ST_TS_RUN;
      return;

    case ST_TS_RUN: {
      int rc = meas_step(&vj, INT_STEP, &ts_work);
      if (rc == 0) {
        return;
      }
      if (rc > 0 && vdda_work > 0.0) {
        tmcu = meas_mcu_temp_from(&ts_work, vdda_work);
        diag.ts_code = ts_work.mean;
      }
      diag.vrefint_code = vref_work.mean;
      diag.vdda = vdda_work;
      diag.tmcu = tmcu;
      if (isnan(diag.cal_temp)) {
        diag.cal_temp = tmcu;           /* calibration at start */
      }
      cycle_done();
      state = ST_CAL_CHECK;
      return;
    }

    case ST_CAL_CHECK:
      cur_ch = 0;
      state = cal_due() ? ST_CAL_DISABLE : ST_START_CH;
      return;

    case ST_CAL_DISABLE:
      /* ADC1 is stopped after the window, ADC3 after a single conversion */
      adc_stop();
      adc_disable(ADC1);
      adc_disable(ADC3);
      if (LL_ADC_IsEnabled(ADC1) || LL_ADC_IsEnabled(ADC3)) {
        return;                         /* ADDIS takes a few µs */
      }
      LL_ADC_StartCalibration(ADC1, LL_ADC_CALIB_OFFSET_LINEARITY, LL_ADC_SINGLE_ENDED);
      LL_ADC_StartCalibration(ADC3, LL_ADC_CALIB_OFFSET_LINEARITY, LL_ADC_SINGLE_ENDED);
      cal_t0 = HAL_GetTick();
      state = ST_CAL_RUN;
      return;

    case ST_CAL_RUN:
      if (LL_ADC_IsCalibrationOnGoing(ADC1) || LL_ADC_IsCalibrationOnGoing(ADC3)) {
        if ((HAL_GetTick() - cal_t0) <= CAL_TIMEOUT_MS) {
          return;
        }
        diag.cal_err++;
      }
      adc_enable(ADC1);
      adc_enable(ADC3);
      cal_t0 = HAL_GetTick();
      state = ST_CAL_ENABLE;
      return;

    case ST_CAL_ENABLE:
      if (!LL_ADC_IsActiveFlag_ADRDY(ADC1) || !LL_ADC_IsActiveFlag_ADRDY(ADC3)) {
        if ((HAL_GetTick() - cal_t0) <= CAL_TIMEOUT_MS) {
          return;
        }
        diag.cal_err++;
      }
      LL_ADC_ClearFlag_ADRDY(ADC1);
      LL_ADC_ClearFlag_ADRDY(ADC3);
      cal_read_factors();
      diag.cal_count++;
      diag.cal_ms = HAL_GetTick();
      diag.cal_temp = tmcu;
      cal_forced = 0;
      cycle_t0 = HAL_GetTick();
      state = ST_START_CH;
      return;

    default:
      state = ST_START_CH;
      return;
  }
}

int eng_set_nplc(uint32_t n)
{
  if (n != 1U && n != 2U && n != 5U && n != 10U) {
    return 0;
  }
  nplc = n;
  eng_diag_reset();
  return 1;
}

uint32_t eng_nplc(void)
{
  return nplc;
}

int eng_set_line(uint32_t hz)
{
  if (hz != 50U && hz != 60U) {
    return 0;
  }
  line_hz = hz;
  eng_diag_reset();
  return 1;
}

uint32_t eng_line(void)
{
  return line_hz;
}

int eng_set_ovs(uint32_t ratio)
{
  sm_ovs_t o;
  if (!ovs_plan_for(ratio, &o)) {
    return 0;
  }
  ovs_ratio = ratio;
  eng_diag_reset();
  return 1;
}

uint32_t eng_ovs(void)
{
  return ovs_ratio;
}

int eng_set_spp(uint32_t n)
{
  if (n != 16U && n != 32U && n != 64U && n != 128U) {
    return 0;
  }
  spp = n;
  eng_diag_reset();
  return 1;
}

uint32_t eng_spp(void)
{
  return spp;
}

void eng_request_cal(void)
{
  cal_forced = 1;
}

void eng_set_corr(int on)
{
  corr_on = (on != 0);
}

int eng_corr(void)
{
  return corr_on;
}

int eng_set_adc_cs(double farad)
{
  if (!(farad >= 0.0 && farad <= 20e-12)) {
    return 0;
  }
  corr_cs = farad;
  return 1;
}

double eng_adc_cs(void)
{
  return corr_cs;
}

int eng_set_adc_qr(double qr)
{
  if (!(qr >= 0.0 && qr <= 1.0)) {
    return 0;
  }
  corr_qr = qr;
  return 1;
}

double eng_adc_qr(void)
{
  return corr_qr;
}

int eng_set_rtop(int ch, double ohm)
{
  if (ch < 0 || ch >= ENG_NCH || !(ohm >= 1000.0 && ohm <= 1000000.0)) {
    return 0;
  }
  rtop[ch] = ohm;
  return 1;
}

double eng_rtop(int ch)
{
  return (ch >= 0 && ch < ENG_NCH) ? rtop[ch] : 0.0;
}

int eng_set_beta(int ch, double b, double r25_ohm)
{
  if (ch < 0 || ch >= ENG_NCH || !(b >= 1000.0 && b <= 10000.0) ||
      !(r25_ohm >= 100.0 && r25_ohm <= 10000000.0)) {
    return 0;
  }
  beta[ch] = b;
  r25[ch] = r25_ohm;
  return 1;
}

double eng_beta(int ch)
{
  return (ch >= 0 && ch < ENG_NCH) ? beta[ch] : 0.0;
}

double eng_r25(int ch)
{
  return (ch >= 0 && ch < ENG_NCH) ? r25[ch] : 0.0;
}

uint32_t eng_seq(void)
{
  return seq;
}

const eng_result_t *eng_result(int ch)
{
  return (ch >= 0 && ch < ENG_NCH) ? &res[ch] : NULL;
}

const meas_result_t *eng_vrefint(double *v)
{
  if (v) {
    *v = vdda;
  }
  return &vref;
}

double eng_mcu_temp(void)
{
  return tmcu;
}

uint32_t eng_request_ref_long(void)
{
  return ++ref_long_req;
}

uint32_t eng_ref_long_seq(void)
{
  return ref_long_done;
}

const eng_result_t *eng_ref_long(void)
{
  return &ref_long_res;
}

const eng_diag_t *eng_diag(void)
{
  return &diag;
}

void eng_diag_reset(void)
{
  diag.win_min_us = 0.0;
  diag.win_max_us = 0.0;
  diag.win_last_us = 0.0;
  diag.late = 0;
  diag.ovr = 0;
  diag.timeouts = 0;
}
