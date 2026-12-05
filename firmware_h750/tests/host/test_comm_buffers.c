/*
 * Модульные тесты кольцевого буфера (ringbuf.c) и сборки строк (linebuf.c).
 */
#include <string.h>
#include "minitest.h"
#include "ringbuf.h"
#include "linebuf.h"

/* ---------- ringbuf ---------- */

MT_TEST(rb_rejects_bad_size)
{
  uint8_t st[8];
  ringbuf_t rb;
  MT_ASSERT_EQ_INT(0, rb_init(&rb, st, 6));
  MT_ASSERT_EQ_INT(0, rb_init(&rb, st, 1));
  MT_ASSERT_EQ_INT(1, rb_init(&rb, st, 8));
}

MT_TEST(rb_capacity_is_size_minus_one)
{
  uint8_t st[8];
  ringbuf_t rb;
  rb_init(&rb, st, 8);
  MT_ASSERT_EQ_INT(7, rb_free(&rb));
  for (int i = 0; i < 7; i++) {
    MT_ASSERT_EQ_INT(1, rb_put(&rb, (uint8_t)i));
  }
  MT_ASSERT_EQ_INT(0, rb_put(&rb, 99));
  MT_ASSERT_EQ_INT(7, rb_count(&rb));
  MT_ASSERT_EQ_INT(0, rb_free(&rb));
  for (int i = 0; i < 7; i++) {
    MT_ASSERT_EQ_INT(i, rb_get(&rb));
  }
  MT_ASSERT_EQ_INT(-1, rb_get(&rb));
}

MT_TEST(rb_wraps_many_times_in_order)
{
  uint8_t st[16];
  ringbuf_t rb;
  rb_init(&rb, st, 16);
  uint8_t next_w = 0, next_r = 0;
  int bad = 0;
  for (int round = 0; round < 1000; round++) {
    uint8_t tmp[11];
    uint32_t nw = (uint32_t)(round % 11) + 1U;
    for (uint32_t i = 0; i < nw; i++) tmp[i] = (uint8_t)(next_w + i);
    uint32_t w = rb_write(&rb, tmp, nw);
    next_w = (uint8_t)(next_w + w);
    uint8_t out[16];
    uint32_t r = rb_read(&rb, out, (uint32_t)(round % 7) + 1U);
    for (uint32_t i = 0; i < r; i++) {
      if (out[i] != next_r++) bad++;
    }
  }
  MT_ASSERT_EQ_INT(0, bad);
  MT_ASSERT_EQ_INT((uint8_t)(next_w - next_r), rb_count(&rb));
}

MT_TEST(rb_write_truncates_when_full)
{
  uint8_t st[8];
  ringbuf_t rb;
  rb_init(&rb, st, 8);
  const uint8_t src[10] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
  MT_ASSERT_EQ_INT(7, rb_write(&rb, src, 10));
  MT_ASSERT_EQ_INT(0, rb_write(&rb, src, 1));
  rb_drop_all(&rb);
  MT_ASSERT_EQ_INT(0, rb_count(&rb));
  MT_ASSERT_EQ_INT(3, rb_write(&rb, src, 3));
  uint8_t out[8];
  MT_ASSERT_EQ_INT(3, rb_read(&rb, out, 8));
  MT_ASSERT_EQ_INT(2, out[2]);
}

MT_TEST(rb_counters_survive_uint32_wrap)
{
  uint8_t st[8];
  ringbuf_t rb;
  rb_init(&rb, st, 8);
  rb.head = rb.tail = 0xFFFFFFFCU;
  for (int i = 0; i < 6; i++) MT_ASSERT_EQ_INT(1, rb_put(&rb, (uint8_t)(10 + i)));
  MT_ASSERT_EQ_INT(6, rb_count(&rb));
  for (int i = 0; i < 6; i++) MT_ASSERT_EQ_INT(10 + i, rb_get(&rb));
  MT_ASSERT_EQ_INT(0, rb_count(&rb));
}

/* ---------- linebuf ---------- */

static int feed_str(linebuf_t *lb, const char *s, int *last_ev)
{
  int lines = 0;
  for (; *s; s++) {
    int ev = linebuf_feed(lb, (uint8_t)*s);
    if (ev != LB_NONE) {
      *last_ev = ev;
      if (ev == LB_LINE) lines++;
    }
  }
  return lines;
}

MT_TEST(lb_terminators)
{
  linebuf_t lb;
  int ev = LB_NONE;
  linebuf_reset(&lb);
  MT_ASSERT_EQ_INT(1, feed_str(&lb, "PING\r\n", &ev));     /* CRLF — одна строка */
  MT_ASSERT(strcmp(lb.line, "PING") == 0);
  MT_ASSERT_EQ_INT(1, feed_str(&lb, "A\n", &ev));
  MT_ASSERT(strcmp(lb.line, "A") == 0);
  MT_ASSERT_EQ_INT(1, feed_str(&lb, "B\r", &ev));
  MT_ASSERT(strcmp(lb.line, "B") == 0);
  MT_ASSERT_EQ_INT(0, feed_str(&lb, "\r\n\n\r", &ev));     /* пустые строки — без событий */
  MT_ASSERT_EQ_INT(2, feed_str(&lb, "X\r\nY\r\n", &ev));
  MT_ASSERT(strcmp(lb.line, "Y") == 0);
}

MT_TEST(lb_127_fits_128_overflows)
{
  linebuf_t lb;
  char s[200];
  int ev = LB_NONE;
  linebuf_reset(&lb);
  memset(s, 'X', 127); s[127] = '\n'; s[128] = 0;
  MT_ASSERT_EQ_INT(1, feed_str(&lb, s, &ev));
  MT_ASSERT_EQ_INT(LB_LINE, ev);
  MT_ASSERT_EQ_INT(127, (int)strlen(lb.line));

  memset(s, 'X', 128); s[128] = '\n'; s[129] = 0;
  MT_ASSERT_EQ_INT(0, feed_str(&lb, s, &ev));
  MT_ASSERT_EQ_INT(LB_OVERFLOW, ev);

  /* после переполнения следующая строка разбирается нормально */
  MT_ASSERT_EQ_INT(1, feed_str(&lb, "PING\n", &ev));
  MT_ASSERT(strcmp(lb.line, "PING") == 0);
}

MT_TEST(lb_long_line_single_error)
{
  linebuf_t lb;
  char s[400];
  int overflows = 0;
  linebuf_reset(&lb);
  memset(s, 'Y', 300); s[300] = '\r'; s[301] = '\n'; s[302] = 0;
  for (const char *p = s; *p; p++) {
    if (linebuf_feed(&lb, (uint8_t)*p) == LB_OVERFLOW) overflows++;
  }
  MT_ASSERT_EQ_INT(1, overflows);
}

MT_TEST(lb_error_discards_line_only)
{
  linebuf_t lb;
  int ev = LB_NONE;
  linebuf_reset(&lb);
  feed_str(&lb, "PI", &ev);
  linebuf_mark_error(&lb);
  MT_ASSERT_EQ_INT(0, feed_str(&lb, "NG\r\n", &ev));
  MT_ASSERT_EQ_INT(LB_DISCARDED, ev);
  MT_ASSERT_EQ_INT(1, feed_str(&lb, "PING\r\n", &ev));
  MT_ASSERT(strcmp(lb.line, "PING") == 0);
}

int main(void)
{
  MT_RUN(rb_rejects_bad_size);
  MT_RUN(rb_capacity_is_size_minus_one);
  MT_RUN(rb_wraps_many_times_in_order);
  MT_RUN(rb_write_truncates_when_full);
  MT_RUN(rb_counters_survive_uint32_wrap);
  MT_RUN(lb_terminators);
  MT_RUN(lb_127_fits_128_overflows);
  MT_RUN(lb_long_line_single_error);
  MT_RUN(lb_error_discards_line_only);
  return MT_REPORT();
}
