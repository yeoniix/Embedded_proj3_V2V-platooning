/* uno_link.c - Zybo <-> Uno wired link (12/11: also forwards MSG_STOPLINE to bridge.c) (AXI UART Lite "uart_uno", 38400, Pmod JD1/JD2)
   Based on the guide's C-team uno_link.c, with two changes for testing today:
   1) RX uses a 1 ms polling task instead of the UART Lite interrupt
      (the guide allows this; same behaviour, no GIC setup needed).
   2) Works before supervisor.c exists: calls into the supervisor are skipped while
      xSysEvents / hSupervisor are still NULL, and changes are printed on the console. */
#include <string.h>
#include "xparameters.h"
#include "xuartlite_l.h"
#include "xil_printf.h"
#include "zybo_common.h"   /* must come first: it includes FreeRTOS.h */
#include "event_groups.h"

#ifndef XPAR_UART_UNO_BASEADDR
#error "XPAR_UART_UNO_BASEADDR not found: check the UART Lite name in xparameters.h"
#endif
#define UNO_BASE   XPAR_UART_UNO_BASEADDR
#define EVB_UNO_OK (1u << 0)

extern EventGroupHandle_t xSysEvents;          /* supervisor.c (C); weak NULL in stubs.c */
static QueueHandle_t xUnoTxQ;                  /* Supervisor / HB timer -> UnoTx */
static TimerHandle_t xHbTmr, xSigWd;
static uint8_t unoSeq;
static volatile uint32_t rxFrames;

static void uno_write(const uint8_t *b, int n) {
    for (int i = 0; i < n; i++) {
        while (XUartLite_ReadReg(UNO_BASE, XUL_STATUS_REG_OFFSET) & XUL_SR_TX_FIFO_FULL) {}
        XUartLite_WriteReg(UNO_BASE, XUL_TX_FIFO_OFFSET, b[i]);
    }
}

void uno_send_cmd(uint8_t type, uint8_t arg) {   /* MSG_ZONE_CMD(arg) or MSG_ALL_RED */
    TxItem it = { type, (uint8_t)(type == MSG_ZONE_CMD ? 1 : 0), 1, { arg } };
    xQueueSend(xUnoTxQ, &it, pdMS_TO_TICKS(10));
}

static void hbCb(TimerHandle_t t) {               /* 200 ms heartbeat to Uno */
    (void)t;
    TxItem it = { MSG_HB, 0, 1, { 0 } };
    xQueueSend(xUnoTxQ, &it, 0);                  /* timer callbacks must never block */
}

static void sigWdCb(TimerHandle_t t) {            /* no SIGNAL for 600 ms -> Uno lost */
    (void)t;
    xSemaphoreTake(xStateMutex, portMAX_DELAY);
    g_state.uno_alive = 0;
    xSemaphoreGive(xStateMutex);
    if (xSysEvents) xEventGroupClearBits(xSysEvents, EVB_UNO_OK);
    if (hSupervisor) xTaskNotify(hSupervisor, EV_UNO_LOST, eSetBits);
    xil_printf("[uno] LOST (no SIGNAL for 600 ms)\r\n");
}

static void vUnoTxTask(void *pv) {                /* priority 3 */
    (void)pv;
    TxItem it;
    uint8_t buf[PROTO_MAX_FRAME];
    for (;;) {
        xQueueReceive(xUnoTxQ, &it, portMAX_DELAY);
        int n = proto_build(buf, it.type, SRC_ZYBO, unoSeq++, it.p, it.len);
        uno_write(buf, n);
    }
}

static void vUnoRxTask(void *pv) {                /* priority 5, polls the RX FIFO every 1 ms */
    (void)pv;
    static const char *SIGNAME[] = { "GREEN", "YELLOW", "RED", "BLINK" };
    Parser ps; Frame f;
    uint8_t lastSig = 0xFF, lastCars = 0xFF, wasAlive = 0;
    proto_parser_init(&ps);
    for (;;) {
        while (XUartLite_ReadReg(UNO_BASE, XUL_STATUS_REG_OFFSET) & XUL_SR_RX_FIFO_VALID_DATA) {
            uint8_t b = (uint8_t)XUartLite_ReadReg(UNO_BASE, XUL_RX_FIFO_OFFSET);
            if (!proto_feed(&ps, b, &f)) continue;
            if (f.src != SRC_UNO) continue;
            if (f.type == MSG_STOPLINE && f.len == sizeof(StopLineP)) {   /* 12/11 stop line */
                StopLineP sl; memcpy(&sl, f.p, sizeof sl);
                bridge_on_uno_status(&sl);
                continue;
            }
            if (f.type != MSG_SIGNAL || f.len != 2) continue;
            rxFrames++;
            xTimerReset(xSigWd, 0);
            if (xSysEvents) xEventGroupSetBits(xSysEvents, EVB_UNO_OK);
            uint8_t sig = f.p[0], cars = f.p[1];
            xSemaphoreTake(xStateMutex, portMAX_DELAY);
            wasAlive = g_state.uno_alive;
            g_state.signal = sig; g_state.cars_on_bridge = cars; g_state.uno_alive = 1;
            xSemaphoreGive(xStateMutex);
            if (!wasAlive) xil_printf("[uno] connected\r\n");
            if (sig != lastSig || cars != lastCars) {
                xil_printf("[uno] SIGNAL %s  cars=%d  (frames=%d)\r\n",
                           sig < 4 ? SIGNAME[sig] : "?", cars, (int)rxFrames);
                lastSig = sig; lastCars = cars;
            }
            if (sig != g_bc_signal) {             /* signal changed: tell everyone now */
                g_bc_signal = sig;
                radio_beacon_now();
                if (hSupervisor) xTaskNotify(hSupervisor, EV_SIGNAL, eSetBits);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1));   /* 38400 bps = ~4 bytes/ms, FIFO holds 16 */
    }
}

void uno_link_init(void) {
    xUnoTxQ = xQueueCreate(8, sizeof(TxItem));
    xHbTmr  = xTimerCreate("hb",    pdMS_TO_TICKS(200), pdTRUE,  NULL, hbCb);
    xSigWd  = xTimerCreate("sigWd", pdMS_TO_TICKS(600), pdFALSE, NULL, sigWdCb);
    XUartLite_WriteReg(UNO_BASE, XUL_CONTROL_REG_OFFSET, XUL_CR_FIFO_RX_RESET | XUL_CR_FIFO_TX_RESET);
    xTaskCreate(vUnoRxTask, "unoRx", 512, NULL, 5, NULL);
    xTaskCreate(vUnoTxTask, "unoTx", 512, NULL, 3, NULL);
    xTimerStart(xHbTmr, 0);
    xTimerStart(xSigWd, 0);
    xil_printf("[uno] link up on uart_uno (38400), sending HB every 200 ms\r\n");
}
