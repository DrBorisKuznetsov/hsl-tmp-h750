/*
 * Measurement engine for the divider channels (ADC1) and internal channels (ADC3).
 *
 * ADC1 is triggered by TIM6 (TRGO), clocked from HSE through the PLL; results are
 * collected by DMA1 Stream1. The integration window of one channel is exactly NPLC mains periods
 * (20 ms at 50 Hz, 16.67 ms at 60 Hz) with ENG_SAMPLES_PER_PLC triggers per period, so
 * mains interference and its harmonics average out to zero. Each trigger gives one result of
 * hardware ADC oversampling: a burst of `ratio` conversions (summed in the 32-bit
 * data register), much shorter than the trigger period. After a channel switch the first
 * ENG_DISCARD triggers are discarded (by a separate DMA transfer whose end marks the start
 * of the window via DWT CYCCNT; the end of the window marks its end: this measures the window length).
 *
 * Within the window, per-mains-period means are computed: their SD and Hampel outlier rejection
 * (|x − median| > 4·1.4826·MAD); if a period is rejected, the result is the mean of the
 * remaining ones and the channel spike counter grows. There is no smoothing between windows.
 *
 * Scan cycle: T1..T5, REF (channels 101..106), then VREFINT and the die temperature sensor
 * (ADC3). Between cycles, ADC1 and ADC3 offset and linearity are recalibrated every
 * ENG_RECAL_MS or when the die temperature changes by more than ENG_RECAL_DT. The main loop
 * calls eng_poll(); nothing blocks. Results of the last complete cycle are cached.
 */
#ifndef ADC_ENGINE_H
#define ADC_ENGINE_H

#include <stdint.h>
#include "meas.h"

#define ENG_SAMPLES_PER_PLC  128U
#define ENG_DISCARD          8U
#define ENG_NPLC_DEFAULT     5U
#define ENG_LINE_DEFAULT     50U
#define ENG_REF_LONG_NPLC    32U     /* REF?: 32 periods x 128 = 4096 triggers */
#define ENG_MAX_SAMPLES      (ENG_REF_LONG_NPLC * ENG_SAMPLES_PER_PLC)
#define ENG_MAX_SUB          ENG_REF_LONG_NPLC
#define ENG_R25_DEFAULT      100000.0
#define ENG_BETA_DEFAULT     3950.0
#define ENG_RTOP_DEFAULT     100000.0
/* Oversampling: conversions per trigger (power of two 1..1024). For A/B comparison
 * set at build time (-DENG_OVS_DEFAULT=16) or with the temporary OVS n command. Default 1:
 * at OVS 16 (sampling 32.5 cycles) the 100 kΩ dividers cannot charge the sampling
 * capacitor, REF is offset by -7300 ppm (gate 0.8). */
#ifndef ENG_OVS_DEFAULT
#define ENG_OVS_DEFAULT      1U
#endif
/* Fraction of the trigger period the conversion burst may take */
#define ENG_BURST_BUDGET     0.8
#define ENG_RECAL_MS         600000U  /* 10 min */
#define ENG_RECAL_DT         2.0      /* °C */

typedef struct {
  meas_result_t raw;        /* mean code, SD of the per-trigger result, min/max, trigger count */
  double   q;               /* ratio to VREF+ (sm_adc_ratio; ADC-corrected if enabled) */
  double   dq;              /* applied ADC offset correction (0 = off) */
  double   r_ohm;           /* lower leg resistance */
  double   t_c;             /* BETA temperature (T1..T5) */
  double   dev_ppm;         /* deviation from 0.5 (REF) */
  double   sub_sd;          /* SD of per-mains-period means, LSB */
  uint32_t sub_n;           /* periods in the window */
  uint32_t sub_rej;         /* periods rejected in this window */
  uint32_t spikes;          /* windows with rejected periods since start */
  uint32_t ovs;             /* conversions per trigger */
  int      status;          /* SM_ST_* */
  uint32_t nplc;            /* window, mains periods */
  uint32_t seq;             /* cycle number that produced the result */
  int      valid;
} eng_result_t;

typedef struct {
  uint32_t timer_hz;
  uint32_t ticks_per_sample;
  uint32_t samples;
  uint32_t nplc;
  uint32_t line_hz;
  int      exact;               /* window plan is exact (integer divisions) */
  double   win_nom_us;
  double   win_last_us;         /* last window measured by DWT (normal scan) */
  double   win_min_us, win_max_us;   /* since the last eng_diag_reset() */
  uint32_t windows;             /* total windows */
  uint32_t ovr;                 /* windows with ADC overrun (OVR) */
  uint32_t late;                /* windows whose length differs from the plan by more than 0.5 % */
  uint32_t timeouts;            /* windows not finished within twice the planned length */
  uint32_t cycles;              /* completed scan cycles */
  uint32_t cycle_ms;            /* duration of the last cycle */
  /* ADC */
  uint32_t kernel_hz, presc, adc_hz, boost;
  uint32_t ovs;                 /* conversions per trigger */
  int      smp;                 /* sampling time index (sm_smp_half) */
  double   burst_us;            /* conversion burst duration */
  /* calibration */
  uint32_t cal_count;           /* recalibrations since start */
  uint32_t cal_err;
  uint32_t cal_ms;              /* HAL_GetTick() of the last calibration */
  double   cal_temp;            /* die temperature at that time, NAN = unknown */
  uint32_t ofs1, ofs3;          /* CALFACT_S ADC1, ADC3 */
  uint32_t lin1[6];             /* ADC1 linearity coefficients */
  /* internal channels */
  double   vrefint_code, ts_code, vdda, tmcu;
} eng_diag_t;

int  eng_init(void);          /* after meas_init(): 0 = error */
void eng_poll(void);

int      eng_set_nplc(uint32_t nplc);      /* 1, 2, 5, 10; 0 = invalid value */
uint32_t eng_nplc(void);
int      eng_set_line(uint32_t hz);        /* 50 or 60 */
uint32_t eng_line(void);
int      eng_set_rtop(int ch, double ohm); /* ch 0..5; 0 = outside 1 kΩ..1 MΩ */
double   eng_rtop(int ch);
int      eng_set_beta(int ch, double b, double r25_ohm);  /* B 1000..10000 K, R25 100 Ω..10 MΩ */
double   eng_beta(int ch);
double   eng_r25(int ch);
int      eng_set_ovs(uint32_t ratio);      /* 1..1024, power of two, burst must fit in the period */
uint32_t eng_ovs(void);
/* Experiment (temporary SPP command): triggers per mains period 16, 32, 64 or 128 (default) */
int      eng_set_spp(uint32_t n);
uint32_t eng_spp(void);
void     eng_request_cal(void);            /* calibrate after the current cycle */
/* Correction of the offset caused by the ADC input current (sm_adc_corr_q): off by default */
void     eng_set_corr(int on);
int      eng_corr(void);
int      eng_set_adc_cs(double farad);     /* 0..20 pF */
double   eng_adc_cs(void);
int      eng_set_adc_qr(double qr);        /* 0..1 */
double   eng_adc_qr(void);

uint32_t            eng_seq(void);         /* number of the last completed cycle */
const eng_result_t *eng_result(int ch);    /* 0..5: T1..T5, REF */
const meas_result_t *eng_vrefint(double *vdda);
double              eng_mcu_temp(void);    /* °C, NAN = not measured yet */

/* REF? : one out-of-turn window of ENG_REF_LONG_NPLC periods on the REF channel.
 * Returns the request number; the result is eng_ref_long() once eng_ref_long_seq() == that number. */
uint32_t            eng_request_ref_long(void);
uint32_t            eng_ref_long_seq(void);
const eng_result_t *eng_ref_long(void);

const eng_diag_t *eng_diag(void);
void              eng_diag_reset(void);

#endif /* ADC_ENGINE_H */
