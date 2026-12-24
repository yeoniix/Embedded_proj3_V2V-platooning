/* car_stopline.c — 차량 정지선 정지/재출발 (12/11, 하드웨어 미검증)
 * Zybo가 MSG_CAR_CMD { target, cmd, token } 을 보낸다.
 *  - target이 내 ID 또는 CAR_ALL(0xFF)이 아니면 무시 → 다른 차 명령은 영향 없음
 *  - STOP  : g_sl_hold = 1. DriveTask가 10 ms 안에 제동하고, 풀릴 때까지 모터를 켜지 않는다
 *  - RESUME: g_sl_hold = 0. 다시 달릴지는 DriveTask가 g_run, g_stopped(EBRAKE)를 보고 정한다
 *  - 같은 명령이 여러 번 와도 결과가 같다 (멱등). 이미 RESUME 받은 token의 STOP은 버린다
 *    (반복 전송된 옛 STOP이 늦게 도착해도 다시 서지 않게)
 */
#include "car_app.h"
#include "car_stopline.h"

volatile uint8_t g_sl_hold = 0;
static uint8_t holdToken = 0;       /* 지금 대기 중인 STOP의 token */
static uint8_t resumedToken = 0;    /* 마지막으로 RESUME 받은 token (0 = 없음) */

void car_on_cmd(const CarCmdP *c) {
    if (c->target != MY_ID && c->target != CAR_ALL) return;    /* 내 명령이 아님 */

    if (c->cmd == CC_STOP) {
        if (c->target == CAR_ALL) return;                      /* 전체 STOP은 쓰지 않는다 */
        if (c->token != 0 && c->token == resumedToken) return; /* 이미 풀린 대기의 늦은 STOP */
        if (!g_sl_hold || holdToken != c->token) {
            g_sl_hold = 1; holdToken = c->token;
            DBG1_HI();                                         /* 측정: 정지 명령 수신 시각 */
            xTaskNotify(hPlanner, N_STOPLINE, eSetBits);       /* 모드 표시 갱신 */
            log_event(LOG_STOPLINE, c->token);
        }
    } else if (c->cmd == CC_RESUME) {
        if (c->target == CAR_ALL) {                            /* 장면 리셋: 무조건 해제 */
            g_sl_hold = 0; holdToken = 0; resumedToken = 0;
        } else if (g_sl_hold && c->token == holdToken) {       /* 내 대기를 정상적으로 해제 */
            g_sl_hold = 0; resumedToken = c->token;
            DBG1_LO();
            xTaskNotify(hPlanner, N_STOPLINE, eSetBits);
            log_event(LOG_STOPLINE, 0x100u | c->token);        /* 0x1xx = RESUME */
        } else if (!g_sl_hold) {
            resumedToken = c->token;                           /* STOP을 못 받았어도 기록만 */
        }
        /* token이 다른 RESUME은 무시: 다른(옛) 대기용 */
    }
}

void car_stopline_on_run_start(void) {   /* 새 장면 출발: 정지선 상태 초기화 */
    g_sl_hold = 0; holdToken = 0; resumedToken = 0;
}
