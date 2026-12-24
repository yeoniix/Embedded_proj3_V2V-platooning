/* radio_stm32.c — 차량 무선 계층 (구현 가이드 6절 기반). 12/11: MSG_CAR_CMD 처리 추가 */
#include <string.h>
#include "car_app.h"
#include "radio.h"
#include "car_stopline.h"
#include "stream_buffer.h"
#include "semphr.h"

extern UART_HandleTypeDef huart1;
static StreamBufferHandle_t xRxStream;   /* ISR → RadioRx */
static SemaphoreHandle_t xTxMutex;       /* Safety(6)와 RadioTx(3)가 같은 UART를 씀 → 우선순위 상속 */
static TaskHandle_t hRadioRx, hRadioTx;
static uint8_t txSeq;
volatile uint32_t g_rx_ok, g_rx_dup, g_beacon_lost;

/* ---------- USART1 인터럽트 ---------- */
void radio_usart1_irq(void) {
    static uint8_t st = 0;               /* 0: SOF 대기, 1: 다음 바이트가 TYPE */
    BaseType_t woken = pdFALSE;
    uint32_t sr = USART1->SR;
    if (sr & USART_SR_RXNE) {
        uint8_t b = (uint8_t)USART1->DR;
        xStreamBufferSendFromISR(xRxStream, &b, 1, &woken);
        if (st == 0) {
            if (b == SOF) st = 1;
        } else {
            if (b == MSG_EBRAKE && g_v2v_on) {   /* 빠른 경로: TYPE만 보고 Safety를 바로 깨움 */
                DBG0_HI();
                xTaskNotifyFromISR(hSafety, N_EBRAKE, eSetBits, &woken);
                DBG0_LO();
            }
            st = (b == SOF) ? 1 : 0;
        }
    } else if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE)) {
        (void)USART1->DR;                /* SR 다음 DR을 읽으면 오류 플래그가 지워진다 */
    }
    portYIELD_FROM_ISR(woken);
}

/* ---------- 수신 처리 ---------- */
static void handle(const Frame *f) {
    static uint8_t lastBeacon, haveBeacon;
    switch (f->type) {
    case MSG_BEACON: {
        if (f->src != SRC_ZYBO || f->len != sizeof(BeaconP)) return;
        uint8_t gap = (uint8_t)(f->seq - lastBeacon - 1);
        if (haveBeacon && gap < 50) g_beacon_lost += gap;
        lastBeacon = f->seq; haveBeacon = 1;
        BeaconP b; memcpy(&b, f->p, sizeof b);
        car_on_beacon(&b);
        if (IS_LEADER) xTaskNotifyGive(hRadioTx);   /* 비콘 직후 LEADER */
        break;
    }
    case MSG_LEADER: {
        if (IS_LEADER || f->src != SRC_CAR1 || f->len != sizeof(LeaderP)) return;
        LeaderP l; memcpy(&l, f->p, sizeof l);
        car_on_leader(&l);
        break;
    }
    case MSG_EBRAKE:
        log_event(LOG_EBRAKE_RX, f->src);           /* 정지는 이미 ISR이 처리 */
        break;
    case MSG_CAR_CMD: {                             /* 12/11 정지선 STOP/RESUME (Zybo만 보냄) */
        if (f->src != SRC_ZYBO || f->len != sizeof(CarCmdP)) return;
        CarCmdP c; memcpy(&c, f->p, sizeof c);
        car_on_cmd(&c);                             /* 다른 차 ID면 안에서 무시 */
        break;
    }
    }
}

static void vRadioRxTask(void *pv) {     /* 우선순위 5 */
    Parser ps; Frame f;
    uint8_t chunk[16];
    uint8_t lType = 0, lSrc = 0xFF, lSeq = 0;
    proto_parser_init(&ps);
    for (;;) {
        size_t n = xStreamBufferReceive(xRxStream, chunk, sizeof chunk, portMAX_DELAY);
        for (size_t i = 0; i < n; i++) {
            if (!proto_feed(&ps, chunk[i], &f)) continue;
            if (f.type == lType && f.src == lSrc && f.seq == lSeq) { g_rx_dup++; continue; }
            lType = f.type; lSrc = f.src; lSeq = f.seq;
            g_rx_ok++;
            handle(&f);
        }
    }
}

/* ---------- 송신 ---------- */
void radio_send(uint8_t type, const void *p, uint8_t len) {
    uint8_t buf[PROTO_MAX_FRAME];
    xSemaphoreTake(xTxMutex, portMAX_DELAY);
    int n = proto_build(buf, type, MY_ID, txSeq++, p, len);
    HAL_UART_Transmit(&huart1, buf, n, 5);
    xSemaphoreGive(xTxMutex);
}
void radio_send_ebrake(uint8_t reason) {
    uint8_t buf[PROTO_MAX_FRAME];
    xSemaphoreTake(xTxMutex, portMAX_DELAY);
    int n = proto_build(buf, MSG_EBRAKE, MY_ID, txSeq++, &reason, 1);
    DBG0_HI();
    for (int i = 0; i < 3; i++) {        /* 같은 seq로 3회: 받는 쪽이 중복을 버린다 */
        HAL_UART_Transmit(&huart1, buf, n, 5);
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    DBG0_LO();
    xSemaphoreGive(xTxMutex);
}
static void vRadioTxTask(void *pv) {     /* 우선순위 3, 리더만 */
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        LeaderP lp = { g_pwm_pct, g_mode };
        radio_send(MSG_LEADER, &lp, sizeof lp);
    }
}

void radio_init(void) {
    xRxStream = xStreamBufferCreate(128, 1);
    xTxMutex = xSemaphoreCreateMutex();
    xTaskCreate(vRadioRxTask, "rRx", 256, NULL, 5, &hRadioRx);
    if (IS_LEADER) xTaskCreate(vRadioTxTask, "rTx", 192, NULL, 3, &hRadioTx);
    __HAL_UART_ENABLE_IT(&huart1, UART_IT_RXNE);   /* 스트림 버퍼를 만든 뒤에 켠다 */
}
