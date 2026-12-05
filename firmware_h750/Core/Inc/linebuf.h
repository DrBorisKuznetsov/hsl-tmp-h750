/*
 * Assembles a command line from a byte stream: terminated by CR or LF (CRLF is one line),
 * LINEBUF_SIZE-byte buffer per interface. No HAL; covered by host tests.
 */
#ifndef LINEBUF_H
#define LINEBUF_H

#include <stdint.h>

#define LINEBUF_SIZE  128U   /* including the terminating zero: lines up to 127 characters */

enum {
  LB_NONE = 0,       /* line not complete yet */
  LB_LINE,           /* line lb->line is ready (zero-terminated), length lb->len */
  LB_OVERFLOW,       /* line longer than the buffer: dropped entirely */
  LB_DISCARDED,      /* line dropped because of a receive error (linebuf_mark_error) */
};

typedef struct {
  char     line[LINEBUF_SIZE];
  uint32_t len;
  uint8_t  overflow;
  uint8_t  error;
} linebuf_t;

void linebuf_reset(linebuf_t *lb);
/* Empty lines (consecutive CR/LF) produce no events */
int  linebuf_feed(linebuf_t *lb, uint8_t c);
/* Receive error (framing, noise) in the current line: it will be dropped */
void linebuf_mark_error(linebuf_t *lb);

#endif /* LINEBUF_H */
