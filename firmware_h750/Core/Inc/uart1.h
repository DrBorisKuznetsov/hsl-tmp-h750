/*
 * USART1 (PA9 TX, PA10 RX, 115200 8N1): приём кольцевым DMA (DMA1 Stream0, буфер в
 * AXI SRAM), передача из кольцевого буфера по прерыванию TXFNF. Ничего не ждёт.
 */
#ifndef UART1_H
#define UART1_H

#include <stdint.h>

typedef struct {
  uint32_t rx_bytes;
  uint32_t fe;          /* ошибки кадра */
  uint32_t ne;          /* шум */
  uint32_t ore;         /* переполнение приёмника */
  uint32_t pe;          /* чётность (не используется, 8N1) */
  uint32_t rx_lost;     /* DMA обогнал чтение: байты потеряны */
  uint32_t tx_drop;     /* не поместилось в буфер передачи */
} uart1_stats_t;

void uart1_init(void);

/* Очередной принятый байт: 0..255, -1 — нет данных.
 * *err = 1, если на этом байте зафиксирована ошибка приёма (байт следует отбросить). */
int  uart1_getc(int *err);

/* Поставить в очередь передачи; возвращает число принятых байт */
uint32_t uart1_write(const uint8_t *buf, uint32_t len);

/* Свободное место в очереди передачи, байт */
uint32_t uart1_tx_free(void);

/* 1 — очередь передачи пуста и последний байт ушёл */
int  uart1_tx_idle(void);

const volatile uart1_stats_t *uart1_stats(void);

#endif /* UART1_H */
