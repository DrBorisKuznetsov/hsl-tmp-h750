/*
 * USART1 (PA9 TX, PA10 RX, 115200 8N1): reception by circular DMA (DMA1 Stream0, buffer in
 * AXI SRAM), transmission from a ring buffer on the TXFNF interrupt. Never blocks.
 */
#ifndef UART1_H
#define UART1_H

#include <stdint.h>

typedef struct {
  uint32_t rx_bytes;
  uint32_t fe;          /* framing errors */
  uint32_t ne;          /* noise */
  uint32_t ore;         /* receiver overrun */
  uint32_t pe;          /* parity (unused, 8N1) */
  uint32_t rx_lost;     /* DMA overtook the reader: bytes lost */
  uint32_t tx_drop;     /* did not fit into the transmit buffer */
} uart1_stats_t;

void uart1_init(void);

/* Next received byte: 0..255, -1 = no data.
 * *err = 1 if a receive error was flagged on this byte (the byte should be dropped). */
int  uart1_getc(int *err);

/* Queue for transmission; returns the number of bytes accepted */
uint32_t uart1_write(const uint8_t *buf, uint32_t len);

/* Free space in the transmit queue, bytes */
uint32_t uart1_tx_free(void);

/* 1 = transmit queue empty and the last byte has left */
int  uart1_tx_idle(void);

const volatile uart1_stats_t *uart1_stats(void);

#endif /* UART1_H */
