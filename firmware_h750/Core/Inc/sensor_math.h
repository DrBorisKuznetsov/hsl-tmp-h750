/*
 * Чистые вычисления без обращения к HAL и регистрам: CRC 1-Wire, разбор кадра DHT22,
 * перевод кода DS18B20, статистика выборки АЦП, отношение и ppm.
 * Используется прошивкой и модульными тестами на ПК (tests/host).
 */
#ifndef SENSOR_MATH_H
#define SENSOR_MATH_H

#include <stdint.h>

/* CRC-8 Maxim/Dallas (полином x^8+x^5+x^4+1, 0x8C в отражённом виде), начальное 0.
 * Для блока вместе с его CRC результат равен 0. */
uint8_t sm_crc8_maxim(const uint8_t *buf, int len);

/* Контрольная сумма кадра DHT22: младший байт суммы первых четырёх байтов */
uint8_t sm_dht22_checksum(const uint8_t raw[5]);

/* Разбор кадра DHT22 (40 бит). 1 — сумма сошлась, rh в %, temp_c в °C; 0 — ошибка суммы
 * (rh и temp_c не изменяются). */
int sm_dht22_decode(const uint8_t raw[5], double *rh, double *temp_c);

/* Перевод сырого кода DS18x20 в °C. family — первый байт ROM, config — байт 4 блокнота.
 * res_bits (может быть NULL) — разрешение, бит. */
double sm_ds18b20_temp(int16_t raw, uint8_t family, uint8_t config, uint8_t *res_bits);

/* Среднее и СКО одного отсчёта по сумме и сумме квадратов n отсчётов (n > 0) */
void sm_stats(double sum, double sum2, uint32_t n, double *mean, double *sd);

/* Отношение напряжения узла к VREF+ по коду 16-битного АЦП.
 * Временная формула (код + 0,5) / 65536: середина ступени кода. Единственное место, где
 * задаётся перевод кода в отношение; после калибровки по REF будет заменена здесь же. */
double sm_adc_ratio(double code);

/* Отклонение отношения от номинала 0,5 (делитель R6 = R7), ppm */
double sm_ppm_from_half(double ratio);

/* VDDA по VREFINT: vref_cal_mv — напряжение калибровки (мВ), cal — заводской код,
 * code — измеренный средний код. 0 при code <= 0. */
double sm_vdda(double vref_cal_mv, uint16_t cal, double code);

/* ---------- NTC в делителе: R_top от VREF+ к узлу, NTC от узла к AGND ---------- */

#define SM_T0_K          273.15
#define SM_T25_K         298.15
#define SM_Q_OPEN        0.985     /* q выше — обрыв NTC */
#define SM_Q_SHORT       0.015     /* q ниже — КЗ */
#define SM_REF_DRIFT_PPM 2000.0    /* |отклонение REF от 0,5| выше — дрейф */

/* Сопротивление нижнего плеча по отношению q: R = R_top * q / (1 - q).
 * При q <= 0 возвращает 0, при q >= 1 — HUGE_VAL. */
double sm_ntc_resistance(double q, double r_top);

/* Температура NTC по модели BETA, °C: 1/T = 1/T25 + ln(R/R25)/B */
double sm_ntc_beta_temp(double r, double r25, double beta);

/* Обратная функция: сопротивление NTC при температуре t_c, Ом */
double sm_ntc_beta_resistance(double t_c, double r25, double beta);

/* ---------- Поправка смещения от среднего входного тока АЦП (опыт SPP 04.12.2026) ----------
 * Каждое преобразование подзаряжает конденсатор выборки C от уровня q_r·VREF до входного;
 * средний ток течёт через сопротивление источника Rth и смещает отношение:
 *   q_meas = q - f·C·Rth·(q - q_r),   Rth = R_top·q + R_ser
 * (R_top || нижнее плечо = R_top·q по Тевенину; R_ser — резистор фильтра 1 кОм у вывода).
 * f — преобразований в секунду в окне канала (SPP · частота сети · OVS). Модель проверена
 * на REF и свободных каналах (tools/adc_offset.py — та же формула). */
#define SM_ADC_CS_DEFAULT  4.0e-12   /* Ф */
#define SM_ADC_QR_DEFAULT  0.196
#define SM_ADC_RSER        1000.0    /* Ом */

/* Исправленное q по измеренному (четыре итерации). q вне (0, 1) или f·C <= 0 — без изменений. */
double sm_adc_corr_q(double q_meas, double f_conv, double c_s, double q_r, double r_top,
                     double r_ser);

enum {
  SM_ST_OK = 0,
  SM_ST_OPEN,
  SM_ST_SHORT,
  SM_ST_DRIFT,
  SM_ST_OFF,
};

/* Состояние канала делителя по q; для REF (is_ref) ещё и дрейф от 0,5 */
int sm_channel_status(double q, int is_ref);
const char *sm_status_str(int st);

/* ---------- окно интегрирования, кратное периоду сети ---------- */

typedef struct {
  uint32_t ticks_per_sample;  /* период запуска АЦП в тактах таймера */
  uint32_t samples;           /* отсчётов в окне */
  uint64_t window_ticks;      /* длина окна в тактах таймера */
  double   window_s;          /* длина окна, с */
} sm_window_t;

/* План окна: timer_hz — такт таймера, line_hz — 50 или 60, nplc — число периодов сети,
 * samples_per_plc — отсчётов на период. 1 — план точный (все деления нацело, период
 * таймера не длиннее 65536 тактов и не короче min_ticks); 0 — такой план невозможен. */
int sm_window_plan(uint32_t timer_hz, uint32_t line_hz, uint32_t nplc,
                   uint32_t samples_per_plc, uint32_t min_ticks, sm_window_t *w);

/* ---------- аппаратная передискретизация АЦП (oversampling) ---------- */

/* Время выборки АЦП H7 в полутактах: 1,5 2,5 8,5 16,5 32,5 64,5 387,5 810,5 такта
 * (индекс 0..7 — код поля SMP). Преобразование 16 бит добавляет 8,5 такта. */
#define SM_SMP_N          8
#define SM_CONV16_HALF    17U
extern const uint16_t sm_smp_half[SM_SMP_N];

typedef struct {
  uint32_t ratio;           /* преобразований на один запуск (1 — без передискретизации) */
  int      smp;             /* индекс времени выборки 0..7 */
  double   burst_s;         /* длительность серии ratio преобразований, с */
} sm_ovs_t;

/* Самое длинное время выборки, при котором серия из ratio преобразований на частоте adc_hz
 * укладывается в budget_s (часть периода запуска). ratio — степень двойки 1..1024,
 * smp_max — наибольший допустимый индекс. 1 — план есть; 0 — нет. */
int sm_ovs_plan(uint32_t adc_hz, uint32_t ratio, double budget_s, int smp_max, sm_ovs_t *o);

/* Сумма ratio 16-битных кодов в регистре данных (сдвиг 0) -> средний код */
double sm_ovs_code(uint32_t acc, uint32_t ratio);

/* ---------- датчик температуры кристалла ---------- */

/* T = (t2 - t1) / (cal2 - cal1) * (code * vdda / vcal - cal1) + t1; коды 16 бит, vcal — В */
double sm_mcu_temp(double code, double vdda, double vcal, uint16_t cal1, uint16_t cal2,
                   double t1, double t2);

/* ---------- средние по периодам сети внутри окна ---------- */

/* Среднее и СКО (n - 1) значений; при n < 2 СКО 0 */
void sm_mean_sd(const double *x, int n, double *mean, double *sd);

/* Медиана (n <= 16), массив не изменяется */
double sm_median(const double *x, int n);

/* Отбраковка Хампеля: |x - медиана| > max(k * 1,4826 * MAD, floor). Только при
 * n >= SM_HAMPEL_MIN_N (MAD по меньшему числу значений слишком неустойчив).
 * rejected[i] = 1 для отброшенных (может быть NULL); *mean_kept — среднее оставшихся.
 * Возвращает число отброшенных. 0.9: k = 5, нижний порог 3 LSB (решение владельца). */
#define SM_HAMPEL_K      5.0
#define SM_HAMPEL_FLOOR  3.0
#define SM_HAMPEL_MIN_N  5
int sm_hampel(const double *x, int n, double k, double floor_abs, uint8_t *rejected,
              double *mean_kept);

/* ---------- DS18B20: проверка блокнота ---------- */

enum {
  SM_DS_OK = 0,
  SM_DS_CRC,      /* CRC блокнота не сошлась */
  SM_DS_ZERO,     /* все 9 байтов 0 (CRC тоже 0): датчик не ответил, линия в 0 */
  SM_DS_POR,      /* 85,0 °C — значение после включения питания, преобразования не было */
};

/* Проверка блокнота (9 байтов) и перевод в °C: family — первый байт ROM.
 * raw, t_c, res_bits заполняются только при SM_DS_OK (res_bits может быть NULL). */
int sm_ds18b20_check(const uint8_t sp[9], uint8_t family, int16_t *raw, double *t_c,
                     uint8_t *res_bits);
const char *sm_ds_status_str(int st);

/* ---------- DHT22: кадр по меткам времени спадов линии ---------- */

/* После отпускания линии хостом: спад F0 — начало отклика датчика (80 мкс 0 + 80 мкс 1),
 * F1 — начало бита 0; бит i определяется интервалом F(i+2) - F(i+1): 50 мкс 0 + 26..28 мкс 1
 * (бит 0, около 77 мкс) или 70 мкс 1 (бит 1, около 120 мкс). Всего 42 спада. */
#define SM_DHT_FALLS        42
#define SM_DHT_BIT_SPLIT_US 98U       /* граница 0/1 */
enum {
  SM_DHT_OK = 0,
  SM_DHT_NO_RESP,  /* нет спадов */
  SM_DHT_SHORT,    /* спадов меньше 42 — кадр оборвался */
  SM_DHT_FRAME,    /* интервал вне допуска или лишние спады */
  SM_DHT_CRC,      /* контрольная сумма */
};
/* t — значения счётчика тактов (с переполнением), ticks_per_us — тактов на мкс */
int sm_dht22_from_falls(const uint32_t *t, int n, uint32_t ticks_per_us, uint8_t raw[5]);

#endif /* SENSOR_MATH_H */
