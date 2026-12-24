// uno/bridge_light/bridge_light.ino — A팀 다리 신호등 + 정지선 감지 (Arduino_FreeRTOS, feilipu)
// 12/11 개편
//  - 입구 센서: 차 한 대를 감지하면 IN_LOCK_MS 동안 입구 감지 무시 (inLockTmr)
//  - 정지선 센서(D4) 추가: 상태기계로 도착 순서를 세고 MSG_STOPLINE으로 Zybo에 보고
//    (Uno는 세고 알리기만 한다. 멈출지 말지는 Zybo가 정한다)
// 틱이 약 15 ms라서 모든 시간은 대략값이다. 아래 상수는 실제 차 속도·센서에 맞게 조정한다.
// FreeRTOSConfig.h에서 configUSE_TIMERS, configUSE_COUNTING_SEMAPHORES가 1인지 확인.
// proto.h · proto.c 를 이 폴더에 복사해 둘 것 (새 proto.h 필수: MSG_STOPLINE 정의).
#include <Arduino_FreeRTOS.h>
#include <semphr.h>
#include <timers.h>
#include "proto.h"

// ---------- 핀 ----------
const uint8_t PIN_IN = 2, PIN_OUT = 3;   // 다리 입구·출구 센서 (INT0, INT1)
const uint8_t PIN_SL = 4;                // 정지선 센서 (폴링)
const uint8_t PIN_R = 9, PIN_Y = 10, PIN_G = 11;
const uint8_t PIN_WARN = 13;             // 정원 초과 진입 표시
const uint8_t CAPACITY = 2;              // 다리 정원
const uint8_t MAX_CARS = 3;              // 정지선에 오는 차 수 (1, 2, 3번)

// ---------- 튜닝 상수 ----------
const uint16_t IN_LOCK_MS        = 2500; // 입구: 한 대 감지 뒤 재감지 금지 시간
const uint8_t  SL_ACTIVE_LEVEL   = LOW;  // 정지선 센서가 물체를 볼 때의 레벨 (모듈이 HIGH를 내면 HIGH로)
const uint16_t SL_ON_CONFIRM_MS  = 60;   // 이 시간 동안 계속 감지돼야 "차 도착"으로 인정
const uint16_t SL_OFF_CONFIRM_MS = 500;  // 이 시간 동안 계속 미감지여야 "차가 떠남"으로 인정
const uint16_t SL_SAME_CAR_MS    = 1500; // 떠난 뒤 이 시간 안에 다시 감지되고, 그 사이 다리 입구
                                         // 통과가 없으면 같은 차가 다시 잡힌 것으로 본다
const uint16_t SL_POLL_MS        = 15;   // 정지선 폴링 주기 (최소 1틱)

// ---------- ZoneTask 알림 비트 ----------
#define B_IN      0x001
#define B_OUT     0x002
#define B_YELLOW  0x004   // 노랑 1초 끝
#define B_RESET   0x008   // ZONE_CMD 리셋
#define B_ALLRED  0x010
#define B_HBLOST  0x020
#define B_HBOK    0x040
#define B_ZONEON  0x080
#define B_ZONEOFF 0x100

static inline TickType_t ms2t(uint16_t ms) { TickType_t t = pdMS_TO_TICKS(ms); return t ? t : 1; }

SemaphoreHandle_t zoneSem;   // counting semaphore = 다리 남은 자리
SemaphoreHandle_t sigMutex;  // 신호 상태 보호 (Zone이 쓰고 Light·Comm이 읽음)
TimerHandle_t yellowTmr, hbTmr, inLockTmr;
TaskHandle_t hZone, hLight, hComm, hSl;
uint8_t g_signal = SIG_GREEN;
uint8_t g_seq = 0;

// 다리 입구 누적 통과 수 (ZoneTask만 쓴다, 1바이트라 읽기는 원자적)
volatile uint8_t g_entries = 0;
// 정지선 상태 (SlTask만 쓴다, Comm이 읽을 때는 임계구역)
volatile uint8_t sl_epoch = 0, sl_arrivals = 0, sl_car = 0, sl_flags = 0;

// ---------- 인터럽트·타이머: 알림만 보낸다 ----------
void irInIsr()  { xTaskNotifyFromISR(hZone, B_IN,  eSetBits, NULL); }
void irOutIsr() { xTaskNotifyFromISR(hZone, B_OUT, eSetBits, NULL); }
void yellowCb(TimerHandle_t) { xTaskNotify(hZone, B_YELLOW, eSetBits); }
void hbCb(TimerHandle_t)     { xTaskNotify(hZone, B_HBLOST, eSetBits); }
void inLockCb(TimerHandle_t) { }   // 타이머가 끝나면 입구 잠금이 저절로 풀린다

// ---------- 신호 상태 ----------
uint8_t getSignal() {
  xSemaphoreTake(sigMutex, portMAX_DELAY);
  uint8_t s = g_signal;
  xSemaphoreGive(sigMutex);
  return s;
}
void setSignal(uint8_t s) {
  xSemaphoreTake(sigMutex, portMAX_DELAY);
  bool changed = (g_signal != s);
  g_signal = s;
  xSemaphoreGive(sigMutex);
  if (changed) {
    xTaskNotifyGive(hLight);          // LED 바로 갱신
    xTaskNotify(hComm, 1, eSetBits);  // Zybo에 바로 보고
  }
}
uint8_t carsOnBridge() { return CAPACITY - uxSemaphoreGetCount(zoneSem); }

// ---------- ZoneTask (우선순위 3): 다리 안 차 수, 신호 결정 ----------
void ZoneTask(void *) {
  uint32_t bits;
  TickType_t lastIn = 0, lastOut = 0;
  const TickType_t DEB = ms2t(300);
  bool zoneOn = true, allRed = false, hbLost = false;
  for (;;) {
    xTaskNotifyWait(0, 0xFFFFFFFF, &bits, portMAX_DELAY);
    TickType_t now = xTaskGetTickCount();

    if (bits & B_ZONEON)  zoneOn = true;
    if (bits & B_ZONEOFF) zoneOn = false;
    if (bits & B_ALLRED)  allRed = true;
    if (bits & B_HBLOST)  hbLost = true;
    if (bits & B_HBOK)    hbLost = false;
    if (bits & B_RESET) {
      while (uxSemaphoreGetCount(zoneSem) < CAPACITY) xSemaphoreGive(zoneSem);
      allRed = false;
      digitalWrite(PIN_WARN, LOW);
      xTimerStop(inLockTmr, 0);
      g_entries = 0;
      xTaskNotifyGive(hSl);                     // 정지선 상태도 리셋
    }

    // 입구: 차 한 대를 감지하면 IN_LOCK_MS 동안 입구를 잠가 같은 차를 두 번 세지 않는다
    if ((bits & B_IN) && now - lastIn > DEB && xTimerIsTimerActive(inLockTmr) == pdFALSE) {
      lastIn = now;
      g_entries++;                              // 정지선 검증용 누적 수 (zoneOn과 무관)
      xTimerStart(inLockTmr, 0);
      if (zoneOn && xSemaphoreTake(zoneSem, 0) != pdTRUE)
        digitalWrite(PIN_WARN, HIGH);           // 빨간불에 들어온 차
      xTaskNotify(hComm, 1, eSetBits);
    }
    if ((bits & B_OUT) && now - lastOut > DEB) {
      lastOut = now;
      if (zoneOn && uxSemaphoreGetCount(zoneSem) < CAPACITY) xSemaphoreGive(zoneSem);
    }

    // 신호 결정: 위에서부터 우선
    uint8_t cur = getSignal();
    if (hbLost)       setSignal(SIG_BLINK);
    else if (allRed)  setSignal(SIG_RED);
    else if (!zoneOn) setSignal(SIG_GREEN);
    else if (uxSemaphoreGetCount(zoneSem) > 0) { xTimerStop(yellowTmr, 0); setSignal(SIG_GREEN); }
    else if (cur == SIG_GREEN || cur == SIG_BLINK) { setSignal(SIG_YELLOW); xTimerStart(yellowTmr, 0); }
    else if (bits & B_YELLOW) setSignal(SIG_RED);
  }
}

// ---------- SlTask (우선순위 2): 정지선 상태기계 ----------
// IDLE ─(감지)→ CONFIRM ─(ON_CONFIRM 동안 계속 감지)→ OCCUPIED (여기서 1번만 센다)
//   ↑                 └(중간에 미감지)→ IDLE (잡음)
//   └─(OFF_CONFIRM 동안 계속 미감지)─ RELEASE ←(미감지)─ OCCUPIED
//                                       └(다시 감지)→ OCCUPIED (깜빡임, 세지 않음)
// 차가 오래 서 있어도 OCCUPIED에 머물기 때문에 다시 세지 않는다.
enum { SL_IDLE, SL_CONFIRM, SL_OCCUPIED, SL_RELEASE };

static void slPublish() { xTaskNotify(hComm, 1, eSetBits); }

void SlTask(void *) {
  uint8_t st = SL_IDLE;
  uint8_t lastCar = 0;             // 마지막으로 센 차 ID
  uint8_t entriesAtArrival = 0;    // 그 차가 도착했을 때의 입구 누적 수
  TickType_t tEdge = 0, tRelease = 0;
  bool haveRelease = false;
  const TickType_t ON_T = ms2t(SL_ON_CONFIRM_MS), OFF_T = ms2t(SL_OFF_CONFIRM_MS);
  const TickType_t SAME_T = ms2t(SL_SAME_CAR_MS), POLL_T = ms2t(SL_POLL_MS);

  for (;;) {
    // 폴링 주기마다 깨어나고, ZoneTask가 리셋을 알리면 바로 깨어난다 (막히는 delay 없음)
    if (ulTaskNotifyTake(pdTRUE, POLL_T)) {
      bool present = (digitalRead(PIN_SL) == SL_ACTIVE_LEVEL);
      taskENTER_CRITICAL();
      sl_epoch++; sl_arrivals = 0; sl_car = 0;
      sl_flags = present ? (SLF_OCCUPIED | SLF_UNKNOWN) : 0;   // 리셋 순간 있던 물체는 세지 않는다
      taskEXIT_CRITICAL();
      st = present ? SL_OCCUPIED : SL_IDLE;
      lastCar = 0; entriesAtArrival = g_entries; haveRelease = false;
      slPublish();
      continue;
    }

    bool raw = (digitalRead(PIN_SL) == SL_ACTIVE_LEVEL);
    TickType_t now = xTaskGetTickCount();

    switch (st) {
    case SL_IDLE:
      if (raw) { st = SL_CONFIRM; tEdge = now; }
      break;

    case SL_CONFIRM:
      if (!raw) { st = SL_IDLE; break; }                 // 짧은 잡음
      if (now - tEdge < ON_T) break;
      // 감지 확정. 같은 차가 다시 잡힌 것인지 검사
      if (haveRelease && lastCar != 0 && g_entries == entriesAtArrival && now - tRelease < SAME_T) {
        st = SL_OCCUPIED;                                // 같은 차: 세지 않고 다시 잠금
        taskENTER_CRITICAL(); sl_car = lastCar; sl_flags |= SLF_OCCUPIED; taskEXIT_CRITICAL();
        slPublish();
        break;
      }
      {
        uint8_t fl = sl_flags & ~(SLF_UNKNOWN);
        if (lastCar != 0 && g_entries == entriesAtArrival) fl |= SLF_ENTRY_MISSED;  // 앞차 입구 통과 누락
        uint8_t n = sl_arrivals < 255 ? sl_arrivals + 1 : 255;
        uint8_t id = (n <= MAX_CARS) ? n : 0;            // 4번째부터는 ID를 알 수 없음
        if (id == 0) fl |= SLF_OVERFLOW;
        taskENTER_CRITICAL();
        sl_arrivals = n; sl_car = id; sl_flags = fl | SLF_OCCUPIED;
        taskEXIT_CRITICAL();
        lastCar = id; entriesAtArrival = g_entries;
        st = SL_OCCUPIED;
        slPublish();
      }
      break;

    case SL_OCCUPIED:                                    // 차가 서 있는 동안: 아무리 오래 있어도 세지 않음
      if (!raw) { st = SL_RELEASE; tEdge = now; }
      break;

    case SL_RELEASE:
      if (raw) { st = SL_OCCUPIED; break; }              // 잠깐 미감지: 같은 차로 유지
      if (now - tEdge < OFF_T) break;
      st = SL_IDLE; tRelease = now; haveRelease = true;  // 완전히 떠남 → 다음 차를 받을 준비
      taskENTER_CRITICAL(); sl_car = 0; sl_flags &= ~(SLF_OCCUPIED | SLF_UNKNOWN); taskEXIT_CRITICAL();
      slPublish();
      break;
    }
  }
}

// ---------- LightTask (우선순위 2): LED만 ----------
void lamps(bool r, bool y, bool g) { digitalWrite(PIN_R, r); digitalWrite(PIN_Y, y); digitalWrite(PIN_G, g); }
void LightTask(void *) {
  bool on = false;
  for (;;) {
    uint8_t s = getSignal();
    if (s == SIG_BLINK) {
      on = !on; lamps(false, on, false);
      ulTaskNotifyTake(pdTRUE, ms2t(500));
    } else {
      lamps(s == SIG_RED, s == SIG_YELLOW, s == SIG_GREEN);
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    }
  }
}

// ---------- CommTask (우선순위 1): Zybo와 유선 통신 ----------
void sendFrame(uint8_t type, const void *p, uint8_t len) {
  uint8_t buf[PROTO_MAX_FRAME];
  int n = proto_build(buf, type, SRC_UNO, g_seq++, p, len);
  Serial.write(buf, n);
}
void sendStatus() {
  SignalP sp = { getSignal(), carsOnBridge() };
  sendFrame(MSG_SIGNAL, &sp, sizeof sp);
  StopLineP sl;
  taskENTER_CRITICAL();
  sl.epoch = sl_epoch; sl.arrivals = sl_arrivals; sl.car = sl_car; sl.flags = sl_flags;
  taskEXIT_CRITICAL();
  sl.entries = g_entries;
  sendFrame(MSG_STOPLINE, &sl, sizeof sl);
}
void handleFrame(const Frame &f) {
  if (f.src != SRC_ZYBO) return;
  switch (f.type) {
    case MSG_HB:
      xTimerReset(hbTmr, 0);
      xTaskNotify(hZone, B_HBOK, eSetBits);
      break;
    case MSG_ZONE_CMD:
      if (f.len < 1) break;
      if (f.p[0] == ZC_RESET)    xTaskNotify(hZone, B_RESET, eSetBits);
      else if (f.p[0] == ZC_ON)  xTaskNotify(hZone, B_ZONEON, eSetBits);
      else if (f.p[0] == ZC_OFF) xTaskNotify(hZone, B_ZONEOFF, eSetBits);
      break;
    case MSG_ALL_RED:
      xTaskNotify(hZone, B_ALLRED, eSetBits);
      break;
  }
}
void CommTask(void *) {
  static Parser ps; static Frame f;            // 스택 대신 정적 메모리 (SRAM 절약)
  proto_parser_init(&ps);
  TickType_t lastTx = 0;
  for (;;) {
    while (Serial.available())
      if (proto_feed(&ps, (uint8_t)Serial.read(), &f)) handleFrame(f);
    uint32_t bits = 0;
    xTaskNotifyWait(0, 0xFFFFFFFF, &bits, 1);   // 1틱 쉬며 변화 대기
    if (bits || xTaskGetTickCount() - lastTx >= ms2t(200)) {
      sendStatus();                             // 변화 시 + 200 ms마다 (SIGNAL + STOPLINE)
      lastTx = xTaskGetTickCount();
    }
  }
}

void setup() {
  Serial.begin(38400);
  pinMode(PIN_R, OUTPUT); pinMode(PIN_Y, OUTPUT); pinMode(PIN_G, OUTPUT); pinMode(PIN_WARN, OUTPUT);
  pinMode(PIN_IN, INPUT_PULLUP); pinMode(PIN_OUT, INPUT_PULLUP); pinMode(PIN_SL, INPUT_PULLUP);

  zoneSem   = xSemaphoreCreateCounting(CAPACITY, CAPACITY);
  sigMutex  = xSemaphoreCreateMutex();
  yellowTmr = xTimerCreate("yel",  ms2t(1000),       pdFALSE, NULL, yellowCb);   // 원샷
  hbTmr     = xTimerCreate("hb",   ms2t(600),        pdFALSE, NULL, hbCb);       // 감시견
  inLockTmr = xTimerCreate("inLk", ms2t(IN_LOCK_MS), pdFALSE, NULL, inLockCb);   // 입구 잠금

  xTaskCreate(ZoneTask,  "zone",  160, NULL, 3, &hZone);
  xTaskCreate(SlTask,    "sl",    128, NULL, 2, &hSl);
  xTaskCreate(LightTask, "light", 128, NULL, 2, &hLight);
  xTaskCreate(CommTask,  "comm",  176, NULL, 1, &hComm);

  attachInterrupt(digitalPinToInterrupt(PIN_IN),  irInIsr,  FALLING);  // 태스크 만든 뒤에 켠다
  attachInterrupt(digitalPinToInterrupt(PIN_OUT), irOutIsr, FALLING);
  xTimerStart(hbTmr, 0);
  // feilipu 라이브러리는 setup()이 끝나면 스케줄러를 스스로 시작한다
}
void loop() {}  // idle 태스크 안에서 불린다. 비워 둔다

// 메모리가 모자라 리셋되면 스택을 160/128/128/176 → 128/112/96/160으로 줄인다.
// 입구·출구 센서가 물체를 볼 때 HIGH를 내는 모듈이면 FALLING을 RISING으로 바꾼다.
// 정지선 센서가 반대 레벨이면 SL_ACTIVE_LEVEL을 HIGH로 바꾼다.
