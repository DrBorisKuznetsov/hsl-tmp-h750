#include "main.h"

extern PCD_HandleTypeDef hpcd_USB_OTG_FS;

/* HardFault, MemManage, BusFault, UsageFault are in fault.c */

void NMI_Handler(void)        { while (1) {} }
void SVC_Handler(void)        {}
void DebugMon_Handler(void)   {}
void PendSV_Handler(void)     {}

void SysTick_Handler(void)
{
  HAL_IncTick();
}

void OTG_FS_IRQHandler(void)
{
  HAL_PCD_IRQHandler(&hpcd_USB_OTG_FS);
}
