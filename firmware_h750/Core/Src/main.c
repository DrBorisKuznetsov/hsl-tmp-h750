/*
 * HSL-TMP — многоканальный термометр стенда MLCC
 * Прошивка H750: связь с ПК, каналы АЦП, 1-Wire (DS18B20), DHT22.
 *
 * Модуль: WeAct MiniSTM32H7xx (STM32H750VBT6), кварц 25 МГц, ред. схемы 0.6–0.8.
 *
 * Каналы связи (оба работают одновременно, команды одинаковые, ответ — только в тот
 * канал, откуда пришла команда):
 *   - USB CDC через штатный USB-C модуля (OTG FS, PA11/PA12);
 *   - USART1: PA9 TX, PA10 RX, 115200 8N1, разъём J8 (приём через DMA).
 *
 * Тактирование (как в примерах WeAct): HSE 25 МГц -> PLL1: /5 *96 = 480 МГц VCO,
 *   P/2 = 240 МГц SYSCLK, Q/10 = 48 МГц USB; HCLK 120 МГц, VOS2.
 *   Если кварц не запустился: HSI 64 МГц, USB от HSI48 с подстройкой CRS по SOF.
 *
 * Команды (строка до 127 символов, окончание CR или LF, регистр не важен):
 *   *IDN?  INFO?  USB?  COMM?  FAULT?  ADC?  REF?  OW?  TEMP?  DHT?  DFU  PING  HELP
 *   временные (0.8): NTC?  NPLC? / NPLC n  LINE? / LINE 50|60  RTOP? / RTOP ch ohm
 *                    ADCDIAG? / ADCDIAG RESET  OVS? / OVS n  ADCCAL
 *   сервисные (6): LEDTEST [MEAS [s]] — D2 горит s с (5 по умолчанию, до 600);
 *                  GPIO? — MODER/ODR/IDR выводов PD1 (D2) и PE3 (LED_BP)
 *                  PINSWEEP — по 5 с 1 на свободных выводах P1-13..P1-22 (pinsweep.h)
 *                  CALCORRUPT A|B — испортить копию калибровок во flash (испытание этапа 5)
 *   отладочная сборка: DBG:HANG — зависание для проверки сторожевого таймера.
 *
 * Основной цикл не ждёт: длинные измерения (серии АЦП, 1-Wire, DHT22) выполняются
 * заданиями по шагам, пока остальные каналы обслуживаются. Пока задание канала не
 * закончено, следующие команды этого канала ждут в буфере приёма.
 *
 * 0.8: измерительный движок (adc_engine.c): ADC1 запускается TIM6 от HSE, отсчёты через
 *      DMA, окно ровно NPLC периодов сети (1, 2, 5, 10; по умолчанию 5), непрерывный опрос
 *      T1..T5, REF и VREFINT, кэш последнего цикла; отношение (код + 0,5) / 65536; NTC по
 *      модели BETA, состояние каналов OK/OPEN/SHORT/DRIFT; ADC? и REF? поверх движка.
 *
 * 0.7: неблокирующий основной цикл и задания измерений; USART1 — приём кольцевым DMA,
 *      передача по прерыванию, счёт ошибок; USB CDC — передача без ожидания, вывод только
 *      при открытом порту (DTR), приём без потерь; строка 128 байт; ничего не выводится
 *      без запроса (нет приветствия, отчёта АЦП и потока REF при открытии порта, нет
 *      строки запуска USART1); IWDG 1 с, причина сброса в INFO? и FAULT?; команда COMM?.
 *
 * 0.6: версия с описанием git в *IDN? (0.6+<git>) и строка FW= в INFO?;
 *      вычисления вынесены в sensor_math.c (модульные тесты на ПК).
 *
 * 0.5: опрос датчика влажности и температуры DHT22 на PD5 (команда DHT?).
 *
 * 0.4: шина 1-Wire и датчик DS18B20 на PB10 (OW?, TEMP?); прямая настройка USART1.
 *
 * 0.3: измерение каналов АЦП (ADC?, REF?), VDDA по VREFINT; команда DFU — переход
 *      во встроенный загрузчик ST без кнопок.
 *
 * 0.2: ответы USB передаются частями не длиннее 62 байт; INFO? — две строки;
 *      перехват HardFault с выводом причины после перезапуска (FAULT?).
 */
#include "main.h"
#include "usb_device.h"
#include "usbd_cdc_if.h"
#include "usbd_conf.h"
#include "fault.h"
#include "meas.h"
#include "adc_engine.h"
#include "ow.h"
#include "dht22.h"
#include "ds_sched.h"
#include "sensor_math.h"
#include "linebuf.h"
#include "uart1.h"
#include "wdg.h"
#include "scpi.h"
#include "scpi_dev.h"
#include "qspi_flash.h"
#include "led_logic.h"
#include "pinsweep.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <math.h>

/* Источник тактирования USB, выбирается в SystemClock_Config, читается в usbd_conf.c */
int usb_clock_from_hsi48;

#define WDG_TIMEOUT_MS   1000U
/* Следующая строка канала разбирается, только если в очереди передачи есть место на самый
 * длинный ответ (ADC? — около 650 байт): ответы не теряются, а ПК ждёт (USB — NAK) */
#define TX_RESERVE       1024U

static int  hse_ok;
static int  adc_ok;
static volatile int dfu_pending;
static ow_dev_t ow_devs[OW_MAX_DEV];
static int  ow_count;
static ds_sched_t ds;
static led_logic_t led;          /* индикация D2 (этап 6, раздел 7.3 спецификации) */
static uint32_t led_test_t0;     /* LEDTEST: 0 — нет; иначе время начала */
static uint32_t led_test_ms;     /* LEDTEST: сколько держать D2 включённым */

/* PINSWEEP (pinsweep.h): 0 — не идёт; иначе время начала */
static uint32_t sweep_t0;
static int      sweep_step = -1;
static int      sweep_ch;
static struct {
  uint32_t moder, otyper, pupdr, odr;   /* биты вывода до проверки */
} sweep_save[16];

/* Запись «горит/погашен» с учётом полярности (main.h) */
static void led_write_meas(int on)
{
  HAL_GPIO_WritePin(LED_MEAS_PORT, LED_MEAS_PIN,
                    led_pin_level(on, LED_MEAS_ACTIVE_HIGH) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void led_write_bp(int on)
{
  HAL_GPIO_WritePin(LED_BP_PORT, LED_BP_PIN,
                    led_pin_level(on, LED_BP_ACTIVE_HIGH) ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* Статистика основного цикла */
static uint32_t loop_count;
static uint32_t loop_max_cycles;

/* Переход во встроенный загрузчик (USB DFU) через программный сброс */
#define DFU_MAGIC     0xDF00B007UL
#define SYSMEM_BASE   0x1FF09800UL   /* загрузчик STM32H74x/75x, AN2606 */
#if defined(__ARMCC_VERSION)
#define NOINIT_ATTR   __attribute__((section(".bss.noinit")))
#else
#define NOINIT_ATTR   __attribute__((section(".noinit")))
#endif
NOINIT_ATTR static volatile uint32_t dfu_request;

static void dfu_check_at_boot(void)
{
  if (dfu_request == DFU_MAGIC) {
    dfu_request = 0;
    void (*boot)(void) = (void (*)(void))(*(volatile uint32_t *)(SYSMEM_BASE + 4U));
    SCB->VTOR = SYSMEM_BASE;
    __set_MSP(*(volatile uint32_t *)SYSMEM_BASE);
    boot();
  }
}

static int  SystemClock_Config(void);
static void GPIO_Init(void);
static void handle_line(char *line, int ch);
static void out(int ch, const char *fmt, ...);
static void sweep_start(int ch);
static int  sweep_service(uint32_t now);
static int  report_fault(int ch);

enum { CH_USB = 0, CH_UART = 1, CH_N = 2 };

/* ---------- каналы связи ---------- */
typedef struct {
  linebuf_t lb;
  int       busy;          /* ждёт окончания своего задания */
  uint32_t  discards;      /* строк отброшено из-за ошибок приёма */
  uint32_t  overflows;     /* строк длиннее буфера */
  uint32_t  lines;         /* обработано строк */
} chan_t;

static chan_t chans[CH_N];

/* ---------- задания измерений ---------- */
enum { JOB_NONE = 0, JOB_ADC, JOB_REF, JOB_NTC, JOB_OW, JOB_TEMP, JOB_DHT };

typedef struct {
  int            kind;
  int            ch;
  int            phase;
  int            idx;
  uint32_t       t0;        /* мс */
  uint32_t       t_last;    /* мс */
  uint32_t       c0;        /* такты DWT */
  uint32_t       ticket;
} job_t;

static job_t job;
static int   job_req[CH_N];     /* запрошенное каналом задание, ещё не начатое */
static int   job_rr;            /* очередь каналов по кругу */

static void job_request(int ch, int kind)
{
  chans[ch].busy = 1;
  job_req[ch] = kind;
}

static void job_done(void)
{
  chans[job.ch].busy = 0;
  job.kind = JOB_NONE;
}

/* Старые команды измерения: начало — вспышка цикла (80 мс, не чаще раза в 2 с), конец — ничего.
 * Уровнем D2 управляет только led_logic в основном цикле. */
static void meas_led(int on)
{
  if (on) {
    led_cycle_done(&led, HAL_GetTick());
  }
}

static void print_rom(char *buf, size_t sz, const uint8_t *r)
{
  snprintf(buf, sz, "%02X%02X%02X%02X%02X%02X%02X%02X",
           r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
}

/* Ответ ждёт следующего завершённого цикла опроса движка; дольше — ошибка */
#define ENG_WAIT_MS 5000U

/* ADC?: VREFINT и шесть каналов делителей из следующего завершённого цикла опроса */
static void job_adc_step(void)
{
  int ch = job.ch;
  if (job.phase == 0) {
    meas_led(1);
    job.idx = (int)eng_seq();
    job.t0 = HAL_GetTick();
    job.phase = 1;
    return;
  }
  if (eng_seq() == (uint32_t)job.idx) {
    if ((HAL_GetTick() - job.t0) > ENG_WAIT_MS) {
      meas_led(0);
      out(ch, "ERR ADC timeout\r\n");
      job_done();
    }
    return;
  }
  double vdda;
  const meas_result_t *v = eng_vrefint(&vdda);
  if (vdda > 0.0) {
    out(ch, "VREFINT code=%.1f sd=%.2f cal=%u VDDA=%.5fV\r\n",
        v->mean, v->sd, (unsigned)meas_vrefint_cal(), vdda);
  } else {
    out(ch, "VREFINT ERR\r\n");
  }
  for (int i = 0; i < MEAS_NCH; i++) {
    const meas_channel_t *m = &meas_channels[i];
    const eng_result_t *r = eng_result(i);
    if (r->valid) {
      out(ch, "%-3s %s INP%u code=%.1f sd=%.2f min=%lu max=%lu ratio=%.6f V=%.5f\r\n",
          m->name, m->pin, (unsigned)m->inp, r->raw.mean, r->raw.sd,
          (unsigned long)r->raw.min, (unsigned long)r->raw.max, r->q, r->q * vdda);
    } else {
      out(ch, "%-3s ERR\r\n", m->name);
    }
  }
  meas_led(0);
  job_done();
}

/* NTC?: температуры T1..T5 и состояние каналов из следующего завершённого цикла */
static void job_ntc_step(void)
{
  int ch = job.ch;
  if (job.phase == 0) {
    meas_led(1);
    job.idx = (int)eng_seq();
    job.t0 = HAL_GetTick();
    job.phase = 1;
    return;
  }
  if (eng_seq() == (uint32_t)job.idx) {
    if ((HAL_GetTick() - job.t0) > ENG_WAIT_MS) {
      meas_led(0);
      out(ch, "ERR ADC timeout\r\n");
      job_done();
    }
    return;
  }
  out(ch, "NTC SEQ=%lu NPLC=%lu LINE=%luHz OVS=%lu\r\n", (unsigned long)eng_seq(),
      (unsigned long)eng_nplc(), (unsigned long)eng_line(), (unsigned long)eng_ovs());
  for (int i = 0; i < MEAS_NCH; i++) {
    const eng_result_t *r = eng_result(i);
    const char *name = meas_channels[i].name;
    char tail[96];
    /* код, СКО результата запуска, СКО средних по периодам, отброшено периодов, выбросов */
    snprintf(tail, sizeof(tail), "code=%.3f sd=%.2f subsd=%.3f rej=%lu spikes=%lu n=%lu",
             r->raw.mean, r->raw.sd, r->sub_sd, (unsigned long)r->sub_rej,
             (unsigned long)r->spikes, (unsigned long)r->raw.n);
    if (!r->valid) {
      out(ch, "%s ERR\r\n", name);
    } else if (i == MEAS_REF) {
      out(ch, "%s q=%.7f dev=%+.0fppm %s ST=%s\r\n", name, r->q, r->dev_ppm, tail,
          sm_status_str(r->status));
    } else if (r->status == SM_ST_OK) {
      out(ch, "%s q=%.7f R=%.1fOhm T=%.4fC %s ST=OK\r\n", name, r->q, r->r_ohm, r->t_c, tail);
    } else {
      out(ch, "%s q=%.7f %s ST=%s\r\n", name, r->q, tail, sm_status_str(r->status));
    }
  }
  meas_led(0);
  job_done();
}

/* REF?: отношение к VREF+ и отклонение от 0,5 (R6 = R7 = 100 кОм), одно окно 4096 отсчётов */
static void job_ref_step(void)
{
  if (job.phase == 0) {
    meas_led(1);
    job.idx = (int)eng_request_ref_long();
    job.t0 = HAL_GetTick();
    job.phase = 1;
    return;
  }
  if (eng_ref_long_seq() != (uint32_t)job.idx) {
    if ((HAL_GetTick() - job.t0) > ENG_WAIT_MS) {
      meas_led(0);
      out(job.ch, "REF ERR timeout\r\n");
      job_done();
    }
    return;
  }
  meas_led(0);
  const eng_result_t *r = eng_ref_long();
  if (!r->valid) {
    out(job.ch, "REF ERR\r\n");
  } else {
    out(job.ch, "REF code=%.2f sd=%.2f sem=%.3f n=%lu ratio=%.7f dev=%+.0fppm\r\n",
        r->raw.mean, r->raw.sd, r->raw.sd / sqrt((double)r->raw.n), (unsigned long)r->raw.n,
        r->q, r->dev_ppm);
  }
  job_done();
}

/* Поиск на всех включённых шинах; таблица опроса DS18B20 обновляется, если цикл не идёт */
static int ow_scan_all(void)
{
  int n = 0;
  for (int b = 0; b < OW_NBUS; b++) {
    if (!ow_bus_enabled(b)) {
      continue;
    }
    int k = ow_scan(b, &ow_devs[n], OW_MAX_DEV - n);
    if (k > 0) {
      n += k;
    }
  }
  ow_count = n;
  if (!ds_busy(&ds)) {
    ds_clear(&ds);
    for (int i = 0; i < n; i++) {
      if (ow_devs[i].rom[0] == 0x28U || ow_devs[i].rom[0] == 0x10U || ow_devs[i].rom[0] == 0x22U) {
        (void)ds_add(&ds, ow_devs[i].bus, ow_devs[i].rom);
      }
    }
  }
  return n;
}

/* OW?: поиск устройств (около 15 мс на устройство, одним шагом) */
static void job_ow_step(void)
{
  if (ds_busy(&ds)) {
    return;                         /* дождаться конца цикла DS18B20 */
  }
  ow_scan_all();
  out(job.ch, "OW LINE=%d COUNT=%d\r\n", ow_line_level(0), ow_count);
  for (int i = 0; i < ow_count; i++) {
    const uint8_t *r = ow_devs[i].rom;
    if (ow_devs[i].bus == 0U) {
      out(job.ch, "OW%d ROM=%02X%02X%02X%02X%02X%02X%02X%02X FAM=0x%02X\r\n",
          i, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[0]);
    } else {
      out(job.ch, "OW%d ROM=%02X%02X%02X%02X%02X%02X%02X%02X FAM=0x%02X BUS=%u\r\n",
          i, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[0], (unsigned)ow_devs[i].bus);
    }
  }
  job_done();
}

/* TEMP?: цикл опроса всех DS18B20 (ds_sched.c: преобразование, 750 мс без ожидания,
 * чтение по одному датчику за шаг), затем вывод */
static void job_temp_step(void)
{
  int ch = job.ch;
  switch (job.phase) {
    case 0:
      if (ds.count == 0 && !ds_busy(&ds)) {
        ow_scan_all();
      }
      if (ds.count == 0) {
        out(ch, "TEMP none (LINE=%d)\r\n", ow_line_level(0));
        job_done();
        return;
      }
      if (ds_busy(&ds)) {
        job.ticket = ds.seq + 2U;      /* текущий цикл начат раньше запроса */
      } else {
        (void)ds_start(&ds, HAL_GetTick());
        job.ticket = ds.seq + 1U;
      }
      job.phase = 1;
      return;
    default:
      if ((int32_t)(ds.seq - job.ticket) < 0) {
        if (!ds_busy(&ds)) {
          (void)ds_start(&ds, HAL_GetTick());
        }
        return;
      }
      for (int i = 0; i < ds.count; i++) {
        const ds_sensor_t *d = &ds.s[i];
        char rom[17];
        print_rom(rom, sizeof(rom), d->rom);
        if (d->status == DS_ST_OK) {
          out(ch, "DS%d ROM=%s T=%.4fC raw=0x%04X res=%ub t=%lums\r\n",
              i, rom, d->temp_c, (unsigned)(uint16_t)d->raw, (unsigned)d->res_bits,
              (unsigned long)d->conv_ms);
        } else {
          out(ch, "DS%d ROM=%s ERR %s\r\n", i, rom, ds_status_str(d->status));
        }
      }
      job_done();
      return;
  }
}

/* DHT?: значение из кэша, если оно моложе 2 с; иначе новый опрос (без запрета прерываний) */
static void job_dht_step(void)
{
  if (job.phase == 0) {
    if (dht22_fresh()) {
      job.phase = 2;
    } else {
      job.ticket = dht22_request();
      job.t0 = HAL_GetTick();
      job.phase = 1;
      return;
    }
  }
  if (job.phase == 1) {
    if (dht22_last()->seq != job.ticket) {
      if ((HAL_GetTick() - job.t0) > 2U * DHT22_MIN_INTERVAL_MS + 100U) {
        out(job.ch, "DHT22 ERR timeout (no read)\r\n");
        job_done();
      }
      return;
    }
  }
  const dht22_reading_t *dr = dht22_last();
  if (dr->status == DHT_OK) {
    out(job.ch, "DHT22 RH=%.1f%% T=%.1fC raw=%02X%02X%02X%02X%02X\r\n",
        dr->rh, dr->temp_c, dr->raw[0], dr->raw[1], dr->raw[2], dr->raw[3], dr->raw[4]);
  } else {
    out(job.ch, "DHT22 ERR %s (LINE=%d raw=%02X%02X%02X%02X%02X)\r\n",
        dht22_err_str(dr->status), dht22_line_level(),
        dr->raw[0], dr->raw[1], dr->raw[2], dr->raw[3], dr->raw[4]);
  }
  job_done();
}

static void job_poll(void)
{
  if (job.kind == JOB_NONE) {
    for (int k = 0; k < CH_N; k++) {
      int ch = (job_rr + k) % CH_N;
      if (job_req[ch] != JOB_NONE) {
        memset(&job, 0, sizeof(job));
        job.kind = job_req[ch];
        job.ch = ch;
        job_req[ch] = JOB_NONE;
        job_rr = (ch + 1) % CH_N;
        break;
      }
    }
  }
  switch (job.kind) {
    case JOB_ADC:  job_adc_step();  break;
    case JOB_REF:  job_ref_step();  break;
    case JOB_NTC:  job_ntc_step();  break;
    case JOB_OW:   job_ow_step();   break;
    case JOB_TEMP: job_temp_step(); break;
    case JOB_DHT:  job_dht_step();  break;
    default: break;
  }
}

/* ---------- приём строк ---------- */
static void line_event(int ch, int ev)
{
  chan_t *c = &chans[ch];
  if (ev == LB_LINE) {
    c->lines++;
    handle_line(c->lb.line, ch);
  } else if (ev == LB_OVERFLOW) {
    c->overflows++;
    out(ch, "ERR line too long\r\n");
  } else if (ev == LB_DISCARDED) {
    c->discards++;
  }
}

static void poll_usb_input(void)
{
  static uint32_t flushes_seen;
  if (cdc_stats()->flushes != flushes_seen) {
    /* порт закрыт: недособранная строка относится к прошлому сеансу */
    flushes_seen = cdc_stats()->flushes;
    linebuf_reset(&chans[CH_USB].lb);
  }
  int c;
  /* при DTR = 0 вывод всё равно отбрасывается, место в очереди не нужно */
  while (!chans[CH_USB].busy && (!cdc_dtr() || cdc_tx_free() >= TX_RESERVE) &&
         (c = cdc_getc()) >= 0) {
    line_event(CH_USB, linebuf_feed(&chans[CH_USB].lb, (uint8_t)c));
  }
}

static void poll_uart_input(void)
{
  int c, err;
  while (!chans[CH_UART].busy && uart1_tx_free() >= TX_RESERVE &&
         (c = uart1_getc(&err)) >= 0) {
    if (err) {
      linebuf_mark_error(&chans[CH_UART].lb);
      continue;          /* байт с ошибкой в строку не попадает */
    }
    line_event(CH_UART, linebuf_feed(&chans[CH_UART].lb, (uint8_t)c));
  }
}

#ifdef HSL_DEBUG_CMDS
static int hang_pending;
#endif

/* ---------- окружение SCPI (scpi_dev.c) ---------- */

static volatile int reboot_pending;

static void scpi_write(int ch, const char *buf, size_t len)
{
  if (ch == CH_USB) {
    cdc_write((const uint8_t *)buf, (uint32_t)len);
  } else {
    uart1_write((const uint8_t *)buf, (uint32_t)len);
  }
}

static void scpi_dfu(void)
{
  dfu_pending = 1;
}

static void scpi_reboot(void)
{
  reboot_pending = 1;
}

static void scpi_idn(char *buf, size_t size)
{
  const uint32_t *uid = (const uint32_t *)UID_BASE;
  snprintf(buf, size, "HighSNR Lab,%s,%08lX%08lX%08lX,%s", FW_NAME,
           (unsigned long)uid[2], (unsigned long)uid[1], (unsigned long)uid[0], FW_VERSION_FULL);
}

/* :DIAG? — источник такта, SYSCLK (МГц), VDDA (В), TMCU (°C), время работы (мс),
 * LOOPMAX (мкс), был ли сбой перед сбросом, причина сброса, JEDEC ID flash (000000 — нет),
 * текущая копия калибровок и её номер (A3, B4; -0 — пусто) */
static void scpi_diag(char *buf, size_t size)
{
  double vdda = NAN;
  if (adc_ok) {
    (void)eng_vrefint(&vdda);
  }
  uint32_t cpm = SystemCoreClock / 1000000U;
  const cal_state_t *cs = scpi_dev_cal_state();
  snprintf(buf, size, "%s,%lu,%.4f,%.2f,%lu,%lu,%d,%s,%06lX,%c%lu", hse_ok ? "HSE" : "HSI",
           (unsigned long)(HAL_RCC_GetSysClockFreq() / 1000000U), vdda,
           adc_ok ? eng_mcu_temp() : NAN, (unsigned long)HAL_GetTick(),
           (unsigned long)(loop_max_cycles / cpm), fault_last() != NULL, reset_cause_str(),
           (unsigned long)qf_jedec(), cs->slot < 0 ? '-' : (char)('A' + cs->slot),
           (unsigned long)cs->seq);
}

static void scpi_led_set(int mode)
{
  led_set_mode(&led, mode, HAL_GetTick());
}

static int scpi_led_get(void)
{
  return led_mode(&led, HAL_GetTick());
}

static void scpi_cycle_done(void)
{
  led_cycle_done(&led, HAL_GetTick());
}

static scpi_env_t scpi_env = {
  scpi_write, &ds, ow_scan_all, scpi_dfu, scpi_reboot, scpi_idn, scpi_diag, NULL,
  scpi_led_set, scpi_led_get, scpi_cycle_done,
};

/* Предупреждение (приоритет 2): пока без регистра STAT:QUES — нет кварца, сбой перед сбросом,
 * VDDA вне 3.0..3.6 В */
static int led_warning(void)
{
  if (!hse_ok || fault_last() != NULL) {
    return 1;
  }
  if (adc_ok) {
    double vdda = NAN;
    (void)eng_vrefint(&vdda);
    if (vdda > 0.0 && (vdda < 3.0 || vdda > 3.6)) {
      return 1;
    }
  }
  return 0;
}

int main(void)
{
  dfu_check_at_boot();
  reset_cause_capture();
  fault_check_at_boot();
  /* MemManage, BusFault, UsageFault — отдельными исключениями, а не HardFault */
  SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk | SCB_SHCSR_BUSFAULTENA_Msk |
                SCB_SHCSR_USGFAULTENA_Msk;
  SCB_EnableICache();

  HAL_Init();
  hse_ok = SystemClock_Config();
  GPIO_Init();
  uart1_init();

  adc_ok = meas_init() && eng_init();
  ow_init();
  ds_init(&ds, &ow_ds_ops);
  ow_scan_all();
  dht22_init();
  led_init(&led, HAL_GetTick());
  led.fatal = !adc_ok;
  if (qf_init() != 0U) {
    scpi_env.cal = &qf_cal_flash;            /* иначе калибровки только в ОЗУ, :CAL:STOR -> -250 */
  }
  scpi_dev_init(&scpi_env);

  for (int i = 0; i < CH_N; i++) {
    linebuf_reset(&chans[i].lb);
  }

  MX_USB_DEVICE_Init();
  wdg_start(WDG_TIMEOUT_MS);

  uint32_t t_warn = 0;
  int led_prev = -1;
  uint32_t dfu_t0 = 0;
  uint32_t c_prev = DWT->CYCCNT;

  for (;;) {
    wdg_kick();
    loop_count++;

    cdc_poll();
    poll_usb_input();
    poll_uart_input();
    eng_poll();
    ds_poll(&ds, HAL_GetTick());
    dht22_poll();
    job_poll();
    scpi_dev_poll(HAL_GetTick());
    cdc_poll();

    uint32_t now = HAL_GetTick();

    if (dfu_pending) {
      /* дать уйти ответу (не дольше 200 мс), затем отключить D+ и сброс в загрузчик */
      if (dfu_t0 == 0U) {
        dfu_t0 = now | 1U;
      }
      if ((cdc_tx_idle() && uart1_tx_idle()) || (now - dfu_t0) > 200U) {
        HAL_Delay(50);
        USBD_Stop(&hUsbDeviceFS);       /* ПК увидит отключение */
        HAL_Delay(200);
        dfu_request = DFU_MAGIC;
        __DSB();
        NVIC_SystemReset();
      }
    }

    if (reboot_pending && ((cdc_tx_idle() && uart1_tx_idle()) || dfu_t0 != 0U)) {
      HAL_Delay(50);
      USBD_Stop(&hUsbDeviceFS);
      HAL_Delay(200);
      NVIC_SystemReset();
    }

#ifdef HSL_DEBUG_CMDS
    if (hang_pending && cdc_tx_idle() && uart1_tx_idle()) {
      for (;;) {}               /* IWDG не обновляется: сброс через ~1 с */
    }
#endif

    /* Индикация: D2 по приоритетам 7.3, LED_BP дублирует D2; без кварца LED_BP мигает 5 Гц */
    if ((now - t_warn) >= 200U) {
      t_warn = now;
      led.warning = led_warning();
    }
    led.usb_configured = (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED);
    int lv = led_level(&led, now);
    int bp = (!hse_ok && led_mode(&led, now) != LED_MODE_OFF) ? (int)((now / 100U) & 1U) : lv;
    if (led_test_t0 != 0U) {
      /* LEDTEST MEAS: D2 (PD1) горит led_test_ms; LED_BP (PE3) — обычная индикация */
      if ((uint32_t)(now - led_test_t0) < led_test_ms) {
        lv = 1;
      } else {
        led_test_t0 = 0U;
      }
    }
    if (sweep_service(now)) {
      led_prev = -1;                   /* PD1 ведёт PINSWEEP; после неё D2 перезаписывается */
    } else if (lv != led_prev) {
      led_prev = lv;
      led_write_meas(lv);
    }
    led_write_bp(bp);

    uint32_t c_now = DWT->CYCCNT;
    uint32_t dc = c_now - c_prev;
    c_prev = c_now;
    if (dc > loop_max_cycles) {
      loop_max_cycles = dc;
    }
  }
}

static void out(int ch, const char *fmt, ...)
{
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  int len = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (len <= 0) {
    return;
  }
  if (len > (int)sizeof(buf) - 1) {
    len = (int)sizeof(buf) - 1;
  }
  if (ch == CH_USB) {
    cdc_write((const uint8_t *)buf, (uint32_t)len);
  } else {
    uart1_write((const uint8_t *)buf, (uint32_t)len);
  }
}

/* PINSWEEP: работа с регистрами выводов из таблицы pinsweep_pins */
static GPIO_TypeDef *sweep_port(const pinsweep_pin_t *p)
{
  return (p->port == 'C') ? GPIOC : GPIOD;
}

static void sweep_drive(const pinsweep_pin_t *p, int level)
{
  GPIO_TypeDef *g = sweep_port(p);
  uint32_t n = p->pin;
  g->BSRR = level ? (1UL << n) : (1UL << (n + 16U));
  g->OTYPER &= ~(1UL << n);
  g->PUPDR &= ~(3UL << (2U * n));
  g->MODER = (g->MODER & ~(3UL << (2U * n))) | (1UL << (2U * n));
}

static void sweep_start(int ch)
{
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  if (sweep_t0 == 0U) {             /* повторный запуск не затирает сохранённое состояние */
    for (unsigned i = 0; i < pinsweep_count && i < 16U; i++) {
      const pinsweep_pin_t *p = &pinsweep_pins[i];
      GPIO_TypeDef *g = sweep_port(p);
      uint32_t n = p->pin;
      sweep_save[i].moder = (g->MODER >> (2U * n)) & 3U;
      sweep_save[i].otyper = (g->OTYPER >> n) & 1U;
      sweep_save[i].pupdr = (g->PUPDR >> (2U * n)) & 3U;
      sweep_save[i].odr = (g->ODR >> n) & 1U;
    }
  }
  for (unsigned i = 0; i < pinsweep_count && i < 16U; i++) {
    sweep_drive(&pinsweep_pins[i], 0);
  }
  sweep_ch = ch;
  sweep_step = -1;
  sweep_t0 = HAL_GetTick();
  if (sweep_t0 == 0U) {
    sweep_t0 = 1U;
  }
}

static void sweep_restore(void)
{
  for (unsigned i = 0; i < pinsweep_count && i < 16U; i++) {
    const pinsweep_pin_t *p = &pinsweep_pins[i];
    GPIO_TypeDef *g = sweep_port(p);
    uint32_t n = p->pin;
    g->BSRR = sweep_save[i].odr ? (1UL << n) : (1UL << (n + 16U));
    g->PUPDR = (g->PUPDR & ~(3UL << (2U * n))) | (sweep_save[i].pupdr << (2U * n));
    g->OTYPER = (g->OTYPER & ~(1UL << n)) | (sweep_save[i].otyper << n);
    g->MODER = (g->MODER & ~(3UL << (2U * n))) | (sweep_save[i].moder << (2U * n));
  }
}

/* Шаг PINSWEEP по времени; 1 — проверка идёт (PD1 занят ею) */
static int sweep_service(uint32_t now)
{
  if (sweep_t0 == 0U) {
    return 0;
  }
  int idx = pinsweep_index(now - sweep_t0);
  if (idx == sweep_step) {
    return 1;
  }
  if (sweep_step >= 0) {
    sweep_drive(&pinsweep_pins[sweep_step], 0);
  }
  sweep_step = idx;
  if (idx < 0) {
    sweep_restore();
    sweep_t0 = 0U;
    out(sweep_ch, "PINSWEEP done, pins restored\r\n");
    return 0;
  }
  const pinsweep_pin_t *p = &pinsweep_pins[idx];
  sweep_drive(p, 1);
  out(sweep_ch, "PINSWEEP %d/%u P%c%u (P1-%u) = 1 for %lu s\r\n", idx + 1, pinsweep_count,
      p->port, (unsigned)p->pin, (unsigned)p->header, (unsigned long)(PINSWEEP_STEP_MS / 1000U));
  return 1;
}

/* Сведения о сбое перед последним сбросом; 0 — сбоя не было */
static int report_fault(int ch)
{
  int any = 0;
  const fault_record_t *f = fault_last();
  if (f != NULL) {
    out(ch, "FAULT exc=%lu PC=0x%08lX LR=0x%08lX\r\n",
        (unsigned long)f->exc, (unsigned long)f->pc, (unsigned long)f->lr);
    out(ch, "FAULT CFSR=0x%08lX HFSR=0x%08lX BFAR=0x%08lX MMFAR=0x%08lX\r\n",
        (unsigned long)f->cfsr, (unsigned long)f->hfsr,
        (unsigned long)f->bfar, (unsigned long)f->mmfar);
    any = 1;
  }
  if (reset_cause_is_watchdog()) {
    out(ch, "FAULT watchdog reset RESET=%s RSR=0x%08lX\r\n",
        reset_cause_str(), (unsigned long)reset_cause_raw());
    any = 1;
  }
  return any;
}

/* Целое без знака: только цифры, не больше 9 знаков */
static int parse_ulong(const char *p, unsigned long *v)
{
  unsigned long x = 0;
  int n = 0;
  while (*p == ' ') {
    p++;
  }
  while (*p >= '0' && *p <= '9' && n < 9) {
    x = x * 10U + (unsigned long)(*p - '0');
    p++;
    n++;
  }
  if (n == 0 || *p != '\0') {
    return 0;
  }
  *v = x;
  return 1;
}

static const char *usb_state_name(uint8_t s)
{
  switch (s) {
    case USBD_STATE_DEFAULT:    return "DEFAULT";
    case USBD_STATE_ADDRESSED:  return "ADDRESSED";
    case USBD_STATE_CONFIGURED: return "CONFIGURED";
    case USBD_STATE_SUSPENDED:  return "SUSPENDED";
    default:                    return "UNKNOWN";
  }
}

static void handle_line(char *line, int ch)
{
  while (*line == ' ' || *line == '\t') {
    line++;
  }
  size_t len = strlen(line);
  while (len && (line[len - 1] == ' ' || line[len - 1] == '\t')) {
    line[--len] = '\0';
  }
  if (scpi_is_scpi(line)) {
    if (ch == CH_UART) {
      led.uart_active = 1;                     /* управление по USART1 снимает «нет связи» */
    }
    scpi_dev_line(ch, line);
    return;
  }
  scpi_dev_interrupt(ch);
  for (char *p = line; *p; p++) {
    *p = (char)toupper((unsigned char)*p);
  }

  const uint32_t *uid = (const uint32_t *)UID_BASE;

  if (strcmp(line, "*IDN?") == 0) {
    out(ch, "HighSNR Lab,%s,%08lX%08lX%08lX,%s\r\n", FW_NAME,
        (unsigned long)uid[2], (unsigned long)uid[1], (unsigned long)uid[0], FW_VERSION_FULL);
  } else if (strcmp(line, "INFO?") == 0) {
    /* Объём flash: 32-битное чтение выровненного слова, младшие 16 бит */
    uint32_t flash_kb = (*(const volatile uint32_t *)FLASHSIZE_BASE) & 0xFFFFU;
    out(ch, "CPUID=0x%08lX DEV=0x%03lX REV=0x%04lX FLASH=%luK\r\n",
        (unsigned long)SCB->CPUID,
        (unsigned long)HAL_GetDEVID(), (unsigned long)HAL_GetREVID(),
        (unsigned long)flash_kb);
    out(ch, "UID=%08lX%08lX%08lX SYSCLK=%luHz HCLK=%luHz HSE=%s\r\n",
        (unsigned long)uid[2], (unsigned long)uid[1], (unsigned long)uid[0],
        (unsigned long)HAL_RCC_GetSysClockFreq(), (unsigned long)HAL_RCC_GetHCLKFreq(),
        hse_ok ? "ok" : "FAIL");
    out(ch, "FW=%s GIT=%s\r\n", FW_VERSION, FW_GIT);
    uint32_t cpm = SystemCoreClock / 1000000U;
    out(ch, "RESET=%s RSR=0x%08lX UPTIME=%lums LOOPS=%lu LOOPMAX=%luus WDG=%lums TMCU=%.1fC\r\n",
        reset_cause_str(), (unsigned long)reset_cause_raw(), (unsigned long)HAL_GetTick(),
        (unsigned long)loop_count, (unsigned long)(loop_max_cycles / cpm),
        (unsigned long)WDG_TIMEOUT_MS, adc_ok ? eng_mcu_temp() : NAN);
    loop_max_cycles = 0;
  } else if (strcmp(line, "FAULT?") == 0) {
    if (!report_fault(ch)) {
      out(ch, "FAULT none\r\n");
    }
  } else if (strcmp(line, "USB?") == 0) {
    out(ch, "STATE=%s DTR=%u RESETS=%lu SETUPS=%lu SUSPENDS=%lu RESUMES=%lu "
            "LAST_SETUP=%08lX%08lX USBCLK=%s UART_OVR=%lu\r\n",
        usb_state_name(hUsbDeviceFS.dev_state), (unsigned)cdc_dtr(),
        (unsigned long)usb_diag.reset_count, (unsigned long)usb_diag.setup_count,
        (unsigned long)usb_diag.suspend_count, (unsigned long)usb_diag.resume_count,
        (unsigned long)usb_diag.last_setup1, (unsigned long)usb_diag.last_setup0,
        usb_clock_from_hsi48 ? "HSI48+CRS" : "PLL1Q", (unsigned long)uart1_stats()->ore);
  } else if (strcmp(line, "COMM?") == 0) {
    const volatile cdc_stats_t *u = cdc_stats();
    const volatile uart1_stats_t *s = uart1_stats();
    out(ch, "USB RX=%lu OVF=%lu PAUSES=%lu TX=%lu DROP=%lu CLOSED_DROP=%lu OPENS=%lu "
            "CLOSES=%lu FLUSHES=%lu LINES=%lu LONG=%lu\r\n",
        (unsigned long)u->rx_bytes, (unsigned long)u->rx_ovf, (unsigned long)u->rx_pauses,
        (unsigned long)u->tx_bytes, (unsigned long)u->tx_drop, (unsigned long)u->tx_closed_drop,
        (unsigned long)u->opens, (unsigned long)u->closes, (unsigned long)u->flushes,
        (unsigned long)chans[CH_USB].lines, (unsigned long)chans[CH_USB].overflows);
    out(ch, "UART RX=%lu FE=%lu NE=%lu ORE=%lu LOST=%lu DISCARDED=%lu TXDROP=%lu "
            "LINES=%lu LONG=%lu\r\n",
        (unsigned long)s->rx_bytes, (unsigned long)s->fe, (unsigned long)s->ne,
        (unsigned long)s->ore, (unsigned long)s->rx_lost, (unsigned long)chans[CH_UART].discards,
        (unsigned long)s->tx_drop, (unsigned long)chans[CH_UART].lines,
        (unsigned long)chans[CH_UART].overflows);
  } else if (strcmp(line, "ADC?") == 0) {
    if (!adc_ok) {
      out(ch, "ERR ADC not initialised\r\n");
    } else {
      job_request(ch, JOB_ADC);
    }
  } else if (strcmp(line, "REF?") == 0) {
    if (!adc_ok) {
      out(ch, "ERR ADC not initialised\r\n");
    } else {
      job_request(ch, JOB_REF);
    }
  } else if (strcmp(line, "NTC?") == 0) {
    if (!adc_ok) {
      out(ch, "ERR ADC not initialised\r\n");
    } else {
      job_request(ch, JOB_NTC);
    }
  } else if (strcmp(line, "NPLC?") == 0) {
    out(ch, "NPLC %lu\r\n", (unsigned long)eng_nplc());
  } else if (strncmp(line, "NPLC ", 5) == 0) {
    unsigned long v;
    if (parse_ulong(line + 5, &v) && eng_set_nplc((uint32_t)v)) {
      out(ch, "OK NPLC %lu\r\n", v);
    } else {
      out(ch, "ERR NPLC: 1, 2, 5 or 10\r\n");
    }
  } else if (strcmp(line, "LINE?") == 0) {
    out(ch, "LINE %luHz\r\n", (unsigned long)eng_line());
  } else if (strncmp(line, "LINE ", 5) == 0) {
    unsigned long v;
    if (parse_ulong(line + 5, &v) && eng_set_line((uint32_t)v)) {
      out(ch, "OK LINE %luHz\r\n", v);
    } else {
      out(ch, "ERR LINE: 50 or 60\r\n");
    }
  } else if (strcmp(line, "RTOP?") == 0) {
    out(ch, "RTOP T1=%.1f T2=%.1f T3=%.1f T4=%.1f T5=%.1f REF=%.1f\r\n", eng_rtop(0),
        eng_rtop(1), eng_rtop(2), eng_rtop(3), eng_rtop(4), eng_rtop(5));
  } else if (strncmp(line, "RTOP ", 5) == 0) {
    /* RTOP <канал> <целое число Ом> */
    double ohm = 0.0;
    unsigned long v;
    int idx = -1;
    const char *arg = line + 5;
    for (int i = 0; i < MEAS_NCH; i++) {
      size_t n = strlen(meas_channels[i].name);
      if (strncmp(arg, meas_channels[i].name, n) == 0 && arg[n] == ' ' &&
          parse_ulong(arg + n, &v)) {
        idx = i;
        ohm = (double)v;
      }
    }
    if (idx >= 0 && eng_set_rtop(idx, ohm)) {
      out(ch, "OK RTOP %s=%.1f\r\n", meas_channels[idx].name, ohm);
    } else {
      out(ch, "ERR RTOP <T1..T5|REF> <1000..1000000>\r\n");
    }
  } else if (strcmp(line, "ADCDIAG?") == 0) {
    const eng_diag_t *d = eng_diag();
    out(ch, "ADCDIAG TIM=%luHz TPS=%lu N=%lu NPLC=%lu LINE=%luHz EXACT=%d NOM=%.3fus\r\n",
        (unsigned long)d->timer_hz, (unsigned long)d->ticks_per_sample,
        (unsigned long)d->samples, (unsigned long)d->nplc, (unsigned long)d->line_hz,
        d->exact, d->win_nom_us);
    out(ch, "ADCDIAG WIN=%.3fus MIN=%.3fus MAX=%.3fus WINDOWS=%lu OVR=%lu LATE=%lu "
            "TIMEOUTS=%lu CYCLES=%lu CYCLE=%lums\r\n",
        d->win_last_us, d->win_min_us, d->win_max_us, (unsigned long)d->windows,
        (unsigned long)d->ovr, (unsigned long)d->late, (unsigned long)d->timeouts,
        (unsigned long)d->cycles, (unsigned long)d->cycle_ms);
    out(ch, "ADCDIAG KER=%luHz PRESC=%lu ADCCLK=%luHz BOOST=%lu RES=16 SMP=%u.5 OVS=%lu "
            "CONV=%lu BURST=%.1fus\r\n",
        (unsigned long)d->kernel_hz, (unsigned long)d->presc, (unsigned long)d->adc_hz,
        (unsigned long)d->boost, (unsigned)(sm_smp_half[d->smp] / 2U), (unsigned long)d->ovs,
        (unsigned long)(d->samples * d->ovs), d->burst_us);
    out(ch, "ADCDIAG CAL=%lu CALERR=%lu CALAGE=%lus CALT=%.1fC OFS1=%lu OFS3=%lu "
            "LIN1=%08lX,%08lX,%08lX,%08lX,%08lX,%08lX\r\n",
        (unsigned long)d->cal_count, (unsigned long)d->cal_err,
        (unsigned long)((HAL_GetTick() - d->cal_ms) / 1000U), d->cal_temp,
        (unsigned long)d->ofs1, (unsigned long)d->ofs3,
        (unsigned long)d->lin1[0], (unsigned long)d->lin1[1], (unsigned long)d->lin1[2],
        (unsigned long)d->lin1[3], (unsigned long)d->lin1[4], (unsigned long)d->lin1[5]);
    out(ch, "ADCDIAG VREFINT=%.1f VREFINT_CAL=%u VDDA=%.5fV TS=%.1f TS_CAL1=%u@%dC "
            "TS_CAL2=%u@%dC TMCU=%.2fC\r\n",
        d->vrefint_code, (unsigned)meas_vrefint_cal(), d->vdda, d->ts_code,
        (unsigned)meas_ts_cal1(), meas_ts_cal1_temp(), (unsigned)meas_ts_cal2(),
        meas_ts_cal2_temp(), d->tmcu);
  } else if (strcmp(line, "ADCDIAG RESET") == 0) {
    eng_diag_reset();
    out(ch, "OK ADCDIAG RESET\r\n");
  } else if (strcmp(line, "OVS?") == 0) {
    out(ch, "OVS %lu\r\n", (unsigned long)eng_ovs());
  } else if (strncmp(line, "OVS ", 4) == 0) {
    unsigned long v;
    if (parse_ulong(line + 4, &v) && eng_set_ovs((uint32_t)v)) {
      out(ch, "OK OVS %lu\r\n", v);
    } else {
      out(ch, "ERR OVS: power of 2, burst must fit the trigger period\r\n");
    }
  } else if (strcmp(line, "SPP?") == 0) {
    out(ch, "SPP %lu\r\n", (unsigned long)eng_spp());
  } else if (strncmp(line, "SPP ", 4) == 0) {
    unsigned long v;
    if (parse_ulong(line + 4, &v) && eng_set_spp((uint32_t)v)) {
      out(ch, "OK SPP %lu\r\n", v);
    } else {
      out(ch, "ERR SPP: 16, 32, 64 or 128\r\n");
    }
  } else if (strcmp(line, "ADCCAL") == 0) {
    eng_request_cal();
    out(ch, "OK ADCCAL after current cycle\r\n");
  } else if (strcmp(line, "SENSDIAG?") == 0) {
    for (int b = 0; b < OW_NBUS; b++) {
      out(ch, "OWBUS%d PIN=%s EN=%d LINE=%d BUS_LOW=%lu NO_PRESENCE=%lu TIMEOUTS=%lu\r\n", b,
          ow_bus_pin(b), ow_bus_enabled(b), ow_line_level(b), (unsigned long)ds.bus[b].bus_low,
          (unsigned long)ds.bus[b].no_presence, (unsigned long)ds.bus[b].timeouts);
    }
    out(ch, "DS CYCLES=%lu SENSORS=%d\r\n", (unsigned long)ds.seq, ds.count);
    for (int i = 0; i < ds.count; i++) {
      const ds_sensor_t *d = &ds.s[i];
      char rom[17];
      print_rom(rom, sizeof(rom), d->rom);
      out(ch, "DS%d ROM=%s BUS=%u ST=%s OK=%lu CRC=%lu RETRY=%lu POR=%lu ZERO=%lu FAIL=%lu\r\n",
          i, rom, (unsigned)d->bus, ds_status_str(d->status), (unsigned long)d->n_ok,
          (unsigned long)d->n_crc, (unsigned long)d->n_retry, (unsigned long)d->n_por,
          (unsigned long)d->n_zero, (unsigned long)d->n_fail);
    }
    const dht22_stats_t *hs = dht22_stats();
    out(ch, "DHT22 READS=%lu OK=%lu LINE_LOW=%lu NO_RESP=%lu TIMEOUT=%lu CRC=%lu FRAME=%lu "
            "FALLS=%lu AGE=%lums\r\n",
        (unsigned long)hs->reads, (unsigned long)hs->ok, (unsigned long)hs->line_low,
        (unsigned long)hs->no_resp, (unsigned long)hs->timeout, (unsigned long)hs->crc,
        (unsigned long)hs->frame, (unsigned long)hs->last_falls,
        (unsigned long)(HAL_GetTick() - dht22_last()->t_ms));
  } else if (strcmp(line, "OW?") == 0) {
    job_request(ch, JOB_OW);
  } else if (strcmp(line, "TEMP?") == 0) {
    job_request(ch, JOB_TEMP);
  } else if (strcmp(line, "DHT?") == 0) {
    job_request(ch, JOB_DHT);
  } else if (strcmp(line, "DFU") == 0) {
    out(ch, "OK DFU: jumping to ST bootloader\r\n");
    dfu_pending = 1;
  } else if (strcmp(line, "PING") == 0) {
    out(ch, "PONG\r\n");
  } else if (strncmp(line, "LEDTEST", 7) == 0) {
    uint32_t ms;
    if (led_test_parse(line, &ms) != 0) {
      out(ch, "ERR LEDTEST [MEAS [1..%lu]]\r\n", (unsigned long)LED_TEST_MAX_S);
    } else {
      led_test_ms = ms;
      led_test_t0 = HAL_GetTick();
      if (led_test_t0 == 0U) {
        led_test_t0 = 1U;
      }
      out(ch, "OK LEDTEST: D2 MEAS (PD%lu) on %lu s\r\n", (unsigned long)LED_MEAS_PIN_NUM,
          (unsigned long)(ms / 1000U));
    }
  } else if (strcmp(line, "PINSWEEP") == 0) {
    out(ch, "OK PINSWEEP: %u steps x %lu s, one pin = 1, others = 0\r\n", pinsweep_count,
        (unsigned long)(PINSWEEP_STEP_MS / 1000U));
    sweep_start(ch);
  } else if (strcmp(line, "CALCORRUPT A") == 0 || strcmp(line, "CALCORRUPT B") == 0) {
    /* Испытание хранилища: копия портится во flash, текущие калибровки в ОЗУ не меняются;
     * при следующем запуске загрузится другая копия (или заводские значения) */
    char c = line[11];
    if (scpi_dev_cal_corrupt(c == 'A' ? 0 : 1) == 0) {
      out(ch, "OK CALCORRUPT %c (seen after reboot)\r\n", c);
    } else {
      out(ch, "ERR CALCORRUPT: no flash\r\n");
    }
  } else if (strcmp(line, "GPIO?") == 0) {
    /* Фактическое состояние выводов индикации: MODER (0 вход, 1 выход, 2 AF, 3 аналог), ODR, IDR */
    out(ch, "LED_MEAS=PD%lu; PD1 MODER=%lu ODR=%lu IDR=%lu; PD2 MODER=%lu ODR=%lu IDR=%lu; "
        "PE3 MODER=%lu ODR=%lu IDR=%lu\r\n", (unsigned long)LED_MEAS_PIN_NUM,
        (unsigned long)((GPIOD->MODER >> 2) & 3U), (unsigned long)((GPIOD->ODR >> 1) & 1U),
        (unsigned long)((GPIOD->IDR >> 1) & 1U), (unsigned long)((GPIOD->MODER >> 4) & 3U),
        (unsigned long)((GPIOD->ODR >> 2) & 1U), (unsigned long)((GPIOD->IDR >> 2) & 1U),
        (unsigned long)((GPIOE->MODER >> 6) & 3U), (unsigned long)((GPIOE->ODR >> 3) & 1U),
        (unsigned long)((GPIOE->IDR >> 3) & 1U));
  } else if (strcmp(line, "HELP") == 0 || strcmp(line, "?") == 0) {
    out(ch, "*IDN?  INFO?  USB?  COMM?  FAULT?  ADC?  REF?  OW?  TEMP?  DHT?  DFU  PING  HELP  "
            "NTC?  NPLC?  NPLC n  LINE?  LINE 50|60  RTOP?  RTOP ch ohm  ADCDIAG?  ADCDIAG RESET  "
            "OVS?  OVS n  ADCCAL  LEDTEST [MEAS [s]]  GPIO?  PINSWEEP  CALCORRUPT A|B\r\n");
#ifdef HSL_DEBUG_CMDS
  } else if (strcmp(line, "DBG:HANG") == 0) {
    out(ch, "OK hanging, watchdog reset in %lums\r\n", (unsigned long)WDG_TIMEOUT_MS);
    hang_pending = 1;
#endif
  } else {
    out(ch, "ERR unknown command\r\n");
  }
}

/* 1 — кварц запущен, 240 МГц; 0 — работа от HSI 64 МГц */
static int SystemClock_Config(void)
{
  RCC_OscInitTypeDef osc = {0};
  RCC_ClkInitTypeDef clk = {0};

  HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY);
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);
  while (!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

  osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  osc.HSEState = RCC_HSE_ON;
  osc.PLL.PLLState = RCC_PLL_ON;
  osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  osc.PLL.PLLM = 5;
  osc.PLL.PLLN = 96;
  osc.PLL.PLLP = 2;
  osc.PLL.PLLQ = 10;
  osc.PLL.PLLR = 2;
  osc.PLL.PLLRGE = RCC_PLL1VCIRANGE_2;
  osc.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
  osc.PLL.PLLFRACN = 0;

  if (HAL_RCC_OscConfig(&osc) == HAL_OK) {
    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2 |
                    RCC_CLOCKTYPE_D3PCLK1 | RCC_CLOCKTYPE_D1PCLK1;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.SYSCLKDivider = RCC_SYSCLK_DIV1;
    clk.AHBCLKDivider = RCC_HCLK_DIV2;     /* 120 МГц */
    clk.APB3CLKDivider = RCC_APB3_DIV2;    /* 60 МГц (в пределах VOS2 <= 75 МГц) */
    clk.APB1CLKDivider = RCC_APB1_DIV2;
    clk.APB2CLKDivider = RCC_APB2_DIV2;
    clk.APB4CLKDivider = RCC_APB4_DIV2;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2) == HAL_OK) {
      usb_clock_from_hsi48 = 0;
      return 1;
    }
  }

  /* Запасной вариант: HSI 64 МГц, USB от HSI48 с подстройкой по SOF */
  osc.OscillatorType = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_HSI48 |
                       RCC_OSCILLATORTYPE_HSE;
  osc.HSIState = RCC_HSI_DIV1;
  osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  osc.HSI48State = RCC_HSI48_ON;
  osc.HSEState = RCC_HSE_OFF;
  osc.PLL.PLLState = RCC_PLL_NONE;
  HAL_RCC_OscConfig(&osc);

  clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                  RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2 |
                  RCC_CLOCKTYPE_D3PCLK1 | RCC_CLOCKTYPE_D1PCLK1;
  clk.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  clk.SYSCLKDivider = RCC_SYSCLK_DIV1;
  clk.AHBCLKDivider = RCC_HCLK_DIV1;
  clk.APB3CLKDivider = RCC_APB3_DIV1;
  clk.APB1CLKDivider = RCC_APB1_DIV1;
  clk.APB2CLKDivider = RCC_APB2_DIV1;
  clk.APB4CLKDivider = RCC_APB4_DIV1;
  HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_1);

  RCC_CRSInitTypeDef crs = {0};
  __HAL_RCC_CRS_CLK_ENABLE();
  crs.Prescaler = RCC_CRS_SYNC_DIV1;
  crs.Source = RCC_CRS_SYNC_SOURCE_USB2;
  crs.Polarity = RCC_CRS_SYNC_POLARITY_RISING;
  crs.ReloadValue = __HAL_RCC_CRS_RELOADVALUE_CALCULATE(48000000U, 1000U);
  crs.ErrorLimitValue = 34U;
  crs.HSI48CalibrationValue = 32U;
  HAL_RCCEx_CRSConfig(&crs);

  usb_clock_from_hsi48 = 1;
  return 0;
}

static void GPIO_Init(void)
{
  GPIO_InitTypeDef g = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOE_CLK_ENABLE();

  led_write_bp(0);                    /* погасить до включения выхода */
  led_write_meas(0);

  g.Mode = GPIO_MODE_OUTPUT_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  g.Pin = LED_BP_PIN;
  HAL_GPIO_Init(LED_BP_PORT, &g);
  g.Pin = LED_MEAS_PIN;
  HAL_GPIO_Init(LED_MEAS_PORT, &g);
}

/* Фатальный сбой: тройная вспышка D2 и LED_BP (приоритет 1) по CYCCNT, пока IWDG не сбросит */
void Error_Handler(void)
{
  __disable_irq();
  led.fatal = 1;
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  uint32_t cpm = SystemCoreClock / 1000U;
  uint32_t ms = 0, c0 = DWT->CYCCNT;
  for (;;) {
    uint32_t dc = DWT->CYCCNT - c0;
    if (dc >= cpm) {
      c0 += cpm;
      ms++;
    }
    int on = led_level(&led, ms);
    led_write_meas(on);
    led_write_bp(on);
  }
}
