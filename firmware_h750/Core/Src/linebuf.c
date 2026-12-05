/*
 * Сборка командной строки (см. linebuf.h).
 */
#include "linebuf.h"

void linebuf_reset(linebuf_t *lb)
{
  lb->len = 0U;
  lb->overflow = 0U;
  lb->error = 0U;
  lb->line[0] = '\0';
}

void linebuf_mark_error(linebuf_t *lb)
{
  lb->error = 1U;
}

int linebuf_feed(linebuf_t *lb, uint8_t c)
{
  if (c == '\r' || c == '\n') {
    int ev = LB_NONE;
    if (lb->error) {
      ev = LB_DISCARDED;
    } else if (lb->overflow) {
      ev = LB_OVERFLOW;
    } else if (lb->len > 0U) {
      lb->line[lb->len] = '\0';
      ev = LB_LINE;
    }
    /* Новая строка начинается с нуля; готовая строка остаётся в lb->line,
     * пока не придёт следующий значимый байт */
    lb->overflow = 0U;
    lb->error = 0U;
    lb->len = 0U;
    return ev;
  }
  if (lb->len < LINEBUF_SIZE - 1U) {
    lb->line[lb->len++] = (char)c;
  } else {
    lb->overflow = 1U;
  }
  return LB_NONE;
}
