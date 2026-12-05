/*
 * Кольцевой буфер байтов: один писатель и один читатель (например, прерывание и
 * основной цикл). Размер — степень двойки, хранилище задаёт вызывающий.
 * Без HAL; проверяется модульными тестами на ПК (tests/host).
 */
#ifndef RINGBUF_H
#define RINGBUF_H

#include <stdint.h>

typedef struct {
  uint8_t          *buf;
  uint32_t          mask;     /* размер - 1 */
  volatile uint32_t head;     /* пишет писатель */
  volatile uint32_t tail;     /* пишет читатель */
} ringbuf_t;

/* size — степень двойки >= 2; 0 — ошибка размера */
int      rb_init(ringbuf_t *rb, uint8_t *storage, uint32_t size);
uint32_t rb_count(const ringbuf_t *rb);
uint32_t rb_free(const ringbuf_t *rb);   /* вмещается не более size - 1 байт */
int      rb_put(ringbuf_t *rb, uint8_t c);                       /* 1 — записан */
uint32_t rb_write(ringbuf_t *rb, const uint8_t *src, uint32_t n); /* сколько записано */
int      rb_get(ringbuf_t *rb);                                   /* байт или -1 */
uint32_t rb_read(ringbuf_t *rb, uint8_t *dst, uint32_t n);
/* Сброс со стороны читателя: всё накопленное отбрасывается */
void     rb_drop_all(ringbuf_t *rb);

#endif /* RINGBUF_H */
