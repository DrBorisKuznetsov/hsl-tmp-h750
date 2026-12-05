/*
 * HardFault/MemManage/BusFault/UsageFault capture.
 * Cause registers and the instruction address are saved in non-cleared RAM (.noinit),
 * then a software reset follows. After restart the information is printed
 * in the USART1 startup line and by the FAULT? command.
 */
#include "main.h"
#include "fault.h"

#define FAULT_MAGIC  0xFA17C0DEUL

#if defined(__ARMCC_VERSION)
#define NOINIT_ATTR  __attribute__((section(".bss.noinit")))
#else
#define NOINIT_ATTR  __attribute__((section(".noinit")))
#endif

NOINIT_ATTR static volatile fault_record_t fault_rec;
static fault_record_t last_fault;
static int last_fault_valid;

void fault_check_at_boot(void)
{
  if (fault_rec.magic == FAULT_MAGIC) {
    last_fault = fault_rec;
    last_fault_valid = 1;
  }
  fault_rec.magic = 0;
}

const fault_record_t *fault_last(void)
{
  return last_fault_valid ? &last_fault : NULL;
}

/* Called from the handler below; sp points to the stacked context */
__attribute__((used)) void fault_handler_c(uint32_t *sp, uint32_t exc)
{
  fault_rec.exc   = exc;
  fault_rec.cfsr  = SCB->CFSR;
  fault_rec.hfsr  = SCB->HFSR;
  fault_rec.mmfar = SCB->MMFAR;
  fault_rec.bfar  = SCB->BFAR;
  fault_rec.pc    = sp[6];
  fault_rec.lr    = sp[5];
  fault_rec.magic = FAULT_MAGIC;
  __DSB();
  NVIC_SystemReset();
}

/* Common entry: choose MSP or PSP, exception number from IPSR */
__attribute__((naked, used)) void fault_entry(void)
{
  __asm volatile(
    "tst   lr, #4          \n"
    "ite   eq              \n"
    "mrseq r0, msp         \n"
    "mrsne r0, psp         \n"
    "mrs   r1, ipsr        \n"
    "b     fault_handler_c \n");
}

void HardFault_Handler(void)  __attribute__((naked));
void MemManage_Handler(void)  __attribute__((naked));
void BusFault_Handler(void)   __attribute__((naked));
void UsageFault_Handler(void) __attribute__((naked));

void HardFault_Handler(void)  { __asm volatile("b fault_entry"); }
void MemManage_Handler(void)  { __asm volatile("b fault_entry"); }
void BusFault_Handler(void)   { __asm volatile("b fault_entry"); }
void UsageFault_Handler(void) { __asm volatile("b fault_entry"); }
