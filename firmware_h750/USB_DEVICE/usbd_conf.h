#ifndef USBD_CONF_H
#define USBD_CONF_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stm32h7xx.h"
#include "stm32h7xx_hal.h"

#define USBD_MAX_NUM_INTERFACES        2U   /* CDC: control + data */
#define USBD_MAX_NUM_CONFIGURATION     1U
#define USBD_MAX_STR_DESC_SIZ          512U
#define USBD_DEBUG_LEVEL               0U
#define USBD_LPM_ENABLED               0U
#define USBD_SELF_POWERED              0U   /* bus-powered */
#define USBD_MAX_POWER                 0x32U /* 100 mA, in 2 mA units */
#define USBD_CLASS_USER_STRING_DESC    0U
#define USBD_CLASS_BOS_ENABLED         0U

#define DEVICE_FS                      0

#define USBD_malloc         (void *)USBD_static_malloc
#define USBD_free           USBD_static_free
#define USBD_memset         memset
#define USBD_memcpy         memcpy
#define USBD_Delay          HAL_Delay

#define USBD_UsrLog(...)    do {} while (0)
#define USBD_ErrLog(...)    do {} while (0)
#define USBD_DbgLog(...)    do {} while (0)

void *USBD_static_malloc(uint32_t size);
void USBD_static_free(void *p);

/* USB event counters: read by the USB? command over USART1 and over SWD */
typedef struct {
  uint32_t reset_count;
  uint32_t setup_count;
  uint32_t suspend_count;
  uint32_t resume_count;
  uint32_t last_setup0;
  uint32_t last_setup1;
} usb_diag_t;

extern volatile usb_diag_t usb_diag;

/* 1 = USB clocked from HSI48 (crystal did not start), see main.c */
extern int usb_clock_from_hsi48;

#endif /* USBD_CONF_H */
