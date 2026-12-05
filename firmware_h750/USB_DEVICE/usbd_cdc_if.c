/*
 * Application interface to the CDC class.
 *
 * Reception: packets go into a ring buffer. The next packet is enabled (ReceivePacket)
 * only when the buffer has room for a whole packet; otherwise the host gets NAK and waits, no data
 * is lost. Reception is resumed by cdc_poll() from the main loop.
 *
 * Transmission: cdc_write() only puts data into the transmit buffer and never waits; sending
 * in chunks of up to 62 bytes (shorter than a packet, no ZLP) is done by cdc_poll(). While the host
 * terminal is closed (DTR = 0, SET_CONTROL_LINE_STATE request), output does not accumulate: new data
 * is dropped, and when the port closes the transmit buffer and unread input are cleared.
 */
#include "usbd_cdc_if.h"
#include "main.h"
#include "ringbuf.h"

extern USBD_HandleTypeDef hUsbDeviceFS;

#define RX_RING_SIZE  1024U   /* power of two */
#define TX_RING_SIZE  4096U
#define CDC_CHUNK     62U     /* shorter than the 64-byte packet: no ZLP */

static uint8_t rx_pkt[CDC_DATA_FS_OUT_PACKET_SIZE];
static uint8_t tx_pkt[CDC_DATA_FS_IN_PACKET_SIZE];

static uint8_t   rx_storage[RX_RING_SIZE];
static uint8_t   tx_storage[TX_RING_SIZE];
static ringbuf_t rx_rb, tx_rb;

static volatile uint8_t dtr;
static volatile uint8_t rx_paused;      /* reception stopped: no room for a packet */
static volatile uint8_t flush_req;      /* port closed: clear buffers in cdc_poll */
static volatile cdc_stats_t st;

static USBD_CDC_LineCodingTypeDef line_coding = { 115200, 0x00, 0x00, 0x08 };

static int8_t CDC_Init_FS(void);
static int8_t CDC_DeInit_FS(void);
static int8_t CDC_Control_FS(uint8_t cmd, uint8_t *pbuf, uint16_t length);
static int8_t CDC_Receive_FS(uint8_t *pbuf, uint32_t *Len);
static int8_t CDC_TransmitCplt_FS(uint8_t *pbuf, uint32_t *Len, uint8_t epnum);

USBD_CDC_ItfTypeDef USBD_Interface_fops_FS = {
  CDC_Init_FS, CDC_DeInit_FS, CDC_Control_FS, CDC_Receive_FS, CDC_TransmitCplt_FS
};

const volatile cdc_stats_t *cdc_stats(void)
{
  return &st;
}

static int8_t CDC_Init_FS(void)
{
  static int rings_ready;
  if (!rings_ready) {
    rb_init(&rx_rb, rx_storage, RX_RING_SIZE);
    rb_init(&tx_rb, tx_storage, TX_RING_SIZE);
    rings_ready = 1;
  }
  rx_paused = 0;
  USBD_CDC_SetTxBuffer(&hUsbDeviceFS, tx_pkt, 0);
  USBD_CDC_SetRxBuffer(&hUsbDeviceFS, rx_pkt);
  return (int8_t)USBD_OK;
}

static int8_t CDC_DeInit_FS(void)
{
  if (dtr) {
    flush_req = 1;
  }
  dtr = 0;
  return (int8_t)USBD_OK;
}

static int8_t CDC_Control_FS(uint8_t cmd, uint8_t *pbuf, uint16_t length)
{
  (void)length;
  switch (cmd) {
    case CDC_SET_LINE_CODING:
      line_coding.bitrate    = (uint32_t)pbuf[0] | ((uint32_t)pbuf[1] << 8) |
                               ((uint32_t)pbuf[2] << 16) | ((uint32_t)pbuf[3] << 24);
      line_coding.format     = pbuf[4];
      line_coding.paritytype = pbuf[5];
      line_coding.datatype   = pbuf[6];
      break;

    case CDC_GET_LINE_CODING:
      pbuf[0] = (uint8_t)(line_coding.bitrate);
      pbuf[1] = (uint8_t)(line_coding.bitrate >> 8);
      pbuf[2] = (uint8_t)(line_coding.bitrate >> 16);
      pbuf[3] = (uint8_t)(line_coding.bitrate >> 24);
      pbuf[4] = line_coding.format;
      pbuf[5] = line_coding.paritytype;
      pbuf[6] = line_coding.datatype;
      break;

    case CDC_SET_CONTROL_LINE_STATE: {
      /* request wValue: bit 0 = DTR. The class passes the request itself in pbuf. */
      USBD_SetupReqTypedef *req = (USBD_SetupReqTypedef *)pbuf;
      uint8_t new_dtr = (uint8_t)(req->wValue & 0x0001U);
      if (new_dtr && !dtr) {
        st.opens++;
      } else if (!new_dtr && dtr) {
        st.closes++;
        flush_req = 1;
      }
      dtr = new_dtr;
      break;
    }

    default:
      break;
  }
  return (int8_t)USBD_OK;
}

static int8_t CDC_Receive_FS(uint8_t *pbuf, uint32_t *Len)
{
  uint32_t n = rb_write(&rx_rb, pbuf, *Len);
  st.rx_bytes += n;
  if (n < *Len) {
    st.rx_ovf += *Len - n;    /* should never happen: a packet is enabled only when there is room */
  }
  if (rb_free(&rx_rb) >= CDC_DATA_FS_OUT_PACKET_SIZE) {
    USBD_CDC_SetRxBuffer(&hUsbDeviceFS, rx_pkt);
    USBD_CDC_ReceivePacket(&hUsbDeviceFS);
  } else {
    rx_paused = 1;
    st.rx_pauses++;
  }
  return (int8_t)USBD_OK;
}

static int8_t CDC_TransmitCplt_FS(uint8_t *pbuf, uint32_t *Len, uint8_t epnum)
{
  (void)pbuf; (void)Len; (void)epnum;
  return (int8_t)USBD_OK;
}

int cdc_getc(void)
{
  return rb_get(&rx_rb);
}

uint32_t cdc_write(const uint8_t *buf, uint32_t len)
{
  if (!dtr || hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED) {
    st.tx_closed_drop += len;
    return 0;
  }
  uint32_t n = rb_write(&tx_rb, buf, len);
  if (n < len) {
    st.tx_drop += len - n;
  }
  return n;
}

void cdc_poll(void)
{
  if (flush_req) {
    flush_req = 0;
    rb_drop_all(&tx_rb);
    rb_drop_all(&rx_rb);
    st.flushes++;
  }

  if (rx_paused && rb_free(&rx_rb) >= CDC_DATA_FS_OUT_PACKET_SIZE &&
      hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) {
    rx_paused = 0;
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    USBD_CDC_SetRxBuffer(&hUsbDeviceFS, rx_pkt);
    USBD_CDC_ReceivePacket(&hUsbDeviceFS);
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
  }

  if (hUsbDeviceFS.dev_state != USBD_STATE_CONFIGURED || rb_count(&tx_rb) == 0U) {
    return;
  }
  USBD_CDC_HandleTypeDef *hcdc = (USBD_CDC_HandleTypeDef *)hUsbDeviceFS.pClassData;
  if (hcdc == NULL || hcdc->TxState != 0U) {
    return;
  }
  uint32_t n = rb_read(&tx_rb, tx_pkt, CDC_CHUNK);
  HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
  USBD_CDC_SetTxBuffer(&hUsbDeviceFS, tx_pkt, n);
  uint8_t rc = USBD_CDC_TransmitPacket(&hUsbDeviceFS);
  HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
  if (rc != USBD_OK) {
    st.tx_drop += n;
  } else {
    st.tx_bytes += n;
  }
}

uint32_t cdc_tx_free(void)
{
  return rb_free(&tx_rb);
}

int cdc_tx_idle(void)
{
  USBD_CDC_HandleTypeDef *hcdc = (USBD_CDC_HandleTypeDef *)hUsbDeviceFS.pClassData;
  return rb_count(&tx_rb) == 0U && (hcdc == NULL || hcdc->TxState == 0U);
}

uint8_t cdc_dtr(void)
{
  return dtr;
}
