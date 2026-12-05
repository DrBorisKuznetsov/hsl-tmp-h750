/*
 * Кольцевой буфер байтов SPSC (см. ringbuf.h). head и tail растут без ограничения,
 * индекс в массиве — по маске; заполненность = head - tail.
 */
#include "ringbuf.h"

#if defined(__arm__)
#define RB_BARRIER()  __asm volatile("dmb" ::: "memory")
#else
#define RB_BARRIER()  do { } while (0)
#endif

int rb_init(ringbuf_t *rb, uint8_t *storage, uint32_t size)
{
  if (size < 2U || (size & (size - 1U)) != 0U) {
    return 0;
  }
  rb->buf = storage;
  rb->mask = size - 1U;
  rb->head = 0U;
  rb->tail = 0U;
  return 1;
}

uint32_t rb_count(const ringbuf_t *rb)
{
  return rb->head - rb->tail;
}

uint32_t rb_free(const ringbuf_t *rb)
{
  return rb->mask - rb_count(rb);
}

int rb_put(ringbuf_t *rb, uint8_t c)
{
  uint32_t h = rb->head;
  if (h - rb->tail >= rb->mask) {
    return 0;
  }
  rb->buf[h & rb->mask] = c;
  RB_BARRIER();
  rb->head = h + 1U;
  return 1;
}

uint32_t rb_write(ringbuf_t *rb, const uint8_t *src, uint32_t n)
{
  uint32_t h = rb->head;
  uint32_t space = rb->mask - (h - rb->tail);
  if (n > space) {
    n = space;
  }
  for (uint32_t i = 0; i < n; i++) {
    rb->buf[(h + i) & rb->mask] = src[i];
  }
  RB_BARRIER();
  rb->head = h + n;
  return n;
}

int rb_get(ringbuf_t *rb)
{
  uint32_t t = rb->tail;
  if (rb->head == t) {
    return -1;
  }
  RB_BARRIER();
  uint8_t c = rb->buf[t & rb->mask];
  RB_BARRIER();
  rb->tail = t + 1U;
  return c;
}

uint32_t rb_read(ringbuf_t *rb, uint8_t *dst, uint32_t n)
{
  uint32_t t = rb->tail;
  uint32_t avail = rb->head - t;
  if (n > avail) {
    n = avail;
  }
  RB_BARRIER();
  for (uint32_t i = 0; i < n; i++) {
    dst[i] = rb->buf[(t + i) & rb->mask];
  }
  RB_BARRIER();
  rb->tail = t + n;
  return n;
}

void rb_drop_all(ringbuf_t *rb)
{
  rb->tail = rb->head;
}
