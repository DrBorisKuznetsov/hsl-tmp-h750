/*
 * Разбор команд SCPI (основа этапа 4): заголовки с короткой и полной формой мнемоник,
 * необязательные узлы, составные сообщения через «;» (до SCPI_MAX_CMDS команд, относительный
 * путь как в SCPI 1999), параметры (числа, ON/OFF/1/0, перечисления, списки каналов (@...),
 * ROM 1-Wire), очередь ошибок FIFO на SCPI_ERRQ_LEN записей (-350 при переполнении).
 *
 * Модуль не обращается к железу: команды выполняет функция exec, переданная в scpi_init();
 * таблица команд — scpi_table[] (scpi.c). *CLS и :SYSTem:ERRor... обрабатываются здесь же.
 */
#ifndef SCPI_H
#define SCPI_H

#include <stddef.h>
#include <stdint.h>

#define SCPI_MAX_CMDS    4
#define SCPI_ERRQ_LEN    8
#define SCPI_MAX_PARAMS  4
#define SCPI_MAX_CH      32
#define SCPI_TOKEN_LEN   24

/* Коды ошибок SCPI и приборные */
#define SCPI_E_NONE          0
#define SCPI_E_COMMAND       (-100)
#define SCPI_E_SYNTAX        (-102)
#define SCPI_E_PARAM_NOT_ALLOWED (-108)
#define SCPI_E_MISSING_PARAM (-109)
#define SCPI_E_UNDEF_HEADER  (-113)
#define SCPI_E_EXECUTION     (-200)
#define SCPI_E_SETTINGS      (-221)
#define SCPI_E_RANGE         (-222)
#define SCPI_E_ILLEGAL_VALUE (-224)
#define SCPI_E_MASS_STORAGE  (-250)
#define SCPI_E_SYSTEM        (-310)
#define SCPI_E_QUEUE_OVF     (-350)
#define SCPI_E_QUERY_INTR    (-410)

/* exec: запрос будет выполнен позже (MEAS?): разбор строки останавливается, ответ —
 * то, что накоплено в resp (с «;» в конце, если он не пуст), плюс данные отложенного запроса */
#define SCPI_DEFER           1000

/* Идентификаторы команд */
enum {
  SCPI_CMD_IDN = 1, SCPI_CMD_RST, SCPI_CMD_CLS,
  SCPI_CMD_SYST_ERR, SCPI_CMD_SYST_ERR_COUNT,
  SCPI_CMD_MEAS_Q, SCPI_CMD_FETC_Q, SCPI_CMD_FETC_STAT_Q, SCPI_CMD_FETC_RAW_Q,
  SCPI_CMD_INIT, SCPI_CMD_INIT_CONT, SCPI_CMD_INIT_CONT_Q,
  SCPI_CMD_TRIG_TIM, SCPI_CMD_TRIG_TIM_Q,
  SCPI_CMD_ROUT_SCAN, SCPI_CMD_ROUT_SCAN_Q,
  SCPI_CMD_SENS_NPLC, SCPI_CMD_SENS_NPLC_Q, SCPI_CMD_SENS_LINE, SCPI_CMD_SENS_LINE_Q,
  SCPI_CMD_OWIR_SCAN, SCPI_CMD_OWIR_LIST_Q, SCPI_CMD_OWIR_MAP, SCPI_CMD_OWIR_MAP_Q,
  SCPI_CMD_CAL_RTOP, SCPI_CMD_CAL_RTOP_Q, SCPI_CMD_CAL_BETA, SCPI_CMD_CAL_BETA_Q,
  SCPI_CMD_CAL_STOR, SCPI_CMD_CAL_DEF,
  SCPI_CMD_CAL_ADC_CS, SCPI_CMD_CAL_ADC_CS_Q, SCPI_CMD_CAL_ADC_QR, SCPI_CMD_CAL_ADC_QR_Q,
  SCPI_CMD_SENS_CORR, SCPI_CMD_SENS_CORR_Q,
  SCPI_CMD_DIAG_Q, SCPI_CMD_DIAG_REF_Q,
  SCPI_CMD_SYST_LED, SCPI_CMD_SYST_LED_Q, SCPI_CMD_SYST_DFU, SCPI_CMD_SYST_REB,
  SCPI_CMD_COUNT
};

typedef struct {
  char     type;                 /* 'N' число, 'I' целое, 'B' логическое, 'E' перечисление,
                                    'L' список каналов, 'R' ROM или NONE */
  double   num;                  /* N, I, B (0/1) */
  long     ival;                 /* I, B */
  int      enum_idx;             /* E: номер варианта */
  uint8_t  rom[8];               /* R */
  int      rom_none;             /* R: NONE */
  uint16_t ch[SCPI_MAX_CH];      /* L */
  int      nch;
} scpi_param_t;

typedef struct {
  int          id;               /* SCPI_CMD_* */
  int          query;
  int          np;
  scpi_param_t p[SCPI_MAX_PARAMS];
} scpi_cmd_t;

typedef struct {
  char  *buf;
  size_t size;
  size_t len;
  int    overflow;
} scpi_out_t;

/* Дописать к ответу (printf); при нехватке места — overflow */
void scpi_printf(scpi_out_t *o, const char *fmt, ...);

/* Выполнить команду: 0 — успешно, иначе код ошибки (SCPI_E_* или приборный +NNN) */
typedef int (*scpi_exec_fn)(void *user, const scpi_cmd_t *c, scpi_out_t *out);

typedef struct {
  const char *pattern;           /* например ":SYSTem:ERRor[:NEXT]?" */
  int         id;
  const char *params;            /* спецификация параметров, см. scpi.c */
} scpi_entry_t;

extern const scpi_entry_t scpi_table[];

typedef struct {
  scpi_exec_fn exec;
  void        *user;
  int          errq[SCPI_ERRQ_LEN];
  int          nerr;
} scpi_t;

void scpi_init(scpi_t *s, scpi_exec_fn exec, void *user);
/* Разобрать и выполнить строку (без терминатора). Ответ на запросы — в resp (через «;»,
 * без CR LF); 1 — есть ответ, 0 — нет, 2 — последний запрос отложен (SCPI_DEFER): resp —
 * начало ответа, остаток команд строки не выполняется. */
int  scpi_input(scpi_t *s, const char *line, char *resp, size_t resp_size);
void scpi_push_error(scpi_t *s, int code);
int  scpi_pop_error(scpi_t *s);            /* 0 — очередь пуста */
int  scpi_error_count(const scpi_t *s);
const char *scpi_error_str(int code);
/* Строка похожа на SCPI (начинается с «*» или «:», или известный заголовок) */
int  scpi_is_scpi(const char *line);
/* Канал существует: 101..106, 201..208, 301, 302 */
int  scpi_channel_valid(int ch);

#endif /* SCPI_H */
