/*
 * SCPI command parser (stage 4 core): headers with short and long mnemonic forms,
 * optional nodes, compound messages separated by ";" (up to SCPI_MAX_CMDS commands, relative
 * path as in SCPI 1999), parameters (numbers, ON/OFF/1/0, enumerations, channel lists (@...),
 * 1-Wire ROM), FIFO error queue of SCPI_ERRQ_LEN entries (-350 on overflow).
 *
 * The module does not touch hardware: commands are executed by the exec function passed to scpi_init();
 * the command table is scpi_table[] (scpi.c). *CLS and :SYSTem:ERRor... are handled here.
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

/* SCPI and instrument error codes */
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

/* exec: the query will complete later (MEAS?): line parsing stops, the reply is
 * whatever has accumulated in resp (with a trailing ";" if not empty) plus the deferred query data */
#define SCPI_DEFER           1000

/* Command identifiers */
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
  char     type;                 /* 'N' number, 'I' integer, 'B' boolean, 'E' enumeration,
                                    'L' channel list, 'R' ROM or NONE */
  double   num;                  /* N, I, B (0/1) */
  long     ival;                 /* I, B */
  int      enum_idx;             /* E: option index */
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

/* Append to the reply (printf); sets overflow if out of space */
void scpi_printf(scpi_out_t *o, const char *fmt, ...);

/* Execute a command: 0 = success, otherwise an error code (SCPI_E_* or instrument +NNN) */
typedef int (*scpi_exec_fn)(void *user, const scpi_cmd_t *c, scpi_out_t *out);

typedef struct {
  const char *pattern;           /* e.g. ":SYSTem:ERRor[:NEXT]?" */
  int         id;
  const char *params;            /* parameter spec, see scpi.c */
} scpi_entry_t;

extern const scpi_entry_t scpi_table[];

typedef struct {
  scpi_exec_fn exec;
  void        *user;
  int          errq[SCPI_ERRQ_LEN];
  int          nerr;
} scpi_t;

void scpi_init(scpi_t *s, scpi_exec_fn exec, void *user);
/* Parse and execute a line (without terminator). Query replies go to resp (joined by ";",
 * no CR LF); 1 = there is a reply, 0 = none, 2 = the last query is deferred (SCPI_DEFER): resp is
 * the start of the reply, the rest of the line is not executed. */
int  scpi_input(scpi_t *s, const char *line, char *resp, size_t resp_size);
void scpi_push_error(scpi_t *s, int code);
int  scpi_pop_error(scpi_t *s);            /* 0 = queue empty */
int  scpi_error_count(const scpi_t *s);
const char *scpi_error_str(int code);
/* Line looks like SCPI (starts with "*" or ":", or a known header) */
int  scpi_is_scpi(const char *line);
/* Channel exists: 101..106, 201..208, 301, 302 */
int  scpi_channel_valid(int ch);

#endif /* SCPI_H */
