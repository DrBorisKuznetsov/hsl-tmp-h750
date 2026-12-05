#ifndef FAULT_H
#define FAULT_H

#include <stdint.h>

typedef struct {
  uint32_t magic;
  uint32_t exc;    /* exception number: 3 HardFault, 4 MemManage, 5 BusFault, 6 UsageFault */
  uint32_t cfsr;
  uint32_t hfsr;
  uint32_t mmfar;
  uint32_t bfar;
  uint32_t pc;     /* address of the faulting instruction */
  uint32_t lr;
} fault_record_t;

/* Call at the start of main: takes the fault record from before the previous reset */
void fault_check_at_boot(void);

/* Fault record from before the last reset, or NULL */
const fault_record_t *fault_last(void);

#endif /* FAULT_H */
