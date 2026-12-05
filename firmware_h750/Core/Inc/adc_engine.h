/*
 * Измерительный движок каналов делителей (ADC1) и внутренних каналов (ADC3).
 *
 * ADC1 запускается таймером TIM6 (TRGO), такт которого получен от HSE через PLL; результаты
 * забирает DMA1 Stream1. Окно интегрирования одного канала — ровно NPLC периодов сети
 * (20 мс при 50 Гц, 16,67 мс при 60 Гц) по ENG_SAMPLES_PER_PLC запусков на период, поэтому
 * помеха сети и её гармоники усредняются до нуля. Каждый запуск даёт один результат
 * аппаратной передискретизации АЦП: серию из ratio преобразований подряд (сумма в 32-битном
 * регистре данных), заметно короче периода запуска. После переключения канала первые
 * ENG_DISCARD запусков отбрасываются (отдельной передачей DMA, по её концу отмечается начало
 * окна по DWT CYCCNT; по концу окна — его конец: так измеряется длина окна).
 *
 * Внутри окна считаются средние по каждому периоду сети: их СКО и отбраковка выбросов по
 * Хампелю (|x − медиана| > 4·1,4826·MAD); если период отброшен, результат — среднее
 * оставшихся, счётчик выбросов канала растёт. Сглаживания между окнами нет.
 *
 * Цикл опроса: T1..T5, REF (каналы 101..106), затем VREFINT и датчик температуры кристалла
 * (ADC3). Между циклами — повторная калибровка смещения и линейности ADC1 и ADC3 раз в
 * ENG_RECAL_MS или при изменении температуры кристалла больше ENG_RECAL_DT. Основной цикл
 * вызывает eng_poll(); ничего не ждёт. Результаты последнего завершённого цикла в кэше.
 */
#ifndef ADC_ENGINE_H
#define ADC_ENGINE_H

#include <stdint.h>
#include "meas.h"

#define ENG_SAMPLES_PER_PLC  128U
#define ENG_DISCARD          8U
#define ENG_NPLC_DEFAULT     5U
#define ENG_LINE_DEFAULT     50U
#define ENG_REF_LONG_NPLC    32U     /* REF?: 32 периода x 128 = 4096 запусков */
#define ENG_MAX_SAMPLES      (ENG_REF_LONG_NPLC * ENG_SAMPLES_PER_PLC)
#define ENG_MAX_SUB          ENG_REF_LONG_NPLC
#define ENG_R25_DEFAULT      100000.0
#define ENG_BETA_DEFAULT     3950.0
#define ENG_RTOP_DEFAULT     100000.0
/* Передискретизация: преобразований на запуск (степень двойки 1..1024). Для сравнения A/B
 * задаётся при сборке (-DENG_OVS_DEFAULT=16) или временной командой OVS n. По умолчанию 1:
 * при OVS 16 (выборка 32,5 такта) делители 100 кОм не успевают зарядить конденсатор
 * выборки, REF смещён на -7300 ppm (ворота 0.8). */
#ifndef ENG_OVS_DEFAULT
#define ENG_OVS_DEFAULT      1U
#endif
/* Доля периода запуска, которую может занимать серия преобразований */
#define ENG_BURST_BUDGET     0.8
#define ENG_RECAL_MS         600000U  /* 10 мин */
#define ENG_RECAL_DT         2.0      /* °C */

typedef struct {
  meas_result_t raw;        /* средний код, СКО результата запуска, мин/макс, число запусков */
  double   q;               /* отношение к VREF+ (sm_adc_ratio; с поправкой АЦП, если включена) */
  double   dq;              /* применённая поправка смещения АЦП (0 — выключена) */
  double   r_ohm;           /* сопротивление нижнего плеча */
  double   t_c;             /* температура по BETA (для T1..T5) */
  double   dev_ppm;         /* отклонение от 0,5 (для REF) */
  double   sub_sd;          /* СКО средних по периодам сети, LSB */
  uint32_t sub_n;           /* периодов в окне */
  uint32_t sub_rej;         /* отброшено периодов в этом окне */
  uint32_t spikes;          /* окон с отброшенными периодами с запуска */
  uint32_t ovs;             /* преобразований на запуск */
  int      status;          /* SM_ST_* */
  uint32_t nplc;            /* окно, в периодах сети */
  uint32_t seq;             /* номер цикла, в котором получен результат */
  int      valid;
} eng_result_t;

typedef struct {
  uint32_t timer_hz;
  uint32_t ticks_per_sample;
  uint32_t samples;
  uint32_t nplc;
  uint32_t line_hz;
  int      exact;               /* план окна точный (деления нацело) */
  double   win_nom_us;
  double   win_last_us;         /* последнее измеренное по DWT окно (обычный опрос) */
  double   win_min_us, win_max_us;   /* с последнего eng_diag_reset() */
  uint32_t windows;             /* окон всего */
  uint32_t ovr;                 /* окна с переполнением АЦП (OVR) */
  uint32_t late;                /* окна, длина которых отличается от плана больше 0,5 % */
  uint32_t timeouts;            /* окна, не закончившиеся за двойную длину плана */
  uint32_t cycles;              /* завершённых циклов опроса */
  uint32_t cycle_ms;            /* длительность последнего цикла */
  /* АЦП */
  uint32_t kernel_hz, presc, adc_hz, boost;
  uint32_t ovs;                 /* преобразований на запуск */
  int      smp;                 /* индекс времени выборки (sm_smp_half) */
  double   burst_us;            /* длительность серии преобразований */
  /* калибровка */
  uint32_t cal_count;           /* повторных калибровок с запуска */
  uint32_t cal_err;
  uint32_t cal_ms;              /* HAL_GetTick() последней калибровки */
  double   cal_temp;            /* температура кристалла при ней, NAN — неизвестна */
  uint32_t ofs1, ofs3;          /* CALFACT_S ADC1, ADC3 */
  uint32_t lin1[6];             /* коэффициенты линейности ADC1 */
  /* внутренние каналы */
  double   vrefint_code, ts_code, vdda, tmcu;
} eng_diag_t;

int  eng_init(void);          /* после meas_init(): 0 — ошибка */
void eng_poll(void);

int      eng_set_nplc(uint32_t nplc);      /* 1, 2, 5, 10; 0 — недопустимое значение */
uint32_t eng_nplc(void);
int      eng_set_line(uint32_t hz);        /* 50 или 60 */
uint32_t eng_line(void);
int      eng_set_rtop(int ch, double ohm); /* ch 0..5; 0 — вне пределов 1 кОм..1 МОм */
double   eng_rtop(int ch);
int      eng_set_beta(int ch, double b, double r25_ohm);  /* B 1000..10000 K, R25 100 Ом..10 МОм */
double   eng_beta(int ch);
double   eng_r25(int ch);
int      eng_set_ovs(uint32_t ratio);      /* 1..1024, степень двойки, серия входит в период */
uint32_t eng_ovs(void);
/* Опыт (временная команда SPP): запусков на период сети 16, 32, 64 или 128 (по умолчанию) */
int      eng_set_spp(uint32_t n);
uint32_t eng_spp(void);
void     eng_request_cal(void);            /* калибровка после текущего цикла */
/* Поправка смещения от входного тока АЦП (sm_adc_corr_q): по умолчанию выключена */
void     eng_set_corr(int on);
int      eng_corr(void);
int      eng_set_adc_cs(double farad);     /* 0..20 пФ */
double   eng_adc_cs(void);
int      eng_set_adc_qr(double qr);        /* 0..1 */
double   eng_adc_qr(void);

uint32_t            eng_seq(void);         /* номер последнего завершённого цикла */
const eng_result_t *eng_result(int ch);    /* 0..5: T1..T5, REF */
const meas_result_t *eng_vrefint(double *vdda);
double              eng_mcu_temp(void);    /* °C, NAN — ещё не измерена */

/* REF? : одно окно ENG_REF_LONG_NPLC периодов на канале REF вне очереди.
 * Возвращает номер запроса; результат — eng_ref_long(), когда eng_ref_long_seq() == номеру. */
uint32_t            eng_request_ref_long(void);
uint32_t            eng_ref_long_seq(void);
const eng_result_t *eng_ref_long(void);

const eng_diag_t *eng_diag(void);
void              eng_diag_reset(void);

#endif /* ADC_ENGINE_H */
