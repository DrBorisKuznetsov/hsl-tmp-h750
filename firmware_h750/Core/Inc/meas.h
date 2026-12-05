#ifndef MEAS_H
#define MEAS_H

#include <stdint.h>

#define MEAS_NCH   6
#define MEAS_REF   5      /* индекс канала REF в meas_channels */

typedef struct {
  const char *name;
  const char *pin;
  uint8_t     inp;          /* номер входа ADC1_INPx */
  uint32_t    adc_channel;  /* ADC_CHANNEL_x */
} meas_channel_t;

typedef struct {
  double   mean;   /* средний код, 0..65535 */
  double   sd;     /* СКО одного отсчёта, LSB */
  uint32_t min, max, n;
} meas_result_t;

extern const meas_channel_t meas_channels[MEAS_NCH];

/* Серия отсчётов, выполняемая частями из основного цикла */
typedef struct {
  void    *h;              /* ADC_HandleTypeDef */
  uint32_t n, i;
  double   sum, sum2;
  uint32_t mn, mx;
  int      state;          /* 0 — идёт, 1 — готово, -1 — ошибка */
} meas_job_t;

int meas_init(void);
/* Начать серию из n отсчётов VREFINT (ADC3, программный запуск); 0 — ошибка */
int meas_begin_vrefint(meas_job_t *j, uint32_t n);
/* ADC1 работает от TIM6 через DMA (adc_engine.c): дескриптор HAL и выбор канала */
void *meas_adc1(void);          /* ADC_HandleTypeDef *, NULL — АЦП не готов */
int   meas_adc1_select(int idx, uint32_t sampling_time);   /* ADC_SAMPLETIME_x */
void *meas_adc3(void);
uint32_t meas_adc_kernel_hz(void);   /* per_ck */
uint32_t meas_adc_presc(void);
uint32_t meas_adc_hz(void);          /* fADC с учётом деления на 2 ред. V */
/* Серия отсчётов датчика температуры кристалла (ADC3) */
int meas_begin_tsense(meas_job_t *j, uint32_t n);
uint16_t meas_ts_cal1(void);
uint16_t meas_ts_cal2(void);
int      meas_ts_cal1_temp(void);
int      meas_ts_cal2_temp(void);
double   meas_mcu_temp_from(const meas_result_t *ts, double vdda);
/* Сделать не более max_samples отсчётов: 0 — продолжать, 1 — готово (*r заполнен), -1 — ошибка */
int meas_step(meas_job_t *j, uint32_t max_samples, meas_result_t *r);
/* VDDA (= VREF+ модуля), В, по результату серии VREFINT */
double meas_vdda_from(const meas_result_t *r);
uint16_t meas_vrefint_cal(void);

#endif /* MEAS_H */
