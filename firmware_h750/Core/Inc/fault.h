#ifndef FAULT_H
#define FAULT_H

#include <stdint.h>

typedef struct {
  uint32_t magic;
  uint32_t exc;    /* номер исключения: 3 HardFault, 4 MemManage, 5 BusFault, 6 UsageFault */
  uint32_t cfsr;
  uint32_t hfsr;
  uint32_t mmfar;
  uint32_t bfar;
  uint32_t pc;     /* адрес команды, вызвавшей сбой */
  uint32_t lr;
} fault_record_t;

/* Вызвать в начале main: забирает запись о сбое перед предыдущим сбросом */
void fault_check_at_boot(void);

/* Запись о сбое перед последним сбросом или NULL */
const fault_record_t *fault_last(void);

#endif /* FAULT_H */
