#ifndef USBD_CDC_IF_H
#define USBD_CDC_IF_H

#include "usbd_cdc.h"

extern USBD_CDC_ItfTypeDef USBD_Interface_fops_FS;

typedef struct {
  uint32_t rx_bytes;
  uint32_t rx_ovf;          /* потеряно при приёме (должно оставаться 0) */
  uint32_t rx_pauses;       /* приём приостанавливался: буфер полон, ПК ждал */
  uint32_t tx_bytes;
  uint32_t tx_drop;         /* не поместилось в буфер передачи */
  uint32_t tx_closed_drop;  /* отброшено: порт на ПК закрыт (DTR = 0) */
  uint32_t opens, closes;   /* фронты DTR */
  uint32_t flushes;         /* очистки буферов при закрытии порта */
} cdc_stats_t;

/* Принятый байт или -1, если буфер пуст */
int cdc_getc(void);

/* Поставить в очередь передачи, не ожидая; возвращает число принятых байт.
 * При DTR = 0 или без конфигурации USB данные отбрасываются (возвращает 0). */
uint32_t cdc_write(const uint8_t *buf, uint32_t len);

/* Вызывать из основного цикла: отправка очереди, возобновление приёма, очистка */
void cdc_poll(void);

/* Свободное место в очереди передачи, байт */
uint32_t cdc_tx_free(void);

/* 1 — очередь передачи пуста и конечная точка свободна */
int cdc_tx_idle(void);

/* 1 — терминал на стороне ПК открыт (DTR = 1) */
uint8_t cdc_dtr(void);

const volatile cdc_stats_t *cdc_stats(void);

#endif /* USBD_CDC_IF_H */
