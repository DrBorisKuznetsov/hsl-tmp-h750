#ifndef DHT22_H
#define DHT22_H

#include <stdint.h>

enum {
  DHT_OK           = 0,
  DHT_ERR_LINE_LOW = 1,
  DHT_ERR_NO_RESP  = 2,
  DHT_ERR_TIMEOUT  = 3,   /* frame cut short (fewer than 42 falling edges) */
  DHT_ERR_CRC      = 4,
  DHT_ERR_FRAME    = 5,   /* interval out of tolerance or extra edges */
  DHT_ERR_NONE     = 6,   /* not polled yet */
};

typedef struct {
  double   rh;
  double   temp_c;
  uint8_t  raw[5];
  int      status;
  uint32_t t_ms;        /* HAL_GetTick() of the poll */
  uint32_t seq;         /* poll number */
} dht22_reading_t;

typedef struct {
  uint32_t reads, ok, line_low, no_resp, timeout, crc, frame;
  uint32_t last_falls;  /* falling edges in the last frame */
} dht22_stats_t;

/*
 * DHT22 polling on PD5 without disabling interrupts: 1.5 ms start pulse (non-blocking), then
 * the line is released, falling edges are captured by the EXTI5 interrupt (DWT CYCCNT stamps), the frame
 * is decoded by sm_dht22_from_falls(). Polled at most once per DHT22_MIN_INTERVAL_MS (sensor limit);
 * the last value is cached.
 */
#define DHT22_START_US         1500U
#define DHT22_MIN_INTERVAL_MS  2000U
#define DHT22_FRAME_MS         8U

void dht22_init(void);
int  dht22_line_level(void);
void dht22_poll(void);                 /* from the main loop */
/* The last value is younger than DHT22_MIN_INTERVAL_MS and valid: 1 */
int  dht22_fresh(void);
/* Request a new poll (runs as soon as 2 s have passed since the previous one);
 * returns the number to compare with dht22_last()->seq */
uint32_t dht22_request(void);
const dht22_reading_t *dht22_last(void);
const dht22_stats_t   *dht22_stats(void);
const char *dht22_err_str(int status);

#endif /* DHT22_H */
