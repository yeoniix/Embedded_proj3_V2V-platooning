#ifndef CAR_STOPLINE_H
#define CAR_STOPLINE_H
#include <stdint.h>
#include "proto.h"
/* 정지선 정지(STOP)/재출발(RESUME) — 12/11. 홀센서 대신 Zybo가 무선으로 알려 준다.
   EBRAKE(g_stopped)와는 완전히 따로 관리한다. 차가 움직이려면 둘 다 풀려 있어야 한다. */
extern volatile uint8_t g_sl_hold;          /* 1 = 정지선에서 대기 중 (Drive가 모터를 못 켠다) */
void car_on_cmd(const CarCmdP *c);          /* radio_stm32.c 의 handle()이 부른다 (RadioRx 태스크) */
void car_stopline_on_run_start(void);       /* car_on_beacon()에서 출발(0→1) 때 부른다 */
#endif
