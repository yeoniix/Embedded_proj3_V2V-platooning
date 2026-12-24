/* car_app.c — 차량 앱 (B팀). 새 차체: L298N + 서보 조향 + HC-SR04.
   무선은 radio.h(radio_stm32.c)만 부른다.
   12/11: 정지선 STOP/RESUME (car_stopline.c의 g_sl_hold). 홀센서 정지선 로직 제거. */
#include <stdio.h>
#include "car_app.h"
#include "radio.h"
#include "queue.h"
#include "timers.h"
#include "motor.h"
#include "ultrasonic.h"
#include "car_stopline.h"

extern UART_HandleTypeDef huart2;

/* ---- 튜닝 값 (레인에서 조정) ---- */
#define STOP_MM      150  /* 이보다 가까우면 급정지 */
#define V_CRUISE      75  /* 리더 순항 출력 % (L298N 전압강하 감안) */
#define V_SOLO_MAX    60
#define GAP_COOP_MM  200
#define GAP_SOLO_MM  400
#define K_GAP       0.10f
#define ACCEL_STEP     2  /* 10 ms마다 최대 +2 % */
#define MIN_PCT       45  /* 이보다 낮으면 모터가 소리만 나고 안 돎 */
#define KICK_MS      150  /* 정지→출발 때 100 %로 미는 시간 */
#define BUSY_MS      300  /* 블랙박스가 CPU를 잡는 시간 */
#define LEADER_WD_MS 500
#define SENSOR_MS     60  /* HC-SR04는 60 ms 이상 간격 */
#define NEAR_COUNT     2  /* 연속 몇 번 가까워야 급정지 */

TaskHandle_t hSafety, hDrive, hSensor, hPlanner, hBlackbox, hLogger;
static QueueHandle_t xSpeedQ;   /* 길이 1, int8_t: Planner → Drive (덮어쓰기) */
static QueueHandle_t xDistQ;    /* 길이 1, uint16_t: Sensor → Planner (덮어쓰기) */
static QueueHandle_t xLogQ;     /* 길이 16: 모든 태스크 → Logger */
static TimerHandle_t xLeaderWd; /* 추종차: LEADER가 0.5초 끊기면 SOLO */

volatile uint8_t g_v2v_on = 1, g_pwm_pct = 0, g_mode = M_IDLE;
static volatile uint8_t g_run, g_flags, g_signal = SIG_GREEN, g_leader_pct, g_stopped;
static volatile uint16_t g_dist_mm = 2000;

typedef struct { uint32_t tick; uint8_t code; uint32_t arg; } LogItem;

void log_event(uint8_t code, uint32_t arg) {
    LogItem it = { xTaskGetTickCount(), code, arg };
    xQueueSend(xLogQ, &it, 0);   /* 막히지 않음 */
}

/* ---------- Safety (6) ---------- */
static void vSafetyTask(void *pv) {
    uint32_t n;
    for (;;) {
        xTaskNotifyWait(0, 0xFFFFFFFF, &n, portMAX_DELAY);
        if (!(n & (N_EBRAKE | N_OBSTACLE))) continue;
        motor_brake();           /* 큐를 거치지 않고 즉시 */
        DBG1_HI();
        g_stopped = 1;
        g_mode = M_EBRAKE;
        if (IS_LEADER && (n & N_OBSTACLE) && g_v2v_on) radio_send_ebrake(EB_OBSTACLE);
        log_event(LOG_EBRAKE, n);
    }
}

/* ---------- Drive (4, 10 ms) ---------- */
static void vDriveTask(void *pv) {
    TickType_t last = xTaskGetTickCount();
    int8_t target = 0;
    int cur = 0, kick = 0;
    for (;;) {
        xQueuePeek(xSpeedQ, &target, 0);
        if (g_stopped || !g_run || g_sl_hold) {   /* EBRAKE · 정지 · 정지선 대기 = 모두 제동 */
            cur = 0; kick = 0;                       /* RESUME 뒤에는 0에서 다시 출발(킥 포함) */
            motor_brake();
        } else {
            if (target > 0 && cur == 0) { cur = MIN_PCT; kick = KICK_MS / 10; }  /* 출발 */
            if (target > cur) { cur += ACCEL_STEP; if (cur > target) cur = target; }
            else cur = target;   /* 감속은 즉시 */
            if (cur > 0 && cur < MIN_PCT) cur = MIN_PCT;
            if (cur == 0) { motor_brake(); kick = 0; }
            else if (kick) { motor_set(100); kick--; }   /* 정지 마찰 이기기 */
            else motor_set((uint8_t)cur);
        }
        g_pwm_pct = (uint8_t)cur;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
    }
}

/* ---------- Sensor (3, 60 ms): 초음파 ---------- */
static void vSensorTask(void *pv) {
    TickType_t last = xTaskGetTickCount();
    uint16_t mm = 2000;
    uint8_t near = 0;
    us_start();
    for (;;) {
        mm = us_measure_mm(mm);  /* 메아리를 알림으로 기다림 (CPU 양보) */
        g_dist_mm = mm;
        xQueueOverwrite(xDistQ, &mm);
        /* 잡음 거르기: STOP_MM 안쪽이 연속 NEAR_COUNT번 나와야 장애물 (최대 120 ms 지연) */
        if (mm < STOP_MM) { if (near < 255) near++; } else near = 0;
        if (g_run && !g_stopped && near >= NEAR_COUNT) xTaskNotify(hSafety, N_OBSTACLE, eSetBits);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(SENSOR_MS));
    }
}

/* ---------- Planner (2, 50 ms) ---------- */
static void vPlannerTask(void *pv) {
    TickType_t last = xTaskGetTickCount();
    uint8_t prevInv = 0;
    for (;;) {
        uint32_t n = 0;
        xTaskNotifyWait(0, 0xFFFFFFFF, &n, 0);
        uint16_t gap = 2000;
        xQueuePeek(xDistQ, &gap, 0);

        uint8_t inv = (g_flags & FLAG_PRIO_INVERT) ? 1 : 0;   /* 장면 5 */
        if (inv != prevInv) { vTaskPrioritySet(hBlackbox, inv ? 7 : 1); prevInv = inv; }

        if (!IS_LEADER && g_v2v_on && (n & N_LEADER_LOST) && g_mode == M_COOP) {
            g_mode = M_SOLO; log_event(LOG_MODE, M_SOLO);
        }
        /* 정지선: Zybo의 STOP/RESUME(g_sl_hold)으로만 들어가고 나온다. EBRAKE와는 별개 */
        if (g_sl_hold && g_mode != M_EBRAKE && g_mode != M_IDLE) g_mode = M_SIGNAL_WAIT;
        if (!g_sl_hold && g_mode == M_SIGNAL_WAIT)
            g_mode = (IS_LEADER || xTimerIsTimerActive(xLeaderWd)) ? M_COOP : M_SOLO;  /* 대기 중 리더가 끊겼으면 SOLO */

        int v = 0;
        switch (g_mode) {
        case M_COOP:
            v = (IS_LEADER || !g_v2v_on) ? V_CRUISE
                : g_leader_pct + (int)(K_GAP * ((int)gap - GAP_COOP_MM));
            break;
        case M_SOLO:
            v = (int)(K_GAP * ((int)gap - GAP_SOLO_MM));
            if (v > V_SOLO_MAX) v = V_SOLO_MAX;
            break;
        case M_SIGNAL_WAIT:
            v = 0;                 /* 신호색이 아니라 Zybo의 RESUME으로만 풀린다 */
            break;
        default: break;
        }
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        int8_t s = (int8_t)v;
        xQueueOverwrite(xSpeedQ, &s);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(50));
    }
}

/* ---------- Blackbox (평소 1, 장면 5에서 7) ---------- */
static volatile uint32_t sink;
static void vBlackboxTask(void *pv) {
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        TickType_t t0 = xTaskGetTickCount();
        while (xTaskGetTickCount() - t0 < pdMS_TO_TICKS(BUSY_MS))
            for (int i = 0; i < 100; i++) sink += i * 31u;   /* 가짜 압축 = CPU 점유 */
        vTaskDelayUntil(&last, pdMS_TO_TICKS(500));
    }
}

/* ---------- Logger (1): USART2로 사건과 1초마다 통계 ---------- */
static void vLoggerTask(void *pv) {
    static const char *names[] = { "", "EBRAKE", "EBRAKE_RX", "MODE", "STOPLINE" };  /* STOPLINE n = STOP token n, 256+n = RESUME */
    LogItem it;
    char line[96];
    for (;;) {
        int n;
        if (xQueueReceive(xLogQ, &it, pdMS_TO_TICKS(1000)) == pdTRUE)
            n = snprintf(line, sizeof line, "[%lu] %s %lu\r\n",
                         (unsigned long)it.tick, names[it.code], (unsigned long)it.arg);
        else
            n = snprintf(line, sizeof line,
                         "[stat] id=%d mode=%u pwm=%u dist=%u hold=%u rx=%lu dup=%lu lost=%lu\r\n",
                         MY_ID, g_mode, g_pwm_pct, g_dist_mm, g_sl_hold,
                         (unsigned long)g_rx_ok, (unsigned long)g_rx_dup, (unsigned long)g_beacon_lost);
        if (n > (int)sizeof line - 1) n = sizeof line - 1;
        HAL_UART_Transmit(&huart2, (uint8_t *)line, n, 20);
    }
}

/* ---------- 타이머 ---------- */
static void vLeaderWdCb(TimerHandle_t t) { xTaskNotify(hPlanner, N_LEADER_LOST, eSetBits); }

/* ---------- radio가 부르는 함수 ---------- */
void car_on_beacon(const BeaconP *b) {
    uint8_t was = g_run;
    g_flags  = b->flags;
    g_signal = b->signal;
    g_v2v_on = (b->flags & FLAG_V2V) ? 1 : 0;
    g_run    = (b->flags & FLAG_RUN) ? 1 : 0;
    if (g_run && !was) {          /* 출발 = 급정지 상태 해제 */
        g_stopped = 0; g_mode = M_COOP; DBG1_LO();
        car_stopline_on_run_start();   /* 새 장면: 정지선 대기 초기화 */
        if (!IS_LEADER) xTimerReset(xLeaderWd, 0);
    }
    if (!g_run) g_mode = M_IDLE;
}
void car_on_leader(const LeaderP *l) {
    g_leader_pct = l->pwm_pct;
    xTimerReset(xLeaderWd, 0);
    if (g_mode == M_SOLO && l->mode == M_COOP) g_mode = M_COOP;   /* 리더 복귀 */
}

/* ---------- main.c RTOS_THREADS에서 부른다 ---------- */
void car_app_init(void) {
    xSpeedQ = xQueueCreate(1, sizeof(int8_t));
    xDistQ  = xQueueCreate(1, sizeof(uint16_t));
    xLogQ   = xQueueCreate(16, sizeof(LogItem));
    xLeaderWd = xTimerCreate("ldrWd", pdMS_TO_TICKS(LEADER_WD_MS), pdFALSE, NULL, vLeaderWdCb);
    int8_t z = 0; uint16_t far = 2000;
    xQueueOverwrite(xSpeedQ, &z);
    xQueueOverwrite(xDistQ, &far);

    motor_init();

    xTaskCreate(vSafetyTask,   "safety", 192, NULL, 6, &hSafety);
    xTaskCreate(vDriveTask,    "drive",  160, NULL, 4, &hDrive);
    xTaskCreate(vSensorTask,   "sensor", 192, NULL, 3, &hSensor);
    xTaskCreate(vPlannerTask,  "plan",   192, NULL, 2, &hPlanner);
    xTaskCreate(vBlackboxTask, "bbox",   128, NULL, 1, &hBlackbox);
    xTaskCreate(vLoggerTask,   "log",    320, NULL, 1, &hLogger);
    radio_init();                 /* 차량 태스크를 다 만든 뒤 */
}
