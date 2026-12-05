/*
 * Сборка командной строки из потока байтов: окончание CR или LF (CRLF — одна строка),
 * буфер LINEBUF_SIZE байт на интерфейс. Без HAL; проверяется тестами на ПК.
 */
#ifndef LINEBUF_H
#define LINEBUF_H

#include <stdint.h>

#define LINEBUF_SIZE  128U   /* вместе с завершающим нулём: строка до 127 символов */

enum {
  LB_NONE = 0,       /* строка ещё не завершена */
  LB_LINE,           /* готова строка lb->line (с нулём в конце), длина lb->len */
  LB_OVERFLOW,       /* строка длиннее буфера: отброшена целиком */
  LB_DISCARDED,      /* строка отброшена из-за ошибки приёма (linebuf_mark_error) */
};

typedef struct {
  char     line[LINEBUF_SIZE];
  uint32_t len;
  uint8_t  overflow;
  uint8_t  error;
} linebuf_t;

void linebuf_reset(linebuf_t *lb);
/* Пустые строки (подряд идущие CR/LF) событий не дают */
int  linebuf_feed(linebuf_t *lb, uint8_t c);
/* Ошибка приёма (кадр, шум) в текущей строке: она будет отброшена */
void linebuf_mark_error(linebuf_t *lb);

#endif /* LINEBUF_H */
