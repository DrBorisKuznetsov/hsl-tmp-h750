/*
 * Storage of calibration and settings (stage 5): two copies A/B in adjacent sectors of the external
 * flash (QSPI W25Q64 on the WeAct module), each write goes to the older copy.
 *
 * Record in a sector:  magic "HSLC" | ver u16 | len u16 | seq u32 | payload[len] | crc32 u32
 * (little-endian, CRC-32/IEEE over all bytes from magic to the end of payload). A valid record has magic,
 * a known version, len <= CAL_PAYLOAD_MAX and a matching CRC. On read the valid copy with the
 * larger seq is taken (wraparound comparison, as for counters). Write: erase the sector of the copy
 * that is NOT current, write seq + 1 there, read back and verify. A power failure during
 * a write damages only the copy being written: the current one survives.
 *
 * The module does not touch hardware: flash operations are passed in cal_flash_t (on the host, a RAM
 * emulation in tests/host/test_cal_store.c).
 */
#ifndef CAL_STORE_H
#define CAL_STORE_H

#include <stddef.h>
#include <stdint.h>

#define CAL_MAGIC        0x434C5348UL   /* "HSLC" */
#define CAL_VERSION      1U
#define CAL_HDR_SIZE     12U
#define CAL_PAYLOAD_MAX  1024U
#define CAL_SECTOR_SIZE  4096U

typedef struct {
  int  (*read)(void *ctx, uint32_t addr, uint8_t *buf, size_t len);         /* 0 = success */
  int  (*erase_sector)(void *ctx, uint32_t addr);                          /* 0 = success */
  int  (*program)(void *ctx, uint32_t addr, const uint8_t *buf, size_t len); /* 0 = success */
  void *ctx;
  uint32_t base;          /* address of copy A; copy B is base + CAL_SECTOR_SIZE */
} cal_flash_t;

/* Payload (version 1). Fields are only appended; when a shorter record is read,
 * the missing fields get default values. */
typedef struct {
  double   rtop[6];       /* Ω, 101..106 */
  double   beta[6];       /* K */
  double   r25[6];        /* Ω */
  uint8_t  ow_map[8][8];  /* ROM for 201..208 */
  uint8_t  ow_mapped;     /* mask of mapped channels */
  uint8_t  nplc;
  uint8_t  line_hz;
  uint16_t scan_mask;
  /* added in 0.12 (adc-corr): ADC offset correction, sm_adc_corr_q */
  double   adc_cs;        /* F */
  double   adc_qr;
  uint8_t  adc_corr;      /* 1 = enabled (:SENS:CORR ON) */
} cal_data_t;

enum {
  CAL_OK = 0,
  CAL_EMPTY,          /* no valid copy: defaults */
  CAL_ERR_IO,         /* flash operation error */
  CAL_ERR_VERIFY,     /* read-back does not match */
};

typedef struct {
  int      slot;          /* current copy: 0 = A, 1 = B, -1 = none */
  uint32_t seq;           /* its sequence number */
  int      valid[2];      /* validity of the copies at the last read */
  uint32_t writes;        /* writes since start */
} cal_state_t;

void     cal_defaults(cal_data_t *d);
/* Pack/unpack (little-endian, unaligned); unpack reads len bytes */
size_t   cal_pack(const cal_data_t *d, uint8_t *buf, size_t size);
void     cal_unpack(cal_data_t *d, const uint8_t *buf, size_t len);
uint32_t cal_crc32(const uint8_t *buf, size_t len);

/* Read the current copy: CAL_OK, CAL_EMPTY (d = defaults) or CAL_ERR_IO */
int cal_load(const cal_flash_t *f, cal_state_t *st, cal_data_t *d);
/* Write to the other copy and verify; on success it becomes current */
int cal_store(const cal_flash_t *f, cal_state_t *st, const cal_data_t *d);
/* Erase both copies (factory values) */
int cal_erase_all(const cal_flash_t *f, cal_state_t *st);
/* Test (service command CALCORRUPT): corrupt copy slot (0 = A, 1 = B) without erasing,
 * by zeroing the first magic byte. State st is unchanged: the damage shows at the next boot. */
int cal_corrupt(const cal_flash_t *f, int slot);

#endif /* CAL_STORE_H */
