#ifndef PROTO_H
#define PROTO_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 공통 프레임 규칙 — Zybo, 차량(STM32), Uno, PC 도구가 모두 같은 파일을 쓴다.
   12/11 정지선 개편: MSG_CAR_CMD(0x21), MSG_STOPLINE(0x53) 추가. 기존 메시지는 그대로. */

#define SOF                 0xAA
#define PROTO_MAX_PAYLOAD   8
#define PROTO_MAX_FRAME     (6 + PROTO_MAX_PAYLOAD) /* SOF TYPE SRC SEQ LEN + payload + CHK */

enum { SRC_ZYBO = 0, SRC_CAR1 = 1, SRC_CAR2 = 2, SRC_CAR3 = 3, SRC_UNO = 4, SRC_PC = 9 };

enum {
    MSG_BEACON   = 0x01, /* Zybo → 전체, 100 ms              payload: BeaconP */
    MSG_LEADER   = 0x02, /* 리더 → 추종, 비콘 직후           payload: LeaderP */
    MSG_HB       = 0x0F, /* Zybo → Uno, 200 ms (유선)       payload: 없음 */
    MSG_EBRAKE   = 0x20, /* Zybo/리더 → 전체, 같은 seq 3회    payload: 1 B 이유 */
    MSG_CAR_CMD  = 0x21, /* [신규] Zybo → 특정 차 (무선)      payload: CarCmdP */
    MSG_SIGNAL   = 0x50, /* Uno → Zybo, 변화 시 + 200 ms    payload: SignalP */
    MSG_ZONE_CMD = 0x51, /* Zybo → Uno                      payload: 1 B 명령 */
    MSG_ALL_RED  = 0x52, /* Zybo → Uno                      payload: 없음 */
    MSG_STOPLINE = 0x53  /* [신규] Uno → Zybo, 변화 시 + 200 ms payload: StopLineP */
};

#define FLAG_RUN         0x01
#define FLAG_V2V         0x02
#define FLAG_PRIO_INVERT 0x04
#define FLAG_ZONE_ON     0x08

enum { SIG_GREEN = 0, SIG_YELLOW = 1, SIG_RED = 2, SIG_BLINK = 3 };
enum { M_IDLE = 0, M_COOP = 1, M_SOLO = 2, M_SIGNAL_WAIT = 3, M_EBRAKE = 4 };
enum { EB_OBSTACLE = 1, EB_PANEL = 2 };
enum { ZC_RESET = 1, ZC_ON = 2, ZC_OFF = 3 };

/* MSG_CAR_CMD */
#define CAR_ALL   0xFF            /* target: 모든 차 (리셋용 RESUME에만 쓴다) */
enum { CC_STOP = 1, CC_RESUME = 2 };

/* MSG_STOPLINE flags */
#define SLF_OCCUPIED     0x01     /* 지금 정지선에 차가 있음 */
#define SLF_OVERFLOW     0x02     /* 리셋 뒤 4번째 이상 도착 (ID 판단 불가) */
#define SLF_ENTRY_MISSED 0x04     /* 앞차의 다리 입구 통과가 감지되지 않았는데 다음 차 도착 */
#define SLF_UNKNOWN      0x08     /* 리셋 순간 이미 무언가 정지선에 있었음 (세지 않음) */

typedef struct { uint16_t cycle; uint8_t flags; uint8_t signal; } BeaconP;   /* 4 B */
typedef struct { uint8_t pwm_pct; uint8_t mode; } LeaderP;                   /* 2 B */
typedef struct { uint8_t signal; uint8_t cars; } SignalP;                    /* 2 B */
typedef struct { uint8_t target; uint8_t cmd; uint8_t token; } CarCmdP;      /* 3 B */
typedef struct {
    uint8_t epoch;     /* Uno가 리셋할 때마다 +1. 리셋 전 보고와 리셋 후 보고를 구분 */
    uint8_t arrivals;  /* 리셋 뒤 정지선에 도착한 차 수 (= 마지막 도착 차 ID) */
    uint8_t car;       /* 지금 정지선에 있는 차 ID (0 = 없음 또는 모름) */
    uint8_t entries;   /* 리셋 뒤 다리 입구를 통과한 차 수 (누적) */
    uint8_t flags;     /* SLF_* */
} StopLineP;                                                                 /* 5 B */

typedef struct {
    uint8_t type, src, seq, len;
    uint8_t p[PROTO_MAX_PAYLOAD];
} Frame;

typedef struct { uint8_t buf[PROTO_MAX_FRAME]; uint8_t n, need; } Parser;

int proto_build(uint8_t *out, uint8_t type, uint8_t src, uint8_t seq,
                const void *payload, uint8_t len); /* 만든 길이를 돌려줌 */
void proto_parser_init(Parser *ps);
int proto_feed(Parser *ps, uint8_t b, Frame *f); /* 1 = f에 완성된 프레임 */

#ifdef __cplusplus
}
#endif
#endif
