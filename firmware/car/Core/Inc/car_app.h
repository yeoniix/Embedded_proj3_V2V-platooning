#ifndef CAR_APP_H
#define CAR_APP_H
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "proto.h"

#ifndef MY_ID
#define MY_ID 1 /* 프로젝트 설정 > C/C++ Build > Settings > Preprocessor에서 MY_ID=2 등 */
#endif
#define IS_LEADER (MY_ID == 1)

/* Safety·Planner 알림 비트 */
#define N_EBRAKE      (1u << 0) /* 무선 EBRAKE — 무선 ISR이 Safety를 직접 깨움 */
#define N_OBSTACLE    (1u << 1) /* 내 초음파 장애물 */
#define N_STOPLINE    (1u << 2) /* 정지선 STOP/RESUME 상태가 바뀜 (12/11, Zybo 무선 명령) */
#define N_LEADER_LOST (1u << 3) /* 리더 감시 타이머 만료 */

/* B팀이 car_app.c에 구현, 같은 팀의 radio가 RadioRx 태스크 안에서 부른다 */
void car_on_beacon(const BeaconP *b);
void car_on_leader(const LeaderP *l);
void car_app_init(void); /* main.c RTOS_THREADS에서 부름 */
void log_event(uint8_t code, uint32_t arg); /* 막히지 않음, 큐가 차면 버림 */
enum { LOG_EBRAKE = 1, LOG_EBRAKE_RX, LOG_MODE, LOG_STOPLINE };

extern TaskHandle_t hSafety, hPlanner;
extern volatile uint8_t g_v2v_on; /* ISR 빠른 경로가 읽음 */
extern volatile uint8_t g_pwm_pct, g_mode; /* 리더가 LEADER로 보냄 */

/* 측정용 디버그 핀 (PC8, PC9) — 레지스터 직접 써서 지연 최소화 */
#define DBG0_HI() (GPIOC->BSRR = GPIO_PIN_8)
#define DBG0_LO() (GPIOC->BRR  = GPIO_PIN_8)
#define DBG1_HI() (GPIOC->BSRR = GPIO_PIN_9)
#define DBG1_LO() (GPIOC->BRR  = GPIO_PIN_9)
#endif
