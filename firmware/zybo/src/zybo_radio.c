/* zybo_radio.c - control tower radio layer (AXI UART Lite "uart_radio" <-> ESP32, 115200, Pmod JE1/JE2)
   Based on the guide's C-team zybo_radio.c. Change: RX uses a 1 ms polling task instead of the
   UART Lite interrupt (same as uno_link.c, no GIC setup). 12/11: MSG_CAR_CMD goes out through
   radio_request() like every other frame (bridge.c builds it). */
#include <string.h>
#include "xparameters.h"
#include "xuartlite_l.h"
#include "xil_printf.h"
#include "zybo_common.h"

#ifndef XPAR_UART_RADIO_BASEADDR
#error "XPAR_UART_RADIO_BASEADDR not found: check the UART Lite name in xparameters.h"
#endif
#define RADIO_BASE XPAR_UART_RADIO_BASEADDR

static QueueHandle_t xRadioTxQ;              /* TxItem, length 8 */
static TimerHandle_t xBeaconTmr;
static uint8_t seqBeacon, seqOther;          /* beacon seq counted separately so cars measure loss exactly */
static uint16_t cycle;
volatile uint32_t g_zrx_ok, g_zrx_dup;

static void radio_write(const uint8_t *b, int n) {
    for (int i = 0; i < n; i++) {
        while (XUartLite_ReadReg(RADIO_BASE, XUL_STATUS_REG_OFFSET) & XUL_SR_TX_FIFO_FULL) {}
        XUartLite_WriteReg(RADIO_BASE, XUL_TX_FIFO_OFFSET, b[i]);
    }
}

static TxItem make_beacon(void) {
    TxItem it = { MSG_BEACON, sizeof(BeaconP), 1, { 0 } };
    BeaconP b = { cycle++, g_bc_flags, g_bc_signal };
    memcpy(it.p, &b, sizeof b);
    return it;
}
void radio_request(const TxItem *it, int urgent) {
    if (urgent) xQueueSendToFront(xRadioTxQ, it, pdMS_TO_TICKS(5));
    else        xQueueSend(xRadioTxQ, it, pdMS_TO_TICKS(5));
}
void radio_beacon_now(void) {                /* panel / signal changed: do not wait 100 ms */
    TxItem it = make_beacon();
    dbg_set(1, 1);
    radio_request(&it, 1);
    dbg_set(1, 0);
}
static void beaconCb(TimerHandle_t t) {       /* 100 ms auto-reload; callbacks must not block */
    (void)t;
    TxItem it = make_beacon();
    xQueueSend(xRadioTxQ, &it, 0);
}

static void vRadioTxTask(void *pv) {          /* priority 3 */
    (void)pv;
    TxItem it;
    uint8_t buf[PROTO_MAX_FRAME];
    for (;;) {
        xQueueReceive(xRadioTxQ, &it, portMAX_DELAY);
        uint8_t seq = (it.type == MSG_BEACON) ? seqBeacon++ : seqOther++;
        int n = proto_build(buf, it.type, SRC_ZYBO, seq, it.p, it.len);
        int rep = it.repeat ? it.repeat : 1;
        if (it.type == MSG_EBRAKE) dbg_set(0, 1);
        for (int r = 0; r < rep; r++) {       /* same seq -> receivers drop the copies */
            radio_write(buf, n);
            if (r + 1 < rep) vTaskDelay(pdMS_TO_TICKS(2));
        }
        if (it.type == MSG_EBRAKE) dbg_set(0, 0);
    }
}

static void vRadioRxTask(void *pv) {          /* priority 5, polls the RX FIFO every 1 ms */
    (void)pv;
    Parser ps; Frame f;
    uint8_t lType = 0, lSrc = 0xFF, lSeq = 0;
    proto_parser_init(&ps);
    for (;;) {
        while (XUartLite_ReadReg(RADIO_BASE, XUL_STATUS_REG_OFFSET) & XUL_SR_RX_FIFO_VALID_DATA) {
            uint8_t b = (uint8_t)XUartLite_ReadReg(RADIO_BASE, XUL_RX_FIFO_OFFSET);
            if (!proto_feed(&ps, b, &f)) continue;
            if (f.type == lType && f.src == lSrc && f.seq == lSeq) { g_zrx_dup++; continue; }
            lType = f.type; lSrc = f.src; lSeq = f.seq;
            g_zrx_ok++;
            if (f.type == MSG_LEADER && f.src == SRC_CAR1 && f.len == sizeof(LeaderP)) {
                LeaderP l; memcpy(&l, f.p, sizeof l);
                supervisor_on_leader(&l);
            } else if (f.type == MSG_EBRAKE) {
                supervisor_on_ebrake(f.src);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1));          /* 115200 bps = ~11.5 bytes/ms, FIFO holds 16 */
    }
}

void radio_init(void) {
    xRadioTxQ  = xQueueCreate(8, sizeof(TxItem));
    xBeaconTmr = xTimerCreate("beacon", pdMS_TO_TICKS(100), pdTRUE, NULL, beaconCb);
    XUartLite_WriteReg(RADIO_BASE, XUL_CONTROL_REG_OFFSET, XUL_CR_FIFO_RX_RESET | XUL_CR_FIFO_TX_RESET);
    xTaskCreate(vRadioRxTask, "zrRx", 512, NULL, 5, NULL);
    xTaskCreate(vRadioTxTask, "zrTx", 512, NULL, 3, NULL);
    xTimerStart(xBeaconTmr, 0);
    xil_printf("[radio] up on uart_radio (115200), beacon every 100 ms\r\n");
}
