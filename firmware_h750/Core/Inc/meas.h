#ifndef MEAS_H
#define MEAS_H

#include <stdint.h>

#define MEAS_NCH   6
#define MEAS_REF   5      /* index of the REF channel in meas_channels */

typedef struct {
  const char *name;
  const char *pin;
  uint8_t     inp;          /* ADC1_INPx input number */
  uint32_t    adc_channel;  /* ADC_CHANNEL_x */
} meas_channel_t;

typedef struct {
  double   mean;   /* mean code, 0..65535 */
  double   sd;     /* SD of one sample, LSB */
  uint32_t min, max, n;
} meas_result_t;

extern const meas_channel_t meas_channels[MEAS_NCH];

/* Sample series executed in parts from the main loop */
typedef struct {
  void    *h;              /* ADC_HandleTypeDef */
  uint32_t n, i;
  double   sum, sum2;
  uint32_t mn, mx;
  int      state;          /* 0 = running, 1 = done, -1 = error */
} meas_job_t;

int meas_init(void);
/* Start a series of n VREFINT samples (ADC3, software trigger); 0 = error */
int meas_begin_vrefint(meas_job_t *j, uint32_t n);
/* ADC1 runs from TIM6 via DMA (adc_engine.c): HAL handle and channel selection */
void *meas_adc1(void);          /* ADC_HandleTypeDef *, NULL = ADC not ready */
int   meas_adc1_select(int idx, uint32_t sampling_time);   /* ADC_SAMPLETIME_x */
void *meas_adc3(void);
uint32_t meas_adc_kernel_hz(void);   /* per_ck */
uint32_t meas_adc_presc(void);
uint32_t meas_adc_hz(void);          /* fADC including the divide-by-2 of rev V */
/* Sample series of the die temperature sensor (ADC3) */
int meas_begin_tsense(meas_job_t *j, uint32_t n);
uint16_t meas_ts_cal1(void);
uint16_t meas_ts_cal2(void);
int      meas_ts_cal1_temp(void);
int      meas_ts_cal2_temp(void);
double   meas_mcu_temp_from(const meas_result_t *ts, double vdda);
/* Take at most max_samples samples: 0 = continue, 1 = done (*r filled), -1 = error */
int meas_step(meas_job_t *j, uint32_t max_samples, meas_result_t *r);
/* VDDA (= module VREF+), V, from the VREFINT series result */
double meas_vdda_from(const meas_result_t *r);
uint16_t meas_vrefint_cal(void);

#endif /* MEAS_H */
