/*
 * Модульные тесты разбора SCPI (scpi.c): таблица случаев «строка -> ответ, ошибки, выполненные
 * команды» плюс отдельные проверки очереди ошибок, *CLS, переполнения ответа и распознавания
 * SCPI среди старых команд.
 */
#include <stdio.h>
#include <string.h>
#include "minitest.h"
#include "scpi.h"

/* ---------- имитация прибора ---------- */

static const char *const names[SCPI_CMD_COUNT] = {
  [SCPI_CMD_IDN] = "IDN", [SCPI_CMD_RST] = "RST", [SCPI_CMD_CLS] = "CLS",
  [SCPI_CMD_SYST_ERR] = "ERR?", [SCPI_CMD_SYST_ERR_COUNT] = "ERRCOUNT?",
  [SCPI_CMD_MEAS_Q] = "MEAS?", [SCPI_CMD_FETC_Q] = "FETC?",
  [SCPI_CMD_FETC_STAT_Q] = "FETC:STAT?", [SCPI_CMD_FETC_RAW_Q] = "FETC:RAW?",
  [SCPI_CMD_INIT] = "INIT", [SCPI_CMD_INIT_CONT] = "CONT", [SCPI_CMD_INIT_CONT_Q] = "CONT?",
  [SCPI_CMD_TRIG_TIM] = "TIM", [SCPI_CMD_TRIG_TIM_Q] = "TIM?",
  [SCPI_CMD_ROUT_SCAN] = "SCAN", [SCPI_CMD_ROUT_SCAN_Q] = "SCAN?",
  [SCPI_CMD_SENS_NPLC] = "NPLC", [SCPI_CMD_SENS_NPLC_Q] = "NPLC?",
  [SCPI_CMD_SENS_LINE] = "LINE", [SCPI_CMD_SENS_LINE_Q] = "LINE?",
  [SCPI_CMD_OWIR_SCAN] = "OWSCAN", [SCPI_CMD_OWIR_LIST_Q] = "OWLIST?",
  [SCPI_CMD_OWIR_MAP] = "OWMAP", [SCPI_CMD_OWIR_MAP_Q] = "OWMAP?",
  [SCPI_CMD_CAL_RTOP] = "RTOP", [SCPI_CMD_CAL_RTOP_Q] = "RTOP?",
  [SCPI_CMD_CAL_BETA] = "BETA", [SCPI_CMD_CAL_BETA_Q] = "BETA?",
  [SCPI_CMD_CAL_STOR] = "STOR", [SCPI_CMD_CAL_DEF] = "DEF",
  [SCPI_CMD_CAL_ADC_CS] = "ADCCS", [SCPI_CMD_CAL_ADC_CS_Q] = "ADCCS?",
  [SCPI_CMD_CAL_ADC_QR] = "ADCQR", [SCPI_CMD_CAL_ADC_QR_Q] = "ADCQR?",
  [SCPI_CMD_SENS_CORR] = "CORR", [SCPI_CMD_SENS_CORR_Q] = "CORR?",
  [SCPI_CMD_DIAG_Q] = "DIAG?", [SCPI_CMD_DIAG_REF_Q] = "REF?",
  [SCPI_CMD_SYST_LED] = "LED", [SCPI_CMD_SYST_LED_Q] = "LED?",
  [SCPI_CMD_SYST_DFU] = "DFU", [SCPI_CMD_SYST_REB] = "REB",
};

static const char *const led_names[] = { "AUTO", "OFF", "IDENT" };

typedef struct {
  double nplc, tim;
  int    line, cont, led;
  int    defer_meas;
  char   log[512];
} fake_t;

static void fake_reset(fake_t *f)
{
  f->nplc = 1.0;
  f->tim = 1.0;
  f->line = 50;
  f->cont = 0;
  f->led = 0;
}

static size_t fmt_entry(char *b, size_t n, const scpi_cmd_t *c)
{
  size_t len = (size_t)snprintf(b, n, "%s", names[c->id] ? names[c->id] : "?");
  for (int i = 0; i < c->np && len < n; i++) {
    const scpi_param_t *p = &c->p[i];
    switch (p->type) {
      case 'N': len += (size_t)snprintf(b + len, n - len, " %g", p->num); break;
      case 'I':
      case 'B': len += (size_t)snprintf(b + len, n - len, " %ld", p->ival); break;
      case 'E': len += (size_t)snprintf(b + len, n - len, " e%d", p->enum_idx); break;
      case 'L':
        len += (size_t)snprintf(b + len, n - len, " @");
        for (int k = 0; k < p->nch && len < n; k++) {
          len += (size_t)snprintf(b + len, n - len, k ? ",%u" : "%u", (unsigned)p->ch[k]);
        }
        break;
      case 'R':
        if (p->rom_none) {
          len += (size_t)snprintf(b + len, n - len, " NONE");
        } else {
          len += (size_t)snprintf(b + len, n - len, " ");
          for (int k = 0; k < 8 && len < n; k++) {
            len += (size_t)snprintf(b + len, n - len, "%02X", p->rom[k]);
          }
        }
        break;
      default: break;
    }
  }
  return len;
}

static int fake_exec(void *user, const scpi_cmd_t *c, scpi_out_t *out)
{
  fake_t *f = (fake_t *)user;
  char e[160];
  fmt_entry(e, sizeof(e), c);
  size_t l = strlen(f->log);
  snprintf(f->log + l, sizeof(f->log) - l, "%s%s", l ? ";" : "", e);

  if (c->id == SCPI_CMD_MEAS_Q && f->defer_meas) {
    return SCPI_DEFER;
  }
  switch (c->id) {
    case SCPI_CMD_IDN:         scpi_printf(out, "HSL,TMP-H750,0,0.9"); return 0;
    case SCPI_CMD_RST:         fake_reset(f); return 0;
    case SCPI_CMD_SENS_NPLC:
      if (c->p[0].num < 1.0 || c->p[0].num > 10.0) return SCPI_E_RANGE;
      f->nplc = c->p[0].num;
      return 0;
    case SCPI_CMD_SENS_NPLC_Q: scpi_printf(out, "%g", f->nplc); return 0;
    case SCPI_CMD_SENS_LINE:   f->line = c->p[0].enum_idx ? 60 : 50; return 0;
    case SCPI_CMD_SENS_LINE_Q: scpi_printf(out, "%d", f->line); return 0;
    case SCPI_CMD_INIT_CONT:   f->cont = (int)c->p[0].ival; return 0;
    case SCPI_CMD_INIT_CONT_Q: scpi_printf(out, "%d", f->cont); return 0;
    case SCPI_CMD_SYST_LED:    f->led = c->p[0].enum_idx; return 0;
    case SCPI_CMD_SYST_LED_Q:  scpi_printf(out, "%s", led_names[f->led]); return 0;
    case SCPI_CMD_TRIG_TIM:
      if (c->p[0].num <= 0.0) return SCPI_E_RANGE;
      f->tim = c->p[0].num;
      return 0;
    case SCPI_CMD_TRIG_TIM_Q:  scpi_printf(out, "%g", f->tim); return 0;
    case SCPI_CMD_CAL_DEF:     return 301;              /* приборная ошибка: проверка передачи */
    default:
      if (c->query) {
        scpi_printf(out, "%s", e);
      }
      return 0;
  }
}

/* ---------- таблица случаев ---------- */

typedef struct {
  const char *in;
  const char *resp;
  const char *errs;   /* коды через «,», по порядку очереди */
  const char *log;    /* выполненные команды через «;» */
} case_t;

#define IDN "HSL,TMP-H750,0,0.9"
#define ERR0 "0,\"No error\""

static const case_t cases[] = {
  /* общие команды */
  { "*IDN?",                   IDN, "", "IDN" },
  { "*idn?",                   IDN, "", "IDN" },
  { "*Idn?",                   IDN, "", "IDN" },
  { "   *IDN?   ",             IDN, "", "IDN" },
  { "*IDN",                    "", "-113", "" },
  { "*RST",                    "", "", "RST" },
  { "*CLS",                    "", "", "CLS" },
  { "*FOO",                    "", "-113", "" },
  { "*FOO?",                   "", "-113", "" },
  { "*IDN? 5",                 "", "-108", "" },
  { "*RST 1",                  "", "-108", "" },
  { "",                        "", "", "" },
  { "   ",                     "", "", "" },
  /* заголовки: короткая и полная форма, регистр */
  { ":SENS:NPLC 5",            "", "", "NPLC 5" },
  { ":SENSE:NPLC 5",           "", "", "NPLC 5" },
  { ":sense:nplc 5",           "", "", "NPLC 5" },
  { ":SENSe:NPLC 5",           "", "", "NPLC 5" },
  { "SENS:NPLC 5",             "", "", "NPLC 5" },
  { ":SEN:NPLC 5",             "", "-113", "" },
  { ":SENSES:NPLC 5",          "", "-113", "" },
  { ":SENSEX:NPLC 5",          "", "-113", "" },
  { ":SENS:NPL 5",             "", "-113", "" },
  { ":NPLC 5",                 "", "-113", "" },
  { ":FOO",                    "", "-113", "" },
  { ":SENS",                   "", "-113", "" },
  { ":SENS?",                  "", "-113", "" },
  { ":A:B:C:D:E:F:G",          "", "-113", "" },
  /* недопустимые символы и пустые узлы */
  { ":SENS!:NPLC 5",           "", "-102", "" },
  { ":SENS:NP?LC 5",           "", "-102", "" },
  { ":SENS::NPLC 5",           "", "-102", "" },
  { ":SENS:NPLC: 5",           "", "-102", "" },
  { "::SENS:NPLC 5",           "", "-102", "" },
  { ":SENS:*NPLC 5",           "", "-102", "" },
  { ":SENS:NPLC?? ",           "", "-102", "" },
  /* числа */
  { ":SENS:NPLC 10",           "", "", "NPLC 10" },
  { ":SENS:NPLC 1e1",          "", "", "NPLC 10" },
  { ":SENS:NPLC 1.0E+1",       "", "", "NPLC 10" },
  { ":SENS:NPLC +5",           "", "", "NPLC 5" },
  { ":SENS:NPLC 2.5",          "", "", "NPLC 2.5" },
  { ":SENS:NPLC    5   ",      "", "", "NPLC 5" },
  { ":SENS:NPLC 0",            "", "-222", "NPLC 0" },
  { ":SENS:NPLC 11",           "", "-222", "NPLC 11" },
  { ":SENS:NPLC -1",           "", "-222", "NPLC -1" },
  { ":SENS:NPLC .5",           "", "-222", "NPLC 0.5" },
  { ":SENS:NPLC",              "", "-109", "" },
  { ":SENS:NPLC abc",          "", "-102", "" },
  { ":SENS:NPLC 5e",           "", "-102", "" },
  { ":SENS:NPLC 5V",           "", "-102", "" },
  { ":SENS:NPLC 1234567890123456789012345", "", "-102", "" },
  { ":SENS:NPLC 5,6",          "", "-108", "" },
  { ":SENS:NPLC 5,",           "", "-108", "" },
  { ":SENS:NPLC?",             "1", "", "NPLC?" },
  { ":SENS:NPLC? 5",           "", "-108", "" },
  { ":TRIG:TIM 2.5",           "", "", "TIM 2.5" },
  { ":TRIGGER:TIMER 0",        "", "-222", "TIM 0" },
  { ":TRIG:TIM?",              "1", "", "TIM?" },
  /* перечисления */
  { ":SENS:LINE 50",           "", "", "LINE e0" },
  { ":SENS:LINE 60",           "", "", "LINE e1" },
  { ":SENS:LINE 55",           "", "-224", "" },
  { ":SENS:LINE 500",          "", "-224", "" },
  { ":SENS:LINE?",             "50", "", "LINE?" },
  { ":SYST:LED AUTO",          "", "", "LED e0" },
  { ":SYST:LED off",           "", "", "LED e1" },
  { ":SYSTEM:LED Ident",       "", "", "LED e2" },
  { ":SYST:LED BLINK",         "", "-224", "" },
  { ":SYST:LED",               "", "-109", "" },
  { ":SYST:LED?",              "AUTO", "", "LED?" },
  /* логические */
  { ":INIT:CONT ON",           "", "", "CONT 1" },
  { ":INIT:CONT off",          "", "", "CONT 0" },
  { ":INIT:CONT 1",            "", "", "CONT 1" },
  { ":INIT:CONT 0",            "", "", "CONT 0" },
  { ":INIT:CONT 2",            "", "-224", "" },
  { ":INIT:CONT YES",          "", "-224", "" },
  { ":INITIATE:CONTINUOUS?",   "0", "", "CONT?" },
  { ":INIT",                   "", "", "INIT" },
  { ":INIT:IMM",               "", "", "INIT" },
  { ":INITIATE:IMMEDIATE",     "", "", "INIT" },
  { ":INIT 1",                 "", "-108", "" },
  /* :SYSTem:ERRor */
  { ":SYST:ERR?",              ERR0, "", "" },
  { ":SYST:ERR:NEXT?",         ERR0, "", "" },
  { ":SYSTEM:ERROR?",          ERR0, "", "" },
  { ":syst:err:coun?",         "0", "", "" },
  { ":SYST:ERR",               "", "-113", "" },
  { ":SYST:ERR?;ERR?",         ERR0 ";" ERR0, "", "" },
  /* списки каналов */
  { ":MEAS? (@101)",           "MEAS? @101", "", "MEAS? @101" },
  { ":MEAS? (@101:103)",       "MEAS? @101,102,103", "", "MEAS? @101,102,103" },
  { ":MEAS? (@101,201,301)",   "MEAS? @101,201,301", "", "MEAS? @101,201,301" },
  { ":MEAS? (@101:106,201:208)",
    "MEAS? @101,102,103,104,105,106,201,202,203,204,205,206,207,208", "",
    "MEAS? @101,102,103,104,105,106,201,202,203,204,205,206,207,208" },
  { ":MEAS? (@101:208)",
    "MEAS? @101,102,103,104,105,106,201,202,203,204,205,206,207,208", "",
    "MEAS? @101,102,103,104,105,106,201,202,203,204,205,206,207,208" },
  { ":MEAS? (@301:302)",       "MEAS? @301,302", "", "MEAS? @301,302" },
  { ":MEAS?",                  "MEAS?", "", "MEAS?" },
  { "MEAS? (@102)",            "MEAS? @102", "", "MEAS? @102" },
  { ":MEASURE? (@106)",        "MEAS? @106", "", "MEAS? @106" },
  { ":MEAS? (@107)",           "", "-222", "" },
  { ":MEAS? (@100:102)",       "", "-222", "" },
  { ":MEAS? (@303)",           "", "-222", "" },
  { ":MEAS? (@0)",             "", "-222", "" },
  { ":MEAS? (@103:101)",       "", "-102", "" },
  { ":MEAS? (@101,101)",       "", "-221", "" },
  { ":MEAS? (@101:103,102)",   "", "-221", "" },
  { ":MEAS? (@)",              "", "-102", "" },
  { ":MEAS? @101",             "", "-102", "" },
  { ":MEAS? (@101",            "", "-102", "" },
  { ":MEAS? (101)",            "", "-102", "" },
  { ":MEAS? (@101,)",          "", "-102", "" },
  { ":MEAS? (@,101)",          "", "-102", "" },
  { ":MEAS? (@101:)",          "", "-102", "" },
  { ":MEAS? (@:101)",          "", "-102", "" },
  { ":MEAS? (@ 101)",          "", "-102", "" },
  { ":MEAS? (@10111)",         "", "-102", "" },
  { ":MEAS? (@101;102)",       "", "-102", "" },
  { ":MEAS (@101)",            "", "-113", "" },
  { ":FETC? (@302)",           "FETC? @302", "", "FETC? @302" },
  { ":FETCH?",                 "FETC?", "", "FETC?" },
  { ":FETC:STAT? (@101)",      "FETC:STAT? @101", "", "FETC:STAT? @101" },
  { ":FETC:RAW?",              "FETC:RAW?", "", "FETC:RAW?" },
  { ":FETCH:RAW? (@201)",      "FETC:RAW? @201", "", "FETC:RAW? @201" },
  { ":ROUT:SCAN (@101:106)",   "", "", "SCAN @101,102,103,104,105,106" },
  { ":ROUTE:SCAN (@101,301)",  "", "", "SCAN @101,301" },
  { ":ROUT:SCAN",              "", "-109", "" },
  { ":ROUT:SCAN (@101),(@102)", "", "-108", "" },
  { ":ROUT:SCAN?",             "SCAN?", "", "SCAN?" },
  { ":ROUT:SCAN (@101:106,201:208,301,302)", "",  "",
    "SCAN @101,102,103,104,105,106,201,202,203,204,205,206,207,208,301,302" },
  /* 1-Wire */
  { ":SENS:OWIR:SCAN",         "", "", "OWSCAN" },
  { ":SENSE:OWIRE:LIST?",      "OWLIST?", "", "OWLIST?" },
  { ":SENS:OWIR:MAP 1,28FF641E0B160340", "", "", "OWMAP 1 28FF641E0B160340" },
  { ":SENS:OWIR:MAP 1, 28ff641e0b160340", "", "", "OWMAP 1 28FF641E0B160340" },
  { ":SENS:OWIR:MAP 2,NONE",   "", "", "OWMAP 2 NONE" },
  { ":SENS:OWIR:MAP 1,28FF641E0B16034", "", "-102", "" },
  { ":SENS:OWIR:MAP 1,28FF641E0B16034G", "", "-102", "" },
  { ":SENS:OWIR:MAP 1,28FF641E0B1603400", "", "-102", "" },
  { ":SENS:OWIR:MAP 1.5,NONE", "", "-222", "" },
  { ":SENS:OWIR:MAP 1",        "", "-109", "" },
  { ":SENS:OWIR:MAP?",         "OWMAP?", "", "OWMAP?" },
  { ":SENS:OWIR:MAP? 3",       "OWMAP? 3", "", "OWMAP? 3" },
  /* калибровка */
  { ":CAL:RTOP 10000",         "", "", "RTOP 10000" },
  { ":CAL:RTOP 10000,(@101)",  "", "", "RTOP 10000 @101" },
  { ":CAL:RTOP 10000,(@109)",  "", "-222", "" },
  { ":CAL:RTOP",               "", "-109", "" },
  { ":CAL:RTOP?",              "RTOP?", "", "RTOP?" },
  { ":CAL:RTOP? (@102)",       "RTOP? @102", "", "RTOP? @102" },
  { ":CAL:ADC:CS 4.2",         "", "", "ADCCS 4.2" },
  { ":CAL:ADC:CS?",            "ADCCS?", "", "ADCCS?" },
  { ":CAL:ADC:QR 0.196",       "", "", "ADCQR 0.196" },
  { ":CAL:ADC:QR?",            "ADCQR?", "", "ADCQR?" },
  { ":SENS:CORR ON",           "", "", "CORR 1" },
  { ":SENS:CORR OFF",          "", "", "CORR 0" },
  { ":SENS:CORR?",             "CORR?", "", "CORR?" },
  { ":CAL:BETA 3950,25",       "", "", "BETA 3950 25" },
  { ":CAL:BETA 3950,25,(@101:103)", "", "", "BETA 3950 25 @101,102,103" },
  { ":CAL:BETA 3950",          "", "-109", "" },
  { ":CAL:BETA 3950,25,(@101),5", "", "-108", "" },
  { ":CAL:BETA 3950,,(@101)",  "", "-102", "" },
  { ":CALIBRATION:STORE",      "", "", "STOR" },
  { ":CAL:STOR 1",             "", "-108", "" },
  { ":CAL:DEF",                "", "301", "DEF" },
  /* диагностика и система */
  { ":DIAG?",                  "DIAG?", "", "DIAG?" },
  { ":DIAGNOSTIC:REF?",        "REF?", "", "REF?" },
  { ":DIAG:REF? 10",           "REF? 10", "", "REF? 10" },
  { ":DIAG:REF? x",            "", "-102", "" },
  { ":DIAG:REF? 2.5",          "", "-222", "" },
  { ":SYST:DFU",               "", "", "DFU" },
  { ":SYST:REB",               "", "", "REB" },
  { ":SYSTEM:REBOOT",          "", "", "REB" },
  /* составные сообщения и относительный путь */
  { ":SENS:NPLC 3;:SENS:NPLC?",   "3", "", "NPLC 3;NPLC?" },
  { ":SENS:NPLC 3;NPLC?",         "3", "", "NPLC 3;NPLC?" },
  { ":SENS:NPLC 3;LINE 60;LINE?", "60", "", "NPLC 3;LINE e1;LINE?" },
  { ":SENS:NPLC 5;NPLC?;LINE?",   "5;50", "", "NPLC 5;NPLC?;LINE?" },
  { ":SENS:NPLC 3;:SYST:LED OFF;LED?", "OFF", "", "NPLC 3;LED e1;LED?" },
  { "*IDN?;:SENS:NPLC?",          IDN ";1", "", "IDN;NPLC?" },
  { ":SENS:NPLC?;*IDN?;NPLC?",    "1;" IDN ";1", "", "NPLC?;IDN;NPLC?" },
  { ":MEAS? (@101) ; *IDN?",      "MEAS? @101;" IDN, "", "MEAS? @101;IDN" },
  { ":INIT:CONT ON;:INIT:CONT?;*RST;:INIT:CONT?", "1;0", "", "CONT 1;CONT?;RST;CONT?" },
  { ":SENS:OWIR:SCAN;LIST?",      "OWLIST?", "", "OWSCAN;OWLIST?" },
  { ":SENS:NPLC 3;:NPLC?",        "", "-113", "NPLC 3" },
  { ":SENS:NPLC 3;SENS:NPLC?",    "", "-113", "NPLC 3" },
  { "*IDN?;*IDN?;*IDN?;*IDN?",    IDN ";" IDN ";" IDN ";" IDN, "", "IDN;IDN;IDN;IDN" },
  { "*IDN?;*IDN?;*IDN?;*IDN?;*IDN?", "", "-100", "" },
  { ":SENS:NPLC 2;:SENS:LINE 60;:SYST:LED OFF;:INIT:CONT ON;*RST", "", "-100", "" },
  { "*IDN?;",                     IDN, "-102", "IDN" },
  { ";*IDN?",                     "", "-102", "" },
  { "*IDN?;;*IDN?",               IDN, "-102", "IDN" },
  { ":SENS:NPLC 2;:FOO;:SENS:LINE 60", "", "-113", "NPLC 2" },
  { ":SENS:NPLC 20;:SENS:LINE 60", "", "-222", "NPLC 20;LINE e1" },
  { ":CAL:DEF;:SENS:NPLC?",       "1", "301", "DEF;NPLC?" },
  { ":SENS:NPLC 2;:SENS:LINE 55;NPLC 3", "", "-224", "NPLC 2" },
  { ":SENS:NPLC 2;:FOO;:SYST:ERR?", "", "-113", "NPLC 2" },
  { ":FOO;:SYST:ERR?",            "", "-113", "" },
  { ":CAL:STOR;:CAL:DEF;:DIAG?",  "DIAG?", "301", "STOR;DEF;DIAG?" },
  { ":MEAS? (@101:103);:FETC? (@201)", "MEAS? @101,102,103;FETC? @201", "",
    "MEAS? @101,102,103;FETC? @201" },
};

#define NCASES (sizeof(cases) / sizeof(cases[0]))

static void drain(scpi_t *s, char *b, size_t n)
{
  size_t len = 0;
  b[0] = '\0';
  int e;
  while ((e = scpi_pop_error(s)) != 0 && len < n) {
    len += (size_t)snprintf(b + len, n - len, "%s%d", len ? "," : "", e);
  }
}

static int run_case(const case_t *c)
{
  fake_t f;
  scpi_t s;
  char resp[512], errs[128];
  memset(&f, 0, sizeof(f));
  fake_reset(&f);
  scpi_init(&s, fake_exec, &f);
  int has = scpi_input(&s, c->in, resp, sizeof(resp));
  drain(&s, errs, sizeof(errs));
  int ok = 1;
  if (strcmp(resp, c->resp) != 0) {
    printf("  resp: \"%s\" expected \"%s\"\n", resp, c->resp);
    ok = 0;
  }
  if (has != (c->resp[0] != '\0')) {
    printf("  has_response %d\n", has);
    ok = 0;
  }
  if (strcmp(errs, c->errs) != 0) {
    printf("  errors: \"%s\" expected \"%s\"\n", errs, c->errs);
    ok = 0;
  }
  if (strcmp(f.log, c->log) != 0) {
    printf("  executed: \"%s\" expected \"%s\"\n", f.log, c->log);
    ok = 0;
  }
  return ok;
}

static void run_cases(void)
{
  for (size_t i = 0; i < NCASES; i++) {
    mt_tests++;
    mt_checks++;
    if (run_case(&cases[i])) {
      printf("ok   case %u: %s\n", (unsigned)i, cases[i].in);
    } else {
      mt_failures++;
      printf("FAIL case %u: %s\n", (unsigned)i, cases[i].in);
    }
  }
}

/* ---------- отдельные проверки ---------- */

static scpi_t g_s;
static fake_t g_f;
static char g_resp[512];

static void setup(void)
{
  memset(&g_f, 0, sizeof(g_f));
  fake_reset(&g_f);
  scpi_init(&g_s, fake_exec, &g_f);
}

static const char *in(const char *line)
{
  scpi_input(&g_s, line, g_resp, sizeof(g_resp));
  return g_resp;
}

MT_TEST(errq_fifo_order)
{
  setup();
  in(":FOO");
  in(":SENS:NPLC 0");
  in(":SENS:LINE 55");
  MT_ASSERT_EQ_INT(3, scpi_error_count(&g_s));
  MT_ASSERT(strcmp(in(":SYST:ERR:COUN?"), "3") == 0);
  MT_ASSERT(strcmp(in(":SYST:ERR?"), "-113,\"Undefined header\"") == 0);
  MT_ASSERT(strcmp(in(":SYST:ERR?"), "-222,\"Data out of range\"") == 0);
  MT_ASSERT(strcmp(in(":SYST:ERR?"), "-224,\"Illegal parameter value\"") == 0);
  MT_ASSERT(strcmp(in(":SYST:ERR?"), ERR0) == 0);
  MT_ASSERT_EQ_INT(0, scpi_error_count(&g_s));
}

MT_TEST(errq_overflow_350)
{
  setup();
  for (int i = 0; i < SCPI_ERRQ_LEN + 3; i++) {
    in(":FOO");
  }
  MT_ASSERT_EQ_INT(SCPI_ERRQ_LEN, scpi_error_count(&g_s));
  for (int i = 0; i < SCPI_ERRQ_LEN - 1; i++) {
    MT_ASSERT_EQ_INT(SCPI_E_UNDEF_HEADER, scpi_pop_error(&g_s));
  }
  MT_ASSERT_EQ_INT(SCPI_E_QUEUE_OVF, scpi_pop_error(&g_s));
  MT_ASSERT_EQ_INT(0, scpi_pop_error(&g_s));
}

MT_TEST(errq_exactly_full_no_overflow)
{
  setup();
  for (int i = 0; i < SCPI_ERRQ_LEN; i++) {
    in(":FOO");
  }
  for (int i = 0; i < SCPI_ERRQ_LEN; i++) {
    MT_ASSERT_EQ_INT(SCPI_E_UNDEF_HEADER, scpi_pop_error(&g_s));
  }
  MT_ASSERT_EQ_INT(0, scpi_pop_error(&g_s));
}

MT_TEST(errq_refills_after_overflow)
{
  setup();
  for (int i = 0; i < SCPI_ERRQ_LEN + 1; i++) {
    in(":FOO");
  }
  scpi_pop_error(&g_s);
  in(":SENS:NPLC 0");
  MT_ASSERT_EQ_INT(SCPI_ERRQ_LEN, scpi_error_count(&g_s));
  int last = 0, e;
  while ((e = scpi_pop_error(&g_s)) != 0) {
    last = e;
  }
  MT_ASSERT_EQ_INT(SCPI_E_RANGE, last);
}

MT_TEST(cls_clears_queue)
{
  setup();
  in(":FOO");
  in(":FOO");
  in("*CLS");
  MT_ASSERT_EQ_INT(0, scpi_error_count(&g_s));
  MT_ASSERT(strcmp(in(":SYST:ERR?"), ERR0) == 0);
  MT_ASSERT(strstr(g_f.log, "CLS") != NULL);
}

MT_TEST(push_zero_ignored)
{
  setup();
  scpi_push_error(&g_s, 0);
  MT_ASSERT_EQ_INT(0, scpi_error_count(&g_s));
}

MT_TEST(instrument_error_string)
{
  setup();
  in(":CAL:DEF");
  MT_ASSERT(strcmp(in(":SYST:ERR?"), "301,\"1-Wire bus stuck low\"") == 0);
  MT_ASSERT(strcmp(scpi_error_str(-350), "Queue overflow") == 0);
  MT_ASSERT(strcmp(scpi_error_str(12345), "Unknown error") == 0);
}

MT_TEST(response_overflow_reports_200)
{
  setup();
  char small[8];
  int has = scpi_input(&g_s, "*IDN?", small, sizeof(small));
  MT_ASSERT_EQ_INT(1, has);
  MT_ASSERT_EQ_INT(7, (int)strlen(small));
  MT_ASSERT_EQ_INT(SCPI_E_EXECUTION, scpi_pop_error(&g_s));
}

MT_TEST(long_line_rejected)
{
  setup();
  char line[200];
  memset(line, 'A', sizeof(line) - 1);
  line[0] = ':';
  line[sizeof(line) - 1] = '\0';
  MT_ASSERT_EQ_INT(0, scpi_input(&g_s, line, g_resp, sizeof(g_resp)));
  MT_ASSERT_EQ_INT(SCPI_E_COMMAND, scpi_pop_error(&g_s));
  MT_ASSERT(g_f.log[0] == '\0');
}

MT_TEST(state_persists_between_lines)
{
  setup();
  in(":SENS:NPLC 7");
  MT_ASSERT(strcmp(in(":SENS:NPLC?"), "7") == 0);
  in("*RST");
  MT_ASSERT(strcmp(in(":SENS:NPLC?"), "1") == 0);
}

MT_TEST(relative_path_does_not_persist_between_lines)
{
  setup();
  in(":SENS:NPLC 3");
  in("NPLC?");
  MT_ASSERT(g_resp[0] == '\0');
  MT_ASSERT_EQ_INT(SCPI_E_UNDEF_HEADER, scpi_pop_error(&g_s));
}

MT_TEST(no_exec_handler)
{
  scpi_t s;
  char r[64];
  scpi_init(&s, NULL, NULL);
  MT_ASSERT_EQ_INT(0, scpi_input(&s, ":SENS:NPLC 5", r, sizeof(r)));
  MT_ASSERT_EQ_INT(SCPI_E_UNDEF_HEADER, scpi_pop_error(&s));
  MT_ASSERT_EQ_INT(1, scpi_input(&s, ":SYST:ERR?", r, sizeof(r)));
  MT_ASSERT(strcmp(r, ERR0) == 0);
}

MT_TEST(is_scpi_detection)
{
  const char *yes[] = { "*IDN?", ":SENS:NPLC 5", "MEAS? (@101)", "meas?", "SYST:ERR?",
                        "sense:nplc 5", "CALibration:RTOP 1", "  :X", "DIAG?", "FETC:RAW?",
                        "ROUT:SCAN (@101)", "INIT", "TRIG:TIM 1", "SYSTEM:LED OFF" };
  const char *no[] = { "NTC?", "INFO?", "SENSDIAG?", "ADCDIAG?", "ADCDIAG RESET", "TEMP?",
                       "DHT?", "NPLC 5", "OVS 16", "ADCCAL", "HELP", "PING", "ADC?", "RTOP 1",
                       "LINE 50", "SCAN", "CALX", "SYSTEMS?", "" };
  for (size_t i = 0; i < sizeof(yes) / sizeof(yes[0]); i++) {
    MT_ASSERT(scpi_is_scpi(yes[i]) == 1);
    if (scpi_is_scpi(yes[i]) != 1) printf("    not scpi: %s\n", yes[i]);
  }
  for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++) {
    MT_ASSERT(scpi_is_scpi(no[i]) == 0);
    if (scpi_is_scpi(no[i]) != 0) printf("    scpi: %s\n", no[i]);
  }
}

MT_TEST(channel_valid_bounds)
{
  MT_ASSERT(!scpi_channel_valid(100));
  MT_ASSERT(scpi_channel_valid(101));
  MT_ASSERT(scpi_channel_valid(106));
  MT_ASSERT(!scpi_channel_valid(107));
  MT_ASSERT(!scpi_channel_valid(200));
  MT_ASSERT(scpi_channel_valid(201));
  MT_ASSERT(scpi_channel_valid(208));
  MT_ASSERT(!scpi_channel_valid(209));
  MT_ASSERT(scpi_channel_valid(301));
  MT_ASSERT(scpi_channel_valid(302));
  MT_ASSERT(!scpi_channel_valid(303));
}

MT_TEST(deferred_query)
{
  setup();
  g_f.defer_meas = 1;
  MT_ASSERT_EQ_INT(2, scpi_input(&g_s, ":MEAS? (@101)", g_resp, sizeof(g_resp)));
  MT_ASSERT(strcmp(g_resp, "") == 0);
  MT_ASSERT(strcmp(g_f.log, "MEAS? @101") == 0);
  MT_ASSERT_EQ_INT(0, scpi_error_count(&g_s));

  setup();
  g_f.defer_meas = 1;
  MT_ASSERT_EQ_INT(2, scpi_input(&g_s, "*IDN?;:MEAS? (@101:102)", g_resp, sizeof(g_resp)));
  MT_ASSERT(strcmp(g_resp, IDN ";") == 0);
  MT_ASSERT(strcmp(g_f.log, "IDN;MEAS? @101,102") == 0);

  setup();
  g_f.defer_meas = 1;
  MT_ASSERT_EQ_INT(2, scpi_input(&g_s, ":SENS:NPLC 2;:MEAS?;*IDN?", g_resp, sizeof(g_resp)));
  MT_ASSERT(strcmp(g_resp, "") == 0);
  MT_ASSERT(strcmp(g_f.log, "NPLC 2;MEAS?") == 0);     /* после отложенного — не выполняется */
  MT_ASSERT_EQ_INT(0, scpi_error_count(&g_s));

  setup();
  g_f.defer_meas = 1;
  MT_ASSERT_EQ_INT(0, scpi_input(&g_s, ":MEAS? (@107)", g_resp, sizeof(g_resp)));
  MT_ASSERT_EQ_INT(SCPI_E_RANGE, scpi_pop_error(&g_s));   /* ошибка разбора — до отложения */
}

MT_TEST(table_ids_unique_and_complete)
{
  int seen[SCPI_CMD_COUNT] = { 0 };
  int n = 0;
  for (const scpi_entry_t *e = scpi_table; e->pattern; e++) {
    MT_ASSERT(e->id > 0 && e->id < SCPI_CMD_COUNT);
    if (e->id > 0 && e->id < SCPI_CMD_COUNT) {
      MT_ASSERT_EQ_INT(0, seen[e->id]);
      seen[e->id] = 1;
    }
    n++;
  }
  MT_ASSERT_EQ_INT(SCPI_CMD_COUNT - 1, n);
}

int main(void)
{
  run_cases();
  MT_RUN(errq_fifo_order);
  MT_RUN(errq_overflow_350);
  MT_RUN(errq_exactly_full_no_overflow);
  MT_RUN(errq_refills_after_overflow);
  MT_RUN(cls_clears_queue);
  MT_RUN(push_zero_ignored);
  MT_RUN(instrument_error_string);
  MT_RUN(response_overflow_reports_200);
  MT_RUN(long_line_rejected);
  MT_RUN(state_persists_between_lines);
  MT_RUN(relative_path_does_not_persist_between_lines);
  MT_RUN(no_exec_handler);
  MT_RUN(is_scpi_detection);
  MT_RUN(channel_valid_bounds);
  MT_RUN(deferred_query);
  MT_RUN(table_ids_unique_and_complete);
  return MT_REPORT();
}
