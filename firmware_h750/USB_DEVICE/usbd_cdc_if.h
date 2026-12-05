#ifndef USBD_CDC_IF_H
#define USBD_CDC_IF_H

#include "usbd_cdc.h"

extern USBD_CDC_ItfTypeDef USBD_Interface_fops_FS;

typedef struct {
  uint32_t rx_bytes;
  uint32_t rx_ovf;          /* lost on reception (should stay 0) */
  uint32_t rx_pauses;       /* reception paused: buffer full, host waited */
  uint32_t tx_bytes;
  uint32_t tx_drop;         /* did not fit into the transmit buffer */
  uint32_t tx_closed_drop;  /* dropped: host port closed (DTR = 0) */
  uint32_t opens, closes;   /* DTR edges */
  uint32_t flushes;         /* buffer clears on port close */
} cdc_stats_t;

/* Received byte, or -1 if the buffer is empty */
int cdc_getc(void);

/* Queue for transmission without waiting; returns the number of bytes accepted.
 * With DTR = 0 or no USB configuration the data is dropped (returns 0). */
uint32_t cdc_write(const uint8_t *buf, uint32_t len);

/* Call from the main loop: sends the queue, resumes reception, clears buffers */
void cdc_poll(void);

/* Free space in the transmit queue, bytes */
uint32_t cdc_tx_free(void);

/* 1 = transmit queue empty and the endpoint is free */
int cdc_tx_idle(void);

/* 1 = host terminal is open (DTR = 1) */
uint8_t cdc_dtr(void);

const volatile cdc_stats_t *cdc_stats(void);

#endif /* USBD_CDC_IF_H */
