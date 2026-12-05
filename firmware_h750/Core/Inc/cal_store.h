/*
 * Хранение калибровок и настроек (этап 5): две копии A/B в соседних секторах внешней flash
 * (QSPI W25Q64 модуля WeAct), запись по очереди в более старую копию.
 *
 * Запись в секторе:  magic "HSLC" | ver u16 | len u16 | seq u32 | payload[len] | crc32 u32
 * (little-endian, CRC-32/IEEE по всем байтам от magic до конца payload). Верная запись — magic,
 * известная версия, len <= CAL_PAYLOAD_MAX и совпавшая CRC. При чтении берётся верная копия с
 * большим seq (сравнение с переносом, как у счётчиков). Запись: стереть сектор копии, которая
 * НЕ является текущей, записать туда seq + 1, прочитать и сверить. Сбой питания во время
 * записи портит только записываемую копию: текущая остаётся.
 *
 * Модуль не обращается к железу: операции flash передаются в cal_flash_t (на ПК — эмуляция
 * в ОЗУ, tests/host/test_cal_store.c).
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
  int  (*read)(void *ctx, uint32_t addr, uint8_t *buf, size_t len);         /* 0 — успешно */
  int  (*erase_sector)(void *ctx, uint32_t addr);                          /* 0 — успешно */
  int  (*program)(void *ctx, uint32_t addr, const uint8_t *buf, size_t len); /* 0 — успешно */
  void *ctx;
  uint32_t base;          /* адрес копии A; копия B — base + CAL_SECTOR_SIZE */
} cal_flash_t;

/* Содержимое (версия 1). Поля только добавляются в конец; при чтении более короткой
 * записи недостающие поля получают значения по умолчанию. */
typedef struct {
  double   rtop[6];       /* Ом, 101..106 */
  double   beta[6];       /* K */
  double   r25[6];        /* Ом */
  uint8_t  ow_map[8][8];  /* ROM для 201..208 */
  uint8_t  ow_mapped;     /* маска привязанных каналов */
  uint8_t  nplc;
  uint8_t  line_hz;
  uint16_t scan_mask;
  /* дополнено в 0.12 (adc-corr): поправка смещения АЦП, sm_adc_corr_q */
  double   adc_cs;        /* Ф */
  double   adc_qr;
  uint8_t  adc_corr;      /* 1 — включена (:SENS:CORR ON) */
} cal_data_t;

enum {
  CAL_OK = 0,
  CAL_EMPTY,          /* ни одной верной копии: значения по умолчанию */
  CAL_ERR_IO,         /* ошибка операции flash */
  CAL_ERR_VERIFY,     /* записанное не совпало при чтении */
};

typedef struct {
  int      slot;          /* текущая копия: 0 — A, 1 — B, -1 — нет */
  uint32_t seq;           /* её номер */
  int      valid[2];      /* верность копий при последнем чтении */
  uint32_t writes;        /* записей с запуска */
} cal_state_t;

void     cal_defaults(cal_data_t *d);
/* Упаковка/распаковка (little-endian, без выравнивания); unpack — по len байт */
size_t   cal_pack(const cal_data_t *d, uint8_t *buf, size_t size);
void     cal_unpack(cal_data_t *d, const uint8_t *buf, size_t len);
uint32_t cal_crc32(const uint8_t *buf, size_t len);

/* Прочитать текущую копию: CAL_OK, CAL_EMPTY (d — по умолчанию) или CAL_ERR_IO */
int cal_load(const cal_flash_t *f, cal_state_t *st, cal_data_t *d);
/* Записать в другую копию и проверить; при успехе она становится текущей */
int cal_store(const cal_flash_t *f, cal_state_t *st, const cal_data_t *d);
/* Стереть обе копии (заводские значения) */
int cal_erase_all(const cal_flash_t *f, cal_state_t *st);
/* Испытание (сервисная команда CALCORRUPT): испортить копию slot (0 — A, 1 — B) без стирания —
 * обнулить первый байт magic. Состояние st не меняется: порча видна при следующей загрузке. */
int cal_corrupt(const cal_flash_t *f, int slot);

#endif /* CAL_STORE_H */
