/*
 * USART1: circular DMA reception, interrupt-driven transmission (see uart1.h).
 *
 * Reception: DMA1 Stream0, DMAMUX request USART1_RX (41), circular mode, buffer of
 * UART_RX_DMA_SIZE bytes in AXI SRAM (DTCM is not reachable by DMA1). The main loop reads
 * the buffer up to the DMA write pointer (NDTR). Full turns are counted in the TC interrupt,
 * so a reader lagging by more than the buffer is detected and counted in rx_lost.
 *
 * Framing and noise errors (FE, NE) raise the USART interrupt (EIE): the index of the bad byte
 * is stored, the byte is flagged when read, and the line containing it is dropped.
 * The D-cache is not enabled, so no cache maintenance for DMA is needed.
 */
#include "main.h"
#include "uart1.h"
#include "ringbuf.h"

#define UART_RX_DMA_SIZE  1024U     /* power of two */
#define UART_TX_SIZE      2048U
#define UART_ERRMARKS     8U

__attribute__((section(".dma_buffer"), aligned(32)))
static volatile uint8_t rx_dma[UART_RX_DMA_SIZE];

static uint8_t   tx_storage[UART_TX_SIZE];
static ringbuf_t tx_rb;

static volatile uint32_t dma_wraps;        /* full turns of the DMA ring */
static uint32_t rd_abs;                    /* total bytes read */

static volatile uint16_t errmark[UART_ERRMARKS];
static volatile uint32_t errmark_head;     /* written by the interrupt */
static uint32_t errmark_tail;

static volatile uart1_stats_t st;

const volatile uart1_stats_t *uart1_stats(void)
{
  return &st;
}

void uart1_init(void)
{
  GPIO_InitTypeDef g = {0};

  rb_init(&tx_rb, tx_storage, UART_TX_SIZE);

  __HAL_RCC_USART16_CONFIG(RCC_USART16CLKSOURCE_D2PCLK2);
  __HAL_RCC_USART1_CLK_ENABLE();
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* PA9 TX, PA10 RX; RX with pull-up so a floating input produces no garbage */
  g.Pin = GPIO_PIN_9;
  g.Mode = GPIO_MODE_AF_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_LOW;
  g.Alternate = GPIO_AF7_USART1;
  HAL_GPIO_Init(GPIOA, &g);
  g.Pin = GPIO_PIN_10;
  g.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOA, &g);

  USART1->CR1 = 0U;
  USART1->CR2 = 0U;
  USART1->CR3 = 0U;
  USART1->PRESC = 0U;
  uint32_t pclk2 = HAL_RCC_GetPCLK2Freq();
  USART1->BRR = (pclk2 + 57600U) / 115200U;

  /* DMA1 Stream0 <- USART1_RX, circular, peripheral -> memory, bytes */
  DMA_Stream_TypeDef *s = DMA1_Stream0;
  s->CR = 0U;
  while (s->CR & DMA_SxCR_EN) {}
  DMA1->LIFCR = DMA_LIFCR_CTCIF0 | DMA_LIFCR_CHTIF0 | DMA_LIFCR_CTEIF0 |
                DMA_LIFCR_CDMEIF0 | DMA_LIFCR_CFEIF0;
  DMAMUX1_Channel0->CCR = DMA_REQUEST_USART1_RX;
  s->PAR = (uint32_t)&USART1->RDR;
  s->M0AR = (uint32_t)rx_dma;
  s->NDTR = UART_RX_DMA_SIZE;
  s->FCR = 0U;                                   /* direct mode */
  s->CR = DMA_SxCR_MINC | DMA_SxCR_CIRC | DMA_SxCR_TCIE | DMA_SxCR_PL_1;
  s->CR |= DMA_SxCR_EN;

  USART1->ICR = 0xFFFFFFFFU;
  USART1->CR3 = USART_CR3_DMAR | USART_CR3_EIE;
  USART1->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_PEIE | USART_CR1_UE;

  HAL_NVIC_SetPriority(DMA1_Stream0_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream0_IRQn);
  HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(USART1_IRQn);
}

void DMA1_Stream0_IRQHandler(void)
{
  if (DMA1->LISR & DMA_LISR_TCIF0) {
    DMA1->LIFCR = DMA_LIFCR_CTCIF0;
    dma_wraps++;
  }
  if (DMA1->LISR & (DMA_LISR_TEIF0 | DMA_LISR_DMEIF0 | DMA_LISR_FEIF0)) {
    DMA1->LIFCR = DMA_LIFCR_CTEIF0 | DMA_LIFCR_CDMEIF0 | DMA_LIFCR_CFEIF0;
  }
}

void USART1_IRQHandler(void)
{
  uint32_t isr = USART1->ISR;
  uint32_t err = isr & (USART_ISR_FE | USART_ISR_NE | USART_ISR_PE | USART_ISR_ORE);
  if (err) {
    USART1->ICR = USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF | USART_ICR_ORECF;
    if (isr & USART_ISR_ORE) st.ore++;
    if (isr & USART_ISR_FE)  st.fe++;
    if (isr & USART_ISR_NE)  st.ne++;
    if (isr & USART_ISR_PE)  st.pe++;
    if (isr & (USART_ISR_FE | USART_ISR_NE | USART_ISR_PE)) {
      /* the bad byte has already been moved by DMA: it is the last one written */
      uint32_t pos = UART_RX_DMA_SIZE - DMA1_Stream0->NDTR;
      uint32_t h = errmark_head;
      errmark[h % UART_ERRMARKS] = (uint16_t)((pos - 1U) & (UART_RX_DMA_SIZE - 1U));
      errmark_head = h + 1U;
    }
  }

  if ((USART1->CR1 & USART_CR1_TXEIE_TXFNFIE) && (isr & USART_ISR_TXE_TXFNF)) {
    int c = rb_get(&tx_rb);
    if (c >= 0) {
      USART1->TDR = (uint8_t)c;
    } else {
      USART1->CR1 &= ~USART_CR1_TXEIE_TXFNFIE;
    }
  }
}

/* Bytes written by DMA since start */
static uint32_t dma_written(void)
{
  uint32_t w1, w2, ndtr;
  do {
    w1 = dma_wraps;
    ndtr = DMA1_Stream0->NDTR;
    w2 = dma_wraps;
  } while (w1 != w2);
  uint32_t abs = w1 * UART_RX_DMA_SIZE + (UART_RX_DMA_SIZE - ndtr);
  /* NDTR has reloaded but the TC interrupt has not been handled yet */
  if (abs + UART_RX_DMA_SIZE / 2U < rd_abs) {
    abs += UART_RX_DMA_SIZE;
  }
  return abs;
}

int uart1_getc(int *err)
{
  uint32_t wr = dma_written();
  if (wr == rd_abs || wr < rd_abs) {
    return -1;
  }
  if (wr - rd_abs > UART_RX_DMA_SIZE) {
    /* the reader fell behind by more than a turn: old data overwritten */
    st.rx_lost += (wr - rd_abs) - UART_RX_DMA_SIZE;
    rd_abs = wr - UART_RX_DMA_SIZE;
    errmark_tail = errmark_head;
    *err = 1;
  } else {
    *err = 0;
  }
  uint32_t idx = rd_abs & (UART_RX_DMA_SIZE - 1U);
  uint8_t c = rx_dma[idx];
  rd_abs++;
  st.rx_bytes++;

  while (errmark_tail != errmark_head) {
    if (errmark_head - errmark_tail > UART_ERRMARKS) {
      errmark_tail = errmark_head - UART_ERRMARKS;
    }
    uint32_t d = ((uint32_t)errmark[errmark_tail % UART_ERRMARKS] - idx) & (UART_RX_DMA_SIZE - 1U);
    if (d == 0U) {
      *err = 1;               /* error on this byte */
      errmark_tail++;
    } else if (d > UART_RX_DMA_SIZE / 2U) {
      errmark_tail++;         /* mark behind the reader (stale) */
    } else {
      break;                  /* mark ahead: not reached yet */
    }
  }
  return c;
}

uint32_t uart1_write(const uint8_t *buf, uint32_t len)
{
  uint32_t n = rb_write(&tx_rb, buf, len);
  if (n < len) {
    st.tx_drop += len - n;
  }
  if (n) {
    __disable_irq();
    USART1->CR1 |= USART_CR1_TXEIE_TXFNFIE;
    __enable_irq();
  }
  return n;
}

uint32_t uart1_tx_free(void)
{
  return rb_free(&tx_rb);
}

int uart1_tx_idle(void)
{
  return rb_count(&tx_rb) == 0U && (USART1->ISR & USART_ISR_TC) != 0U;
}
