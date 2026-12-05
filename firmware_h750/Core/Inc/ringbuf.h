/*
 * Byte ring buffer: one writer and one reader (e.g. an interrupt and the
 * main loop). Size is a power of two, storage is provided by the caller.
 * No HAL; covered by host unit tests (tests/host).
 */
#ifndef RINGBUF_H
#define RINGBUF_H

#include <stdint.h>

typedef struct {
  uint8_t          *buf;
  uint32_t          mask;     /* size - 1 */
  volatile uint32_t head;     /* written by the writer */
  volatile uint32_t tail;     /* written by the reader */
} ringbuf_t;

/* size is a power of two >= 2; 0 = bad size */
int      rb_init(ringbuf_t *rb, uint8_t *storage, uint32_t size);
uint32_t rb_count(const ringbuf_t *rb);
uint32_t rb_free(const ringbuf_t *rb);   /* holds at most size - 1 bytes */
int      rb_put(ringbuf_t *rb, uint8_t c);                       /* 1 = stored */
uint32_t rb_write(ringbuf_t *rb, const uint8_t *src, uint32_t n); /* bytes stored */
int      rb_get(ringbuf_t *rb);                                   /* byte or -1 */
uint32_t rb_read(ringbuf_t *rb, uint8_t *dst, uint32_t n);
/* Reset from the reader side: everything pending is dropped */
void     rb_drop_all(ringbuf_t *rb);

#endif /* RINGBUF_H */
