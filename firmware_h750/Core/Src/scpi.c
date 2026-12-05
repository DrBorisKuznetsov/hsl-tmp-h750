/*
 * Разбор команд SCPI (см. scpi.h).
 *
 * Спецификация параметров в таблице — элементы через пробел:
 *   N — число; I — целое; B — ON|OFF|1|0; L — список каналов (@...); R — ROM (16 hex) или NONE;
 *   E(A|B|C) — перечисление; суффикс «?» — необязательный параметр (только в конце).
 *
 * Ошибки разбора (заголовок, параметры: -1xx, а также -221/-222/-224 в параметрах) прерывают
 * остаток строки; ошибка выполнения (код, возвращённый exec) — нет, следующие команды
 * выполняются. Больше SCPI_MAX_CMDS команд в строке — -100, не выполняется ничего.
 */
#include "scpi.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE_MAX_LEN 128

const scpi_entry_t scpi_table[] = {
  { "*IDN?",                    SCPI_CMD_IDN,            "" },
  { "*RST",                     SCPI_CMD_RST,            "" },
  { "*CLS",                     SCPI_CMD_CLS,            "" },
  { ":SYSTem:ERRor[:NEXT]?",    SCPI_CMD_SYST_ERR,       "" },
  { ":SYSTem:ERRor:COUNt?",     SCPI_CMD_SYST_ERR_COUNT, "" },
  { ":MEASure?",                SCPI_CMD_MEAS_Q,         "L?" },
  { ":FETCh?",                  SCPI_CMD_FETC_Q,         "L?" },
  { ":FETCh:STATus?",           SCPI_CMD_FETC_STAT_Q,    "L?" },
  { ":FETCh:RAW?",              SCPI_CMD_FETC_RAW_Q,     "L?" },
  { ":INITiate[:IMMediate]",    SCPI_CMD_INIT,           "" },
  { ":INITiate:CONTinuous",     SCPI_CMD_INIT_CONT,      "B" },
  { ":INITiate:CONTinuous?",    SCPI_CMD_INIT_CONT_Q,    "" },
  { ":TRIGger:TIMer",           SCPI_CMD_TRIG_TIM,       "N" },
  { ":TRIGger:TIMer?",          SCPI_CMD_TRIG_TIM_Q,     "" },
  { ":ROUTe:SCAN",              SCPI_CMD_ROUT_SCAN,      "L" },
  { ":ROUTe:SCAN?",             SCPI_CMD_ROUT_SCAN_Q,    "" },
  { ":SENSe:NPLC",              SCPI_CMD_SENS_NPLC,      "N" },
  { ":SENSe:NPLC?",             SCPI_CMD_SENS_NPLC_Q,    "" },
  { ":SENSe:LINE",              SCPI_CMD_SENS_LINE,      "E(50|60)" },
  { ":SENSe:LINE?",             SCPI_CMD_SENS_LINE_Q,    "" },
  { ":SENSe:OWIRe:SCAN",        SCPI_CMD_OWIR_SCAN,      "" },
  { ":SENSe:OWIRe:LIST?",       SCPI_CMD_OWIR_LIST_Q,    "" },
  { ":SENSe:OWIRe:MAP",         SCPI_CMD_OWIR_MAP,       "I R" },
  { ":SENSe:OWIRe:MAP?",        SCPI_CMD_OWIR_MAP_Q,     "I?" },
  { ":CALibration:RTOP",        SCPI_CMD_CAL_RTOP,       "N L?" },
  { ":CALibration:RTOP?",       SCPI_CMD_CAL_RTOP_Q,     "L?" },
  { ":CALibration:BETA",        SCPI_CMD_CAL_BETA,       "N N L?" },
  { ":CALibration:BETA?",       SCPI_CMD_CAL_BETA_Q,     "L?" },
  { ":CALibration:STORe",       SCPI_CMD_CAL_STOR,       "" },
  { ":CALibration:DEFault",     SCPI_CMD_CAL_DEF,        "" },
  { ":CALibration:ADC:CS",      SCPI_CMD_CAL_ADC_CS,     "N" },
  { ":CALibration:ADC:CS?",     SCPI_CMD_CAL_ADC_CS_Q,   "" },
  { ":CALibration:ADC:QR",      SCPI_CMD_CAL_ADC_QR,     "N" },
  { ":CALibration:ADC:QR?",     SCPI_CMD_CAL_ADC_QR_Q,   "" },
  { ":SENSe:CORRection",        SCPI_CMD_SENS_CORR,      "B" },
  { ":SENSe:CORRection?",       SCPI_CMD_SENS_CORR_Q,    "" },
  { ":DIAGnostic?",             SCPI_CMD_DIAG_Q,         "" },
  { ":DIAGnostic:REF?",         SCPI_CMD_DIAG_REF_Q,     "I?" },
  { ":SYSTem:LED",              SCPI_CMD_SYST_LED,       "E(AUTO|OFF|IDENT)" },
  { ":SYSTem:LED?",             SCPI_CMD_SYST_LED_Q,     "" },
  { ":SYSTem:DFU",              SCPI_CMD_SYST_DFU,       "" },
  { ":SYSTem:REBoot",           SCPI_CMD_SYST_REB,       "" },
  { NULL, 0, NULL },
};

/* ---------- ответ ---------- */

void scpi_printf(scpi_out_t *o, const char *fmt, ...)
{
  if (o->len >= o->size) {
    o->overflow = 1;
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(o->buf + o->len, o->size - o->len, fmt, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= o->size - o->len) {
    o->overflow = 1;
    o->len = o->size - 1U;
    return;
  }
  o->len += (size_t)n;
}

/* ---------- очередь ошибок ---------- */

void scpi_push_error(scpi_t *s, int code)
{
  if (code == 0) {
    return;
  }
  if (s->nerr < SCPI_ERRQ_LEN) {
    s->errq[s->nerr++] = code;
  } else {
    s->errq[SCPI_ERRQ_LEN - 1] = SCPI_E_QUEUE_OVF;
  }
}

int scpi_pop_error(scpi_t *s)
{
  if (s->nerr == 0) {
    return 0;
  }
  int e = s->errq[0];
  memmove(&s->errq[0], &s->errq[1], (size_t)(s->nerr - 1) * sizeof(int));
  s->nerr--;
  return e;
}

int scpi_error_count(const scpi_t *s)
{
  return s->nerr;
}

const char *scpi_error_str(int code)
{
  switch (code) {
    case SCPI_E_NONE:              return "No error";
    case SCPI_E_COMMAND:           return "Command error";
    case SCPI_E_SYNTAX:            return "Syntax error";
    case SCPI_E_PARAM_NOT_ALLOWED: return "Parameter not allowed";
    case SCPI_E_MISSING_PARAM:     return "Missing parameter";
    case SCPI_E_UNDEF_HEADER:      return "Undefined header";
    case SCPI_E_EXECUTION:         return "Execution error";
    case SCPI_E_SETTINGS:          return "Settings conflict";
    case SCPI_E_RANGE:             return "Data out of range";
    case SCPI_E_ILLEGAL_VALUE:     return "Illegal parameter value";
    case SCPI_E_MASS_STORAGE:      return "Mass storage error";
    case SCPI_E_SYSTEM:            return "System error";
    case SCPI_E_QUEUE_OVF:         return "Queue overflow";
    case SCPI_E_QUERY_INTR:        return "Query INTERRUPTED";
    case 101: return "HSE clock failure, fallback to HSI";
    case 102: return "VDDA out of range";
    case 103: return "Reference channel drift";
    case 104: return "Previous HardFault logged";
    case 201: return "NTC sensor open or short";
    case 301: return "1-Wire bus stuck low";
    case 302: return "1-Wire CRC or sensor error";
    case 401: return "DHT22 timeout or no response";
    case 402: return "DHT22 checksum error";
    default:  return "Unknown error";
  }
}

void scpi_init(scpi_t *s, scpi_exec_fn exec, void *user)
{
  memset(s, 0, sizeof(*s));
  s->exec = exec;
  s->user = user;
}

int scpi_channel_valid(int ch)
{
  return (ch >= 101 && ch <= 106) || (ch >= 201 && ch <= 208) || ch == 301 || ch == 302;
}

/* ---------- заголовки ---------- */

/* Мнемоника узла образца: короткая форма — прописные буквы и цифры, полная — всё */
static int node_match(const char *pat, size_t plen, const char *tok, size_t tlen)
{
  size_t slen = 0;
  while (slen < plen && !islower((unsigned char)pat[slen])) {
    slen++;
  }
  if (tlen != slen && tlen != plen) {
    return 0;
  }
  for (size_t i = 0; i < tlen; i++) {
    if (toupper((unsigned char)pat[i]) != toupper((unsigned char)tok[i])) {
      return 0;
    }
  }
  return 1;
}

typedef struct {
  const char *s;
  size_t      len;
  int         opt;
} node_t;

#define MAX_NODES 6

/* Разбор образца ":A:B[:C]" в узлы; 0 — ошибка */
static int pattern_nodes(const char *p, size_t plen, node_t *n, int *count)
{
  int k = 0;
  size_t i = 0;
  while (i < plen) {
    int opt = 0;
    if (p[i] == '[') {
      opt = 1;
      i++;
    }
    if (i >= plen || p[i] != ':') {
      return 0;
    }
    i++;
    size_t b = i;
    while (i < plen && p[i] != ':' && p[i] != '[' && p[i] != ']') {
      i++;
    }
    if (k >= MAX_NODES) {
      return 0;
    }
    n[k].s = p + b;
    n[k].len = i - b;
    n[k].opt = opt;
    k++;
    if (opt) {
      if (i >= plen || p[i] != ']') {
        return 0;
      }
      i++;
    }
  }
  *count = k;
  return 1;
}

typedef struct {
  const char *s;
  size_t      len;
} tok_t;

static int match_nodes(const node_t *n, int nn, const tok_t *t, int nt)
{
  if (nn == 0) {
    return nt == 0;
  }
  if (nt > 0 && node_match(n[0].s, n[0].len, t[0].s, t[0].len) &&
      match_nodes(n + 1, nn - 1, t + 1, nt - 1)) {
    return 1;
  }
  return n[0].opt && match_nodes(n + 1, nn - 1, t, nt);
}

/* Поиск команды: tokens — узлы заголовка, query — был «?» */
static const scpi_entry_t *find_entry(const tok_t *t, int nt, int query)
{
  for (const scpi_entry_t *e = scpi_table; e->pattern; e++) {
    size_t plen = strlen(e->pattern);
    int eq = (plen > 0 && e->pattern[plen - 1] == '?');
    if (eq != query || e->pattern[0] == '*') {
      continue;
    }
    node_t n[MAX_NODES];
    int nn;
    if (!pattern_nodes(e->pattern, plen - (size_t)eq, n, &nn)) {
      continue;
    }
    if (match_nodes(n, nn, t, nt)) {
      return e;
    }
  }
  return NULL;
}

static const scpi_entry_t *find_common(const char *h, size_t len)
{
  for (const scpi_entry_t *e = scpi_table; e->pattern; e++) {
    if (e->pattern[0] != '*' || strlen(e->pattern) != len) {
      continue;
    }
    size_t i = 0;
    while (i < len && toupper((unsigned char)e->pattern[i]) == toupper((unsigned char)h[i])) {
      i++;
    }
    if (i == len) {
      return e;
    }
  }
  return NULL;
}

/* ---------- параметры ---------- */

static void trim(const char **s, size_t *len)
{
  while (*len && isspace((unsigned char)**s)) {
    (*s)++;
    (*len)--;
  }
  while (*len && isspace((unsigned char)(*s)[*len - 1])) {
    (*len)--;
  }
}

static int tok_eq(const char *s, size_t len, const char *word)
{
  size_t wl = strlen(word);
  if (wl != len) {
    return 0;
  }
  for (size_t i = 0; i < len; i++) {
    if (toupper((unsigned char)s[i]) != toupper((unsigned char)word[i])) {
      return 0;
    }
  }
  return 1;
}

static int parse_number(const char *s, size_t len, double *v)
{
  char buf[SCPI_TOKEN_LEN + 1];
  if (len == 0 || len > SCPI_TOKEN_LEN) {
    return 0;
  }
  for (size_t i = 0; i < len; i++) {
    char c = s[i];
    if (!(isdigit((unsigned char)c) || c == '.' || c == '+' || c == '-' || c == 'e' || c == 'E')) {
      return 0;
    }
  }
  memcpy(buf, s, len);
  buf[len] = '\0';
  char *end;
  *v = strtod(buf, &end);
  return end == buf + len;
}

/* Список каналов «(@101:106,201)»: SCPI_E_* */
static int parse_list(const char *s, size_t len, scpi_param_t *p)
{
  p->nch = 0;
  if (len < 4 || s[0] != '(' || s[1] != '@' || s[len - 1] != ')') {
    return SCPI_E_SYNTAX;
  }
  size_t i = 2, end = len - 1;
  if (i >= end) {
    return SCPI_E_SYNTAX;
  }
  while (i < end) {
    long a = 0, b;
    int digits = 0;
    while (i < end && isdigit((unsigned char)s[i])) {
      a = a * 10 + (s[i] - '0');
      i++;
      digits++;
      if (digits > 4) return SCPI_E_SYNTAX;
    }
    if (digits == 0) {
      return SCPI_E_SYNTAX;
    }
    b = a;
    if (i < end && s[i] == ':') {
      i++;
      b = 0;
      digits = 0;
      while (i < end && isdigit((unsigned char)s[i])) {
        b = b * 10 + (s[i] - '0');
        i++;
        digits++;
        if (digits > 4) return SCPI_E_SYNTAX;
      }
      if (digits == 0) {
        return SCPI_E_SYNTAX;
      }
      if (b < a) {
        return SCPI_E_SYNTAX;
      }
    }
    if (i < end) {
      if (s[i] != ',' || i + 1 >= end) {
        return SCPI_E_SYNTAX;
      }
      i++;
    }
    for (long c = a; c <= b; c++) {
      if (!scpi_channel_valid((int)c)) {
        if (c > 100 && c < 400 && b - a > 0 && c != a && c != b) {
          continue;                 /* диапазон 101:208 — только существующие каналы */
        }
        return SCPI_E_RANGE;
      }
      if (p->nch >= SCPI_MAX_CH) {
        return SCPI_E_RANGE;
      }
      for (int k = 0; k < p->nch; k++) {
        if (p->ch[k] == c) {
          return SCPI_E_SETTINGS;   /* повтор канала */
        }
      }
      p->ch[p->nch++] = (uint16_t)c;
    }
  }
  return SCPI_E_NONE;
}

static int hexval(char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  c = (char)toupper((unsigned char)c);
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* Один параметр по элементу спецификации */
static int parse_param(const char *spec, size_t slen, const char *s, size_t len, scpi_param_t *p)
{
  memset(p, 0, sizeof(*p));
  p->type = spec[0];
  switch (spec[0]) {
    case 'N':
      if (!parse_number(s, len, &p->num)) {
        return SCPI_E_SYNTAX;
      }
      return SCPI_E_NONE;
    case 'I': {
      if (!parse_number(s, len, &p->num)) {
        return SCPI_E_SYNTAX;
      }
      long v = (long)p->num;
      if ((double)v != p->num) {
        return SCPI_E_RANGE;
      }
      p->ival = v;
      return SCPI_E_NONE;
    }
    case 'B':
      if (tok_eq(s, len, "ON") || tok_eq(s, len, "1")) {
        p->ival = 1;
      } else if (tok_eq(s, len, "OFF") || tok_eq(s, len, "0")) {
        p->ival = 0;
      } else {
        return SCPI_E_ILLEGAL_VALUE;
      }
      p->num = (double)p->ival;
      return SCPI_E_NONE;
    case 'L':
      return parse_list(s, len, p);
    case 'R':
      if (tok_eq(s, len, "NONE")) {
        p->rom_none = 1;
        return SCPI_E_NONE;
      }
      if (len != 16) {
        return SCPI_E_SYNTAX;
      }
      for (int i = 0; i < 8; i++) {
        int h = hexval(s[2 * i]), l = hexval(s[2 * i + 1]);
        if (h < 0 || l < 0) {
          return SCPI_E_SYNTAX;
        }
        p->rom[i] = (uint8_t)((h << 4) | l);
      }
      return SCPI_E_NONE;
    case 'E': {
      /* E(A|B|C) */
      const char *q = spec + 2;
      const char *qe = spec + slen - 1;
      int idx = 0;
      while (q < qe) {
        const char *b = q;
        while (q < qe && *q != '|') {
          q++;
        }
        size_t wl = (size_t)(q - b);
        if (wl == len) {
          size_t i = 0;
          while (i < len && toupper((unsigned char)b[i]) == toupper((unsigned char)s[i])) {
            i++;
          }
          if (i == len) {
            p->enum_idx = idx;
            return SCPI_E_NONE;
          }
        }
        idx++;
        if (q < qe) {
          q++;
        }
      }
      return SCPI_E_ILLEGAL_VALUE;
    }
    default:
      return SCPI_E_SYSTEM;
  }
}

/* Разбить s на части по sep вне скобок; пустая часть допускается. Возвращает число частей,
 * -1 — частей больше max. */
static int split_top(const char *s, size_t len, char sep, tok_t *parts, int max)
{
  int n = 0, depth = 0;
  size_t b = 0;
  for (size_t i = 0; i <= len; i++) {
    char c = (i < len) ? s[i] : sep;
    if (c == '(') depth++;
    if (c == ')' && depth > 0) depth--;
    if (c == sep && (depth == 0 || i == len)) {
      if (n >= max) {
        return -1;
      }
      parts[n].s = s + b;
      parts[n].len = i - b;
      n++;
      b = i + 1;
    }
  }
  return n;
}

static int parse_params(const scpi_entry_t *e, const char *s, size_t len, scpi_cmd_t *c)
{
  /* элементы спецификации */
  tok_t sp[SCPI_MAX_PARAMS];
  int nsp = 0;
  const char *q = e->params;
  while (*q) {
    while (*q == ' ') q++;
    if (!*q) break;
    const char *b = q;
    while (*q && *q != ' ') q++;
    sp[nsp].s = b;
    sp[nsp].len = (size_t)(q - b);
    nsp++;
  }
  trim(&s, &len);
  c->np = 0;
  if (len == 0) {
    if (nsp > 0 && sp[0].s[sp[0].len - 1] != '?') {
      return SCPI_E_MISSING_PARAM;
    }
    return SCPI_E_NONE;
  }
  if (nsp == 0) {
    return SCPI_E_PARAM_NOT_ALLOWED;
  }
  tok_t pv[SCPI_MAX_PARAMS + 1];
  int npv = split_top(s, len, ',', pv, SCPI_MAX_PARAMS + 1);
  if (npv < 0 || npv > nsp) {
    return SCPI_E_PARAM_NOT_ALLOWED;
  }
  for (int i = 0; i < npv; i++) {
    const char *ps = pv[i].s;
    size_t pl = pv[i].len;
    trim(&ps, &pl);
    if (pl == 0) {
      return SCPI_E_SYNTAX;
    }
    size_t slen = sp[i].len;
    if (sp[i].s[slen - 1] == '?') {
      slen--;
    }
    int rc = parse_param(sp[i].s, slen, ps, pl, &c->p[i]);
    if (rc != SCPI_E_NONE) {
      return rc;
    }
    c->np++;
  }
  if (npv < nsp && sp[npv].s[sp[npv].len - 1] != '?') {
    return SCPI_E_MISSING_PARAM;
  }
  return SCPI_E_NONE;
}

/* ---------- выполнение ---------- */

static int run_internal(scpi_t *s, const scpi_cmd_t *c, scpi_out_t *o)
{
  switch (c->id) {
    case SCPI_CMD_SYST_ERR: {
      int e = scpi_pop_error(s);
      scpi_printf(o, "%d,\"%s\"", e, scpi_error_str(e));
      return SCPI_E_NONE;
    }
    case SCPI_CMD_SYST_ERR_COUNT:
      scpi_printf(o, "%d", s->nerr);
      return SCPI_E_NONE;
    case SCPI_CMD_CLS:
      s->nerr = 0;
      return s->exec ? s->exec(s->user, c, o) : SCPI_E_NONE;
    default:
      return s->exec ? s->exec(s->user, c, o) : SCPI_E_UNDEF_HEADER;
  }
}

int scpi_is_scpi(const char *line)
{
  /* Корневые узлы таблицы; старые команды (SENSDIAG?, ADCDIAG?, NPLC 5 ...) сюда не попадают:
   * первый узел должен быть короткой или полной формой корня целиком. */
  static const char *const roots[] = { "MEASure", "FETCh", "INITiate", "TRIGger", "ROUTe",
                                       "SENSe", "CALibration", "DIAGnostic", "SYSTem" };
  while (*line == ' ' || *line == '\t') {
    line++;
  }
  if (*line == '*' || *line == ':') {
    return 1;
  }
  size_t k = 0;
  while (isalpha((unsigned char)line[k])) {
    k++;
  }
  char c = line[k];
  if (!(c == ':' || c == '?' || c == ' ' || c == '\t' || c == '\0')) {
    return 0;
  }
  for (size_t i = 0; i < sizeof(roots) / sizeof(roots[0]); i++) {
    if (node_match(roots[i], strlen(roots[i]), line, k)) {
      return 1;
    }
  }
  return 0;
}

int scpi_input(scpi_t *s, const char *line, char *resp, size_t resp_size)
{
  scpi_out_t out = { resp, resp_size, 0, 0 };
  if (resp_size) {
    resp[0] = '\0';
  }
  size_t len = strlen(line);
  trim(&line, &len);
  if (len == 0) {
    return 0;
  }
  if (len >= LINE_MAX_LEN) {
    scpi_push_error(s, SCPI_E_COMMAND);
    return 0;
  }
  tok_t cmds[SCPI_MAX_CMDS];
  int ncmd = split_top(line, len, ';', cmds, SCPI_MAX_CMDS);
  if (ncmd < 0) {
    scpi_push_error(s, SCPI_E_COMMAND);
    return 0;
  }

  int deferred = 0;
  char path[LINE_MAX_LEN];     /* текущий путь для относительных заголовков */
  size_t path_len = 0;

  for (int k = 0; k < ncmd; k++) {
    const char *cs = cmds[k].s;
    size_t cl = cmds[k].len;
    trim(&cs, &cl);
    if (cl == 0) {
      scpi_push_error(s, SCPI_E_SYNTAX);
      break;
    }
    size_t hl = 0;
    while (hl < cl && !isspace((unsigned char)cs[hl])) {
      hl++;
    }
    const char *h = cs;
    const char *ps = cs + hl;
    size_t pl = cl - hl;
    /* допустимые символы заголовка */
    int bad = 0;
    for (size_t i = 0; i < hl; i++) {
      char c = h[i];
      if (!(isalnum((unsigned char)c) || c == ':' || c == '*' || c == '?' || c == '_')) {
        bad = 1;
      }
      if (c == '?' && i != hl - 1) {
        bad = 1;
      }
      if (c == '*' && i != 0) {
        bad = 1;
      }
    }
    if (bad) {
      scpi_push_error(s, SCPI_E_SYNTAX);
      break;
    }
    int query = (hl > 0 && h[hl - 1] == '?');
    const scpi_entry_t *e = NULL;
    char full[LINE_MAX_LEN];
    size_t fl = 0;

    if (h[0] == '*') {
      e = find_common(h, hl);
    } else {
      /* абсолютный или относительный путь */
      if (h[0] == ':') {
        memcpy(full, h + 1, hl - 1);
        fl = hl - 1;
      } else {
        memcpy(full, path, path_len);
        memcpy(full + path_len, h, hl);
        fl = path_len + hl;
      }
      if (query) {
        fl--;
      }
      tok_t t[MAX_NODES + 1];
      int nt = split_top(full, fl, ':', t, MAX_NODES + 1);
      int empty = (nt <= 0);
      for (int i = 0; i < nt && !empty; i++) {
        if (t[i].len == 0) {
          empty = 1;
        }
      }
      if (empty) {
        scpi_push_error(s, nt < 0 ? SCPI_E_UNDEF_HEADER : SCPI_E_SYNTAX);
        break;
      }
      e = find_entry(t, nt, query);
      if (e) {
        /* путь — все узлы, кроме последнего */
        size_t last = (size_t)(t[nt - 1].s - full);
        path_len = last;
        memcpy(path, full, path_len);
      }
    }
    if (!e) {
      scpi_push_error(s, SCPI_E_UNDEF_HEADER);
      break;
    }
    scpi_cmd_t c;
    memset(&c, 0, sizeof(c));
    c.id = e->id;
    c.query = query;
    int rc = parse_params(e, ps, pl, &c);
    if (rc != SCPI_E_NONE) {
      scpi_push_error(s, rc);
      break;
    }
    size_t before = out.len;
    if (query && out.len > 0) {
      scpi_printf(&out, ";");
    }
    size_t mark = out.len;
    rc = run_internal(s, &c, &out);
    if (rc == SCPI_DEFER) {
      if (!query) {
        out.len = before;
      }
      deferred = 1;
      break;
    }
    if (out.len == mark && mark != before) {
      out.len = before;           /* запрос ничего не вывел — убрать «;» */
      resp[out.len] = '\0';
    }
    if (out.overflow) {
      scpi_push_error(s, SCPI_E_EXECUTION);
      out.overflow = 0;
    }
    if (rc != SCPI_E_NONE) {
      scpi_push_error(s, rc);
    }
  }
  if (resp_size) {
    resp[out.len < resp_size ? out.len : resp_size - 1U] = '\0';
  }
  return deferred ? 2 : (out.len > 0);
}
