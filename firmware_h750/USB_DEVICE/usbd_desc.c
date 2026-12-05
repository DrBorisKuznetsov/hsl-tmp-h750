/*
 * Дескрипторы USB: виртуальный COM-порт (класс CDC ACM).
 * VID/PID — стандартная пара ST для Virtual COM Port (0483:5740).
 * Windows 10/11 подключает встроенный драйвер usbser.sys по классу CDC,
 * ставить драйвер ST VCP не нужно.
 */
#include "usbd_core.h"
#include "usbd_desc.h"
#include "usbd_conf.h"

#define USBD_VID                     0x0483U
#define USBD_PID_FS                  0x5740U
#define USBD_LANGID_STRING           0x0409U
#define USBD_MANUFACTURER_STRING     "HighSNR Lab"
#define USBD_PRODUCT_STRING_FS       "HSL-TMP Thermometer H750"
#define USBD_CONFIGURATION_STRING_FS "CDC Config"
#define USBD_INTERFACE_STRING_FS     "CDC Interface"

#define USB_SIZ_STRING_SERIAL        0x1AU
#define UID_ADDR                     UID_BASE  /* STM32H7: 0x1FF1E800 */

static uint8_t *dev_desc(USBD_SpeedTypeDef speed, uint16_t *length);
static uint8_t *langid_desc(USBD_SpeedTypeDef speed, uint16_t *length);
static uint8_t *mfr_desc(USBD_SpeedTypeDef speed, uint16_t *length);
static uint8_t *product_desc(USBD_SpeedTypeDef speed, uint16_t *length);
static uint8_t *serial_desc(USBD_SpeedTypeDef speed, uint16_t *length);
static uint8_t *config_desc(USBD_SpeedTypeDef speed, uint16_t *length);
static uint8_t *iface_desc(USBD_SpeedTypeDef speed, uint16_t *length);

USBD_DescriptorsTypeDef FS_Desc = {
  dev_desc, langid_desc, mfr_desc, product_desc, serial_desc, config_desc, iface_desc
};

__ALIGN_BEGIN static uint8_t USBD_FS_DeviceDesc[USB_LEN_DEV_DESC] __ALIGN_END = {
  0x12,                       /* bLength */
  USB_DESC_TYPE_DEVICE,       /* bDescriptorType */
  0x00, 0x02,                 /* bcdUSB 2.00 */
  0x02,                       /* bDeviceClass: CDC */
  0x02,                       /* bDeviceSubClass */
  0x00,                       /* bDeviceProtocol */
  USB_MAX_EP0_SIZE,           /* bMaxPacketSize0 */
  LOBYTE(USBD_VID), HIBYTE(USBD_VID),
  LOBYTE(USBD_PID_FS), HIBYTE(USBD_PID_FS),
  0x00, 0x02,                 /* bcdDevice 2.00 */
  USBD_IDX_MFC_STR,
  USBD_IDX_PRODUCT_STR,
  USBD_IDX_SERIAL_STR,
  USBD_MAX_NUM_CONFIGURATION
};

__ALIGN_BEGIN static uint8_t USBD_LangIDDesc[USB_LEN_LANGID_STR_DESC] __ALIGN_END = {
  USB_LEN_LANGID_STR_DESC, USB_DESC_TYPE_STRING,
  LOBYTE(USBD_LANGID_STRING), HIBYTE(USBD_LANGID_STRING)
};

__ALIGN_BEGIN static uint8_t USBD_StrDesc[USBD_MAX_STR_DESC_SIZ] __ALIGN_END;

__ALIGN_BEGIN static uint8_t USBD_StringSerial[USB_SIZ_STRING_SERIAL] __ALIGN_END = {
  USB_SIZ_STRING_SERIAL, USB_DESC_TYPE_STRING,
};

static void int_to_unicode(uint32_t value, uint8_t *pbuf, uint8_t len)
{
  for (uint8_t idx = 0; idx < len; idx++) {
    uint8_t nib = (uint8_t)(value >> 28);
    pbuf[2U * idx] = (nib < 0xAU) ? (uint8_t)(nib + '0') : (uint8_t)(nib + 'A' - 10U);
    pbuf[2U * idx + 1U] = 0;
    value <<= 4;
  }
}

/* Серийный номер строится из 96-битного UID кристалла */
static void get_serial(void)
{
  uint32_t s0 = *(uint32_t *)(UID_ADDR + 0U);
  uint32_t s1 = *(uint32_t *)(UID_ADDR + 4U);
  uint32_t s2 = *(uint32_t *)(UID_ADDR + 8U);
  s0 += s2;
  int_to_unicode(s0, &USBD_StringSerial[2], 8);
  int_to_unicode(s1, &USBD_StringSerial[18], 4);
}

static uint8_t *dev_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{ (void)speed; *length = sizeof(USBD_FS_DeviceDesc); return USBD_FS_DeviceDesc; }

static uint8_t *langid_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{ (void)speed; *length = sizeof(USBD_LangIDDesc); return USBD_LangIDDesc; }

static uint8_t *mfr_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{ (void)speed; USBD_GetString((uint8_t *)USBD_MANUFACTURER_STRING, USBD_StrDesc, length); return USBD_StrDesc; }

static uint8_t *product_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{ (void)speed; USBD_GetString((uint8_t *)USBD_PRODUCT_STRING_FS, USBD_StrDesc, length); return USBD_StrDesc; }

static uint8_t *serial_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{ (void)speed; *length = USB_SIZ_STRING_SERIAL; get_serial(); return USBD_StringSerial; }

static uint8_t *config_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{ (void)speed; USBD_GetString((uint8_t *)USBD_CONFIGURATION_STRING_FS, USBD_StrDesc, length); return USBD_StrDesc; }

static uint8_t *iface_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{ (void)speed; USBD_GetString((uint8_t *)USBD_INTERFACE_STRING_FS, USBD_StrDesc, length); return USBD_StrDesc; }
