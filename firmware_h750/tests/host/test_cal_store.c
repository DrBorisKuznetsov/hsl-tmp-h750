/*
 * Unit tests of calibration storage (cal_store.c) on a RAM emulation of NOR flash:
 * erase to 0xFF, programming only clears bits, power loss in the middle of a write,
 * operation errors, bit corruption, sequence wraparound.
 */
#include <string.h>
#include "minitest.h"
#include "cal_store.h"

typedef struct {
  uint8_t mem[2 * CAL_SECTOR_SIZE];
  int     fail_read, fail_erase, fail_program;
  long    program_budget;     /* < 0 = unlimited; otherwise bytes until "power loss" */
  int     erases, programs;
} emu_t;

static int emu_read(void *ctx, uint32_t addr, uint8_t *buf, size_t len)
{
  emu_t *e = (emu_t *)ctx;
  if (e->fail_read || addr + len > sizeof(e->mem)) return -1;
  memcpy(buf, e->mem + addr, len);
  return 0;
}

static int emu_erase(void *ctx, uint32_t addr)
{
  emu_t *e = (emu_t *)ctx;
  if (e->fail_erase || addr % CAL_SECTOR_SIZE || addr >= sizeof(e->mem)) return -1;
  memset(e->mem + addr, 0xFF, CAL_SECTOR_SIZE);
  e->erases++;
  return 0;
}

static int emu_program(void *ctx, uint32_t addr, const uint8_t *buf, size_t len)
{
  emu_t *e = (emu_t *)ctx;
  if (e->fail_program || addr + len > sizeof(e->mem)) return -1;
  for (size_t i = 0; i < len; i++) {
    if (e->program_budget == 0) {
      return 0;                       /* power lost: the rest is not written, no error visible */
    }
    if (e->program_budget > 0) e->program_budget--;
    e->mem[addr + i] &= buf[i];       /* NOR: only 1 -> 0 */
  }
  e->programs++;
  return 0;
}

static emu_t emu;
static cal_flash_t fl = { emu_read, emu_erase, emu_program, &emu, 0 };

static void emu_reset(void)
{
  memset(&emu, 0, sizeof(emu));
  memset(emu.mem, 0xFF, sizeof(emu.mem));
  emu.program_budget = -1;
}

static void sample(cal_data_t *d, int k)
{
  cal_defaults(d);
  for (int i = 0; i < 6; i++) {
    d->rtop[i] = 99000.0 + 100.0 * i + k;
    d->beta[i] = 3900.0 + i + 0.25 * k;
    d->r25[i] = 100000.0 - k;
  }
  d->ow_map[0][0] = 0x28;
  d->ow_map[0][7] = (uint8_t)k;
  d->ow_mapped = 0x01;
  d->nplc = 10;
  d->line_hz = 60;
  d->scan_mask = (uint16_t)(0x0060U + (unsigned)k);
  d->adc_cs = 3.5e-12 + 1e-14 * k;
  d->adc_qr = 0.2 + 0.001 * k;
  d->adc_corr = 1;
}

static int same(const cal_data_t *a, const cal_data_t *b)
{
  for (int i = 0; i < 6; i++) {
    if (a->rtop[i] != b->rtop[i] || a->beta[i] != b->beta[i] || a->r25[i] != b->r25[i]) return 0;
  }
  return memcmp(a->ow_map, b->ow_map, 64) == 0 && a->ow_mapped == b->ow_mapped &&
         a->nplc == b->nplc && a->line_hz == b->line_hz && a->scan_mask == b->scan_mask &&
         a->adc_cs == b->adc_cs && a->adc_qr == b->adc_qr && a->adc_corr == b->adc_corr;
}

MT_TEST(crc32_check_value)
{
  MT_ASSERT_EQ_INT(0xCBF43926UL, cal_crc32((const uint8_t *)"123456789", 9));
  MT_ASSERT_EQ_INT(0x00000000UL, cal_crc32((const uint8_t *)"", 0));
}

MT_TEST(pack_unpack_roundtrip)
{
  cal_data_t a, b;
  uint8_t buf[CAL_PAYLOAD_MAX];
  sample(&a, 7);
  size_t n = cal_pack(&a, buf, sizeof(buf));
  MT_ASSERT_EQ_INT(230, (int)n);
  cal_unpack(&b, buf, n);
  MT_ASSERT(same(&a, &b));
  MT_ASSERT_EQ_INT(0, (int)cal_pack(&a, buf, 100));     /* does not fit */
}

MT_TEST(unpack_short_record_fills_defaults)
{
  cal_data_t a, b, def;
  uint8_t buf[CAL_PAYLOAD_MAX];
  sample(&a, 3);
  cal_pack(&a, buf, sizeof(buf));
  cal_unpack(&b, buf, 48);                              /* rtop only */
  cal_defaults(&def);
  MT_ASSERT_NEAR(a.rtop[5], b.rtop[5], 0);
  MT_ASSERT_NEAR(def.beta[0], b.beta[0], 0);
  MT_ASSERT_EQ_INT(def.scan_mask, b.scan_mask);
  MT_ASSERT_EQ_INT(5, b.nplc);
  /* a 0.11 record (213 bytes, without the ADC correction fields): correction defaults to off */
  cal_unpack(&b, buf, 213);
  MT_ASSERT_EQ_INT(a.scan_mask, b.scan_mask);
  MT_ASSERT_NEAR(def.adc_cs, b.adc_cs, 0);
  MT_ASSERT_NEAR(def.adc_qr, b.adc_qr, 0);
  MT_ASSERT_EQ_INT(0, b.adc_corr);
}

MT_TEST(empty_flash_gives_defaults)
{
  cal_state_t st;
  cal_data_t d, def;
  emu_reset();
  memset(&st, 0, sizeof(st));
  MT_ASSERT_EQ_INT(CAL_EMPTY, cal_load(&fl, &st, &d));
  MT_ASSERT_EQ_INT(-1, st.slot);
  cal_defaults(&def);
  MT_ASSERT(same(&d, &def));
}

MT_TEST(store_then_load)
{
  cal_state_t st, st2;
  cal_data_t a, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  sample(&a, 1);
  MT_ASSERT_EQ_INT(CAL_OK, cal_store(&fl, &st, &a));
  MT_ASSERT_EQ_INT(0, st.slot);
  MT_ASSERT_EQ_INT(1, (int)st.seq);
  memset(&st2, 0, sizeof(st2));
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st2, &b));
  MT_ASSERT(same(&a, &b));
  MT_ASSERT_EQ_INT(0, st2.slot);
  MT_ASSERT_EQ_INT(1, st2.valid[0]);
  MT_ASSERT_EQ_INT(0, st2.valid[1]);
}

MT_TEST(stores_alternate_slots)
{
  cal_state_t st;
  cal_data_t a, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  for (int k = 1; k <= 5; k++) {
    sample(&a, k);
    MT_ASSERT_EQ_INT(CAL_OK, cal_store(&fl, &st, &a));
    MT_ASSERT_EQ_INT((k - 1) % 2, st.slot);
    MT_ASSERT_EQ_INT(k, (int)st.seq);
  }
  MT_ASSERT_EQ_INT(5, emu.erases);
  cal_state_t st2;
  memset(&st2, 0, sizeof(st2));
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st2, &b));
  MT_ASSERT(same(&a, &b));
  MT_ASSERT_EQ_INT(5, (int)st2.seq);
  MT_ASSERT(st2.valid[0] && st2.valid[1]);
}

MT_TEST(power_loss_during_program_keeps_old)
{
  cal_state_t st;
  cal_data_t a1, a2, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  sample(&a1, 1);
  cal_store(&fl, &st, &a1);
  sample(&a2, 2);
  int cuts[] = { 0, 1, 11, 12, 100, 227, 228 };          /* 229-byte record */
  for (size_t i = 0; i < sizeof(cuts) / sizeof(cuts[0]); i++) {
    emu.program_budget = cuts[i];
    MT_ASSERT_EQ_INT(CAL_ERR_VERIFY, cal_store(&fl, &st, &a2));
    emu.program_budget = -1;
    cal_state_t s2;
    memset(&s2, 0, sizeof(s2));
    MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &s2, &b));
    MT_ASSERT(same(&a1, &b));
    MT_ASSERT_EQ_INT(0, s2.slot);
  }
  /* after power returns the write succeeds */
  MT_ASSERT_EQ_INT(CAL_OK, cal_store(&fl, &st, &a2));
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st, &b));
  MT_ASSERT(same(&a2, &b));
  MT_ASSERT_EQ_INT(2, (int)st.seq);
}

MT_TEST(erase_or_program_error_reported)
{
  cal_state_t st;
  cal_data_t a, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  sample(&a, 1);
  cal_store(&fl, &st, &a);
  emu.fail_erase = 1;
  MT_ASSERT_EQ_INT(CAL_ERR_IO, cal_store(&fl, &st, &a));
  emu.fail_erase = 0;
  emu.fail_program = 1;
  MT_ASSERT_EQ_INT(CAL_ERR_IO, cal_store(&fl, &st, &a));
  emu.fail_program = 0;
  MT_ASSERT_EQ_INT(0, st.slot);                          /* the current copy did not change */
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st, &b));
  MT_ASSERT(same(&a, &b));
}

MT_TEST(read_error)
{
  cal_state_t st;
  cal_data_t b, def;
  emu_reset();
  memset(&st, 0, sizeof(st));
  emu.fail_read = 1;
  MT_ASSERT_EQ_INT(CAL_ERR_IO, cal_load(&fl, &st, &b));
  cal_defaults(&def);
  MT_ASSERT(same(&b, &def));
}

MT_TEST(bitflip_falls_back_to_other_copy)
{
  cal_state_t st;
  cal_data_t a1, a2, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  sample(&a1, 1);
  cal_store(&fl, &st, &a1);       /* A, seq 1 */
  sample(&a2, 2);
  cal_store(&fl, &st, &a2);       /* B, seq 2 */
  emu.mem[CAL_SECTOR_SIZE + CAL_HDR_SIZE + 5] ^= 0x10;   /* corruption in B */
  memset(&st, 0, sizeof(st));
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st, &b));
  MT_ASSERT(same(&a1, &b));
  MT_ASSERT_EQ_INT(0, st.slot);
  MT_ASSERT_EQ_INT(0, st.valid[1]);
  /* the next write goes to B (not to the current A) and repairs it */
  MT_ASSERT_EQ_INT(CAL_OK, cal_store(&fl, &st, &a2));
  MT_ASSERT_EQ_INT(1, st.slot);
  MT_ASSERT_EQ_INT(2, (int)st.seq);
  /* both corrupted: defaults */
  emu.mem[CAL_HDR_SIZE + 1] ^= 0x01;
  emu.mem[CAL_SECTOR_SIZE + CAL_HDR_SIZE + 1] ^= 0x01;
  MT_ASSERT_EQ_INT(CAL_EMPTY, cal_load(&fl, &st, &b));
}

MT_TEST(corrupt_command)
{
  cal_state_t st;
  cal_data_t a1, a2, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  sample(&a1, 1);
  cal_store(&fl, &st, &a1);       /* A, seq 1 */
  sample(&a2, 2);
  cal_store(&fl, &st, &a2);       /* B, seq 2 */
  MT_ASSERT_EQ_INT(CAL_OK, cal_corrupt(&fl, 1));
  MT_ASSERT_EQ_INT(0x00, emu.mem[CAL_SECTOR_SIZE]);
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st, &b));
  MT_ASSERT(same(&a1, &b));
  MT_ASSERT_EQ_INT(0, st.slot);
  MT_ASSERT_EQ_INT(0, st.valid[1]);
  MT_ASSERT_EQ_INT(CAL_OK, cal_corrupt(&fl, 0));
  MT_ASSERT_EQ_INT(CAL_EMPTY, cal_load(&fl, &st, &b));
  MT_ASSERT_EQ_INT(-1, st.slot);
  MT_ASSERT_EQ_INT(CAL_ERR_IO, cal_corrupt(&fl, 2));
  emu.fail_program = 1;
  MT_ASSERT_EQ_INT(CAL_ERR_IO, cal_corrupt(&fl, 0));
}

MT_TEST(header_checks)
{
  cal_state_t st;
  cal_data_t a, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  sample(&a, 1);
  cal_store(&fl, &st, &a);
  uint8_t keep[CAL_HDR_SIZE];
  memcpy(keep, emu.mem, CAL_HDR_SIZE);
  emu.mem[4] = 2;                                        /* another version */
  MT_ASSERT_EQ_INT(CAL_EMPTY, cal_load(&fl, &st, &b));
  memcpy(emu.mem, keep, CAL_HDR_SIZE);
  emu.mem[6] = 0xFF; emu.mem[7] = 0x7F;                  /* length above the limit */
  MT_ASSERT_EQ_INT(CAL_EMPTY, cal_load(&fl, &st, &b));
  memcpy(emu.mem, keep, CAL_HDR_SIZE);
  emu.mem[0] ^= 0xFF;                                    /* magic */
  MT_ASSERT_EQ_INT(CAL_EMPTY, cal_load(&fl, &st, &b));
  memcpy(emu.mem, keep, CAL_HDR_SIZE);
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st, &b));
}

MT_TEST(seq_wraparound)
{
  cal_state_t st;
  cal_data_t a1, a2, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &b);
  sample(&a1, 1);
  st.slot = 1;                    /* as if the current copy were B with number 0xFFFFFFFE */
  st.seq = 0xFFFFFFFEUL;
  cal_store(&fl, &st, &a1);       /* A, seq 0xFFFFFFFF */
  sample(&a2, 2);
  cal_store(&fl, &st, &a2);       /* B, seq 0 */
  MT_ASSERT_EQ_INT(0, (int)st.seq);
  memset(&st, 0, sizeof(st));
  MT_ASSERT_EQ_INT(CAL_OK, cal_load(&fl, &st, &b));
  MT_ASSERT(same(&a2, &b));
  MT_ASSERT_EQ_INT(1, st.slot);
}

MT_TEST(erase_all)
{
  cal_state_t st;
  cal_data_t a, b;
  emu_reset();
  memset(&st, 0, sizeof(st));
  sample(&a, 1);
  cal_store(&fl, &st, &a);
  cal_store(&fl, &st, &a);
  MT_ASSERT_EQ_INT(CAL_OK, cal_erase_all(&fl, &st));
  MT_ASSERT_EQ_INT(CAL_EMPTY, cal_load(&fl, &st, &b));
  MT_ASSERT_EQ_INT(CAL_OK, cal_store(&fl, &st, &a));
  MT_ASSERT_EQ_INT(0, st.slot);
  MT_ASSERT_EQ_INT(1, (int)st.seq);
}

MT_TEST(random_power_loss_stress)
{
  /* 2000 writes, every third cut at a random point: after each attempt
   * either the new value or the last successfully written one is read */
  cal_state_t st;
  cal_data_t a, last, b;
  uint32_t rnd = 12345;
  int bad = 0, cut = 0;
  emu_reset();
  memset(&st, 0, sizeof(st));
  cal_load(&fl, &st, &last);
  for (int k = 1; k <= 2000; k++) {
    sample(&a, k);
    rnd = rnd * 1103515245UL + 12345UL;
    if ((rnd >> 16) % 3 == 0) {
      emu.program_budget = (long)((rnd >> 8) % 229);
      cut++;
    }
    int rc = cal_store(&fl, &st, &a);
    emu.program_budget = -1;
    if (rc == CAL_OK) {
      last = a;
    }
    cal_state_t s2;
    memset(&s2, 0, sizeof(s2));
    if (cal_load(&fl, &s2, &b) != CAL_OK || !same(&b, &last)) {
      bad++;
    }
  }
  MT_ASSERT(cut > 500);
  MT_ASSERT_EQ_INT(0, bad);
}

int main(void)
{
  MT_RUN(crc32_check_value);
  MT_RUN(pack_unpack_roundtrip);
  MT_RUN(unpack_short_record_fills_defaults);
  MT_RUN(empty_flash_gives_defaults);
  MT_RUN(store_then_load);
  MT_RUN(stores_alternate_slots);
  MT_RUN(power_loss_during_program_keeps_old);
  MT_RUN(erase_or_program_error_reported);
  MT_RUN(read_error);
  MT_RUN(bitflip_falls_back_to_other_copy);
  MT_RUN(corrupt_command);
  MT_RUN(header_checks);
  MT_RUN(seq_wraparound);
  MT_RUN(erase_all);
  MT_RUN(random_power_loss_stress);
  return MT_REPORT();
}
