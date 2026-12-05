/*
 * Calibration storage: two copies A/B with sequence number and CRC-32 (see cal_store.h).
 */
#include "cal_store.h"
#include "sensor_math.h"
#include <string.h>

#define CAL_REC_MAX  (CAL_HDR_SIZE + CAL_PAYLOAD_MAX + 4U)

/* ---------- CRC-32/IEEE (reflected polynomial 0xEDB88320), table-less ---------- */

uint32_t cal_crc32(const uint8_t *buf, size_t len)
{
  uint32_t c = 0xFFFFFFFFUL;
  for (size_t i = 0; i < len; i++) {
    c ^= buf[i];
    for (int k = 0; k < 8; k++) {
      c = (c >> 1) ^ (0xEDB88320UL & (0U - (c & 1U)));
    }
  }
  return c ^ 0xFFFFFFFFUL;
}

/* ---------- packing ---------- */

static void put_u16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint16_t get_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get_u32(const uint8_t *p)
{
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put_f64(uint8_t *p, double v)
{
  uint64_t u;
  memcpy(&u, &v, 8);
  put_u32(p, (uint32_t)u);
  put_u32(p + 4, (uint32_t)(u >> 32));
}
static double get_f64(const uint8_t *p)
{
  uint64_t u = (uint64_t)get_u32(p) | ((uint64_t)get_u32(p + 4) << 32);
  double v;
  memcpy(&v, &u, 8);
  return v;
}

void cal_defaults(cal_data_t *d)
{
  memset(d, 0, sizeof(*d));
  for (int i = 0; i < 6; i++) {
    d->rtop[i] = 100000.0;
    d->beta[i] = 3950.0;
    d->r25[i] = 100000.0;
  }
  d->nplc = 5;
  d->line_hz = 50;
  d->scan_mask = 0xC07FU;       /* 101..106, 201, 301, 302 */
  d->adc_cs = SM_ADC_CS_DEFAULT;
  d->adc_qr = SM_ADC_QR_DEFAULT;
  d->adc_corr = 0;
}

/* Field order of version 1: rtop, beta, r25 (6 doubles each), ow_map (64), ow_mapped, nplc,
 * line_hz, scan_mask (u16): 144 + 64 + 3 + 2 = 213 bytes in total */
#define CAL_V1_SIZE  (18U * 8U + 64U + 3U + 2U)
/* + adc_cs, adc_qr (f64), adc_corr (u8): 230 bytes */
#define CAL_V1B_SIZE (CAL_V1_SIZE + 8U + 8U + 1U)

size_t cal_pack(const cal_data_t *d, uint8_t *buf, size_t size)
{
  if (size < CAL_V1B_SIZE) {
    return 0;
  }
  uint8_t *p = buf;
  for (int i = 0; i < 6; i++, p += 8) put_f64(p, d->rtop[i]);
  for (int i = 0; i < 6; i++, p += 8) put_f64(p, d->beta[i]);
  for (int i = 0; i < 6; i++, p += 8) put_f64(p, d->r25[i]);
  memcpy(p, d->ow_map, 64);
  p += 64;
  *p++ = d->ow_mapped;
  *p++ = d->nplc;
  *p++ = d->line_hz;
  put_u16(p, d->scan_mask);
  p += 2;
  put_f64(p, d->adc_cs);
  p += 8;
  put_f64(p, d->adc_qr);
  p += 8;
  *p++ = d->adc_corr;
  return (size_t)(p - buf);
}

void cal_unpack(cal_data_t *d, const uint8_t *buf, size_t len)
{
  cal_defaults(d);
  size_t off = 0;
#define HAVE(n) (off + (n) <= len)
  for (int i = 0; i < 6 && HAVE(8); i++, off += 8) d->rtop[i] = get_f64(buf + off);
  for (int i = 0; i < 6 && HAVE(8); i++, off += 8) d->beta[i] = get_f64(buf + off);
  for (int i = 0; i < 6 && HAVE(8); i++, off += 8) d->r25[i] = get_f64(buf + off);
  if (HAVE(64)) { memcpy(d->ow_map, buf + off, 64); off += 64; }
  if (HAVE(1)) d->ow_mapped = buf[off++];
  if (HAVE(1)) d->nplc = buf[off++];
  if (HAVE(1)) d->line_hz = buf[off++];
  if (HAVE(2)) { d->scan_mask = get_u16(buf + off); off += 2; }
  if (HAVE(8)) { d->adc_cs = get_f64(buf + off); off += 8; }
  if (HAVE(8)) { d->adc_qr = get_f64(buf + off); off += 8; }
  if (HAVE(1)) d->adc_corr = buf[off++];
#undef HAVE
}

/* ---------- copies ---------- */

static uint32_t slot_addr(const cal_flash_t *f, int slot)
{
  return f->base + (uint32_t)slot * CAL_SECTOR_SIZE;
}

/* Check a copy: 1 = valid (seq, payload, len filled), 0 = not valid, -1 = read error */
static int read_slot(const cal_flash_t *f, int slot, uint8_t *rec, uint32_t *seq, size_t *plen)
{
  if (f->read(f->ctx, slot_addr(f, slot), rec, CAL_HDR_SIZE) != 0) {
    return -1;
  }
  if (get_u32(rec) != CAL_MAGIC || get_u16(rec + 4) != CAL_VERSION) {
    return 0;
  }
  size_t len = get_u16(rec + 6);
  if (len == 0U || len > CAL_PAYLOAD_MAX) {
    return 0;
  }
  if (f->read(f->ctx, slot_addr(f, slot) + CAL_HDR_SIZE, rec + CAL_HDR_SIZE, len + 4U) != 0) {
    return -1;
  }
  if (cal_crc32(rec, CAL_HDR_SIZE + len) != get_u32(rec + CAL_HDR_SIZE + len)) {
    return 0;
  }
  *seq = get_u32(rec + 8);
  *plen = len;
  return 1;
}

int cal_load(const cal_flash_t *f, cal_state_t *st, cal_data_t *d)
{
  static uint8_t rec[2][CAL_REC_MAX];
  uint32_t seq[2] = { 0, 0 };
  size_t len[2] = { 0, 0 };
  int v[2];
  for (int s = 0; s < 2; s++) {
    v[s] = read_slot(f, s, rec[s], &seq[s], &len[s]);
    if (v[s] < 0) {
      st->slot = -1;
      cal_defaults(d);
      return CAL_ERR_IO;
    }
    st->valid[s] = v[s];
  }
  int cur;
  if (v[0] && v[1]) {
    cur = ((int32_t)(seq[1] - seq[0]) > 0) ? 1 : 0;
  } else if (v[0]) {
    cur = 0;
  } else if (v[1]) {
    cur = 1;
  } else {
    st->slot = -1;
    st->seq = 0;
    cal_defaults(d);
    return CAL_EMPTY;
  }
  st->slot = cur;
  st->seq = seq[cur];
  cal_unpack(d, rec[cur] + CAL_HDR_SIZE, len[cur]);
  return CAL_OK;
}

int cal_store(const cal_flash_t *f, cal_state_t *st, const cal_data_t *d)
{
  static uint8_t rec[CAL_REC_MAX];
  static uint8_t chk[CAL_REC_MAX];
  size_t len = cal_pack(d, rec + CAL_HDR_SIZE, CAL_PAYLOAD_MAX);
  uint32_t seq = (st->slot >= 0) ? st->seq + 1U : 1U;
  int target = (st->slot == 0) ? 1 : 0;       /* no current copy: write A */
  put_u32(rec, CAL_MAGIC);
  put_u16(rec + 4, CAL_VERSION);
  put_u16(rec + 6, (uint16_t)len);
  put_u32(rec + 8, seq);
  put_u32(rec + CAL_HDR_SIZE + len, cal_crc32(rec, CAL_HDR_SIZE + len));
  size_t total = CAL_HDR_SIZE + len + 4U;

  uint32_t a = slot_addr(f, target);
  if (f->erase_sector(f->ctx, a) != 0 || f->program(f->ctx, a, rec, total) != 0) {
    st->valid[target] = 0;
    return CAL_ERR_IO;
  }
  if (f->read(f->ctx, a, chk, total) != 0) {
    st->valid[target] = 0;
    return CAL_ERR_IO;
  }
  if (memcmp(rec, chk, total) != 0) {
    st->valid[target] = 0;
    return CAL_ERR_VERIFY;
  }
  st->slot = target;
  st->seq = seq;
  st->valid[target] = 1;
  st->writes++;
  return CAL_OK;
}

int cal_erase_all(const cal_flash_t *f, cal_state_t *st)
{
  int rc = CAL_OK;
  for (int s = 0; s < 2; s++) {
    if (f->erase_sector(f->ctx, slot_addr(f, s)) != 0) {
      rc = CAL_ERR_IO;
    }
    st->valid[s] = 0;
  }
  st->slot = -1;
  st->seq = 0;
  return rc;
}

int cal_corrupt(const cal_flash_t *f, int slot)
{
  static const uint8_t zero = 0x00U;
  if (slot != 0 && slot != 1) {
    return CAL_ERR_IO;
  }
  /* NOR: programming 0 into the first magic byte ('H' = 0x48) always changes it */
  return f->program(f->ctx, slot_addr(f, slot), &zero, 1U) == 0 ? CAL_OK : CAL_ERR_IO;
}
