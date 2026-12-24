// esp_bridge_dbg.ino — 카오스 하이웨이 ESP32 브리지 (디버깅용 개정판, 12/11)
// 보드: ESP32 Dev Module, Arduino-ESP32 3.x (보드 관리자 "esp32 by Espressif Systems")
//
// 하는 일 (기존 esp_bridge.ino와 같음 + 디버깅 기능)
//   보드(UART2, GPIO16/17, 115200) ──프레임──> ESP-NOW 브로드캐스트(채널 6)
//   ESP-NOW 수신 ──프레임──> 보드(UART2)
//   → Zybo·STM32 코드는 하나도 안 바꿔도 된다. 프레임 형식은 proto.h 그대로.
//
// 추가된 것
//   1) 체크섬 검사: 깨진 프레임은 보내지 않고 개수만 센다 (BAD_CHK)
//   2) 바이트 사이 20 ms 넘게 끊기면 파서 리셋 (중간에 끊긴 프레임 때문에 다음 프레임까지 망가지는 것 방지)
//   3) PC USB(115200)로 상태 출력: 2초마다 [STAT] 한 줄 + 진단 힌트, 원하면 프레임 하나하나 해석해서 출력
//   4) USB 키 명령: 무선만 따로, 선만 따로 시험할 수 있다 (아래 h 도움말)
//   5) 파란 LED(GPIO2): 프레임이 오갈 때마다 깜빡임
//
// ★ 올리기 전에 바꿀 곳: 딱 한 줄, ROLE ★
//   Zybo에 붙는 ESP32  → ROLE_ZYBO
//   1/2/3번 차 ESP32   → ROLE_CAR1 / ROLE_CAR2 / ROLE_CAR3
//   PC 스니퍼(frame_tool.py COMx 921600) → ROLE_SNIFFER
//   ROLE은 출력 이름과 진단 힌트에만 쓰인다. 프레임 전달 동작은 전부 같다.
//
// 배선 (모든 역할 공통, 스니퍼 제외)
//   ESP32 GPIO16(RX2) <- 보드 TX   (Zybo JE1 / Nucleo PA9=D8)
//   ESP32 GPIO17(TX2) -> 보드 RX   (Zybo JE2 / Nucleo PA10=D2)
//   ESP32 GND         <-> 보드 GND (Zybo JE5 / Nucleo GND)   ← 이거 빠지면 아무것도 안 된다
//   전원: ESP32 USB (노트북이나 충전기). 3V3 핀에 5V 금지.

#define ROLE_ZYBO     0
#define ROLE_CAR1     1
#define ROLE_CAR2     2
#define ROLE_CAR3     3
#define ROLE_SNIFFER  9

#define ROLE  ROLE_ZYBO          // ← 여기만 바꾼다

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

// ---------------- 설정 ----------------
#define CH          6            // 모든 ESP32가 같은 채널
#define LINK_BAUD   115200       // 보드 쪽 UART
#define DBG_BAUD    115200       // PC USB 디버그 출력 (스니퍼는 921600)
#define PIN_RX      16
#define PIN_TX      17
#define PIN_LED     2            // DevKit 파란 LED (없으면 그냥 무시됨)
#define STAT_MS     2000         // [STAT] 출력 주기
#define GAP_MS      20           // 프레임 중간 끊김 판정

// ---------------- proto.h 내용 (그대로) ----------------
#define SOF 0xAA
#define MAXP 8
#define MAXF (6 + MAXP)
enum { SRC_ZYBO = 0, SRC_CAR1 = 1, SRC_CAR2 = 2, SRC_CAR3 = 3, SRC_UNO = 4, SRC_PC = 9 };
enum { MSG_BEACON = 0x01, MSG_LEADER = 0x02, MSG_HB = 0x0F, MSG_EBRAKE = 0x20,
       MSG_CAR_CMD = 0x21, MSG_SIGNAL = 0x50, MSG_ZONE_CMD = 0x51, MSG_ALL_RED = 0x52,
       MSG_STOPLINE = 0x53 };
// 디버그 전용 (ESP끼리만, 보드로는 안 넘김)
#define MSG_DBG_PING 0x7E
#define MSG_DBG_PONG 0x7F

#if ROLE == ROLE_SNIFFER
  #define LINK Serial
#else
  #define LINK Serial2
#endif

// ---------------- 자료형 (Arduino 자동 프로토타입 때문에 맨 위에) ----------------
struct RxParser { uint8_t buf[MAXF]; uint8_t n, need; uint32_t t; };
struct LogItem  { uint8_t dir; uint8_t len; int8_t rssi; uint8_t mac[6]; uint8_t d[MAXF]; };
enum { DIR_UART2AIR = 0, DIR_AIR2UART = 1, DIR_PONG = 2, DIR_PING = 3 };

static uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static QueueHandle_t logQ;
static RxParser upar;                      // UART 쪽 파서
static uint8_t verbose = 1;                // 0: STAT만, 1: 중요 프레임, 2: 전부
static uint8_t mySeq = 0;

// 카운터 (u_ = UART 쪽, a_ = 무선 쪽)
static volatile uint32_t u_bytes, u_frames, u_badchk, u_badlen, u_gap;
static volatile uint32_t a_tx, a_txfail, a_rx, a_rxbad, a_rxdbg, u_txbytes, logDrop;
static volatile uint32_t cntUartBeacon, cntUartLeader, cntAirBeacon, cntAirLeader;
static volatile uint32_t lastAirFromSrc[10];   // src별 마지막 무선 수신 시각
static volatile int8_t   lastRssi[10];
static volatile uint32_t ledUntil;

// ---------------- 공용 함수 ----------------
static uint8_t xsum(const uint8_t *d, int n) { uint8_t c = 0; while (n--) c ^= *d++; return c; }

static int build(uint8_t *o, uint8_t type, uint8_t src, uint8_t seq, const void *p, uint8_t len) {
  o[0] = SOF; o[1] = type; o[2] = src; o[3] = seq; o[4] = len;
  if (len) memcpy(&o[5], p, len);
  o[5 + len] = xsum(&o[1], 4 + len);
  return 6 + len;
}

// 프레임 한 개가 형식에 맞는지 (무선으로 받은 패킷 검사용)
static bool validFrame(const uint8_t *d, int len) {
  if (len < 6 || len > MAXF) return false;
  if (d[0] != SOF || d[4] > MAXP || len != 6 + d[4]) return false;
  return xsum(&d[1], len - 2) == d[len - 1];
}

// 1 = 프레임 완성, -1 = 체크섬 오류, -2 = 길이 오류, 0 = 아직
static int feed(RxParser &ps, uint8_t b, uint32_t now) {
  if (ps.n && now - ps.t > GAP_MS) { ps.n = 0; u_gap++; }   // 중간에 끊긴 프레임 버림
  ps.t = now;
  if (ps.n == 0 && b != SOF) return 0;
  ps.buf[ps.n++] = b;
  if (ps.n == 5) {
    if (ps.buf[4] > MAXP) { ps.n = 0; return -2; }
    ps.need = 6 + ps.buf[4];
  }
  if (ps.n >= 5 && ps.n == ps.need) {
    ps.n = 0;
    return (xsum(&ps.buf[1], ps.need - 2) == ps.buf[ps.need - 1]) ? 1 : -1;
  }
  return 0;
}

static const char *roleName(int r) {
  switch (r) {
    case ROLE_ZYBO: return "ZYBO";
    case ROLE_CAR1: return "CAR1";
    case ROLE_CAR2: return "CAR2";
    case ROLE_CAR3: return "CAR3";
    default:        return "SNIFFER";
  }
}
static const char *srcName(uint8_t s) {
  switch (s) {
    case SRC_ZYBO: return "ZYBO"; case SRC_CAR1: return "CAR1"; case SRC_CAR2: return "CAR2";
    case SRC_CAR3: return "CAR3"; case SRC_UNO: return "UNO"; case SRC_PC: return "PC";
    default: return "?";
  }
}

// 프레임을 사람이 읽을 수 있게
static void printFrame(const char *tag, const uint8_t *d, int len, int rssi) {
  uint8_t t = d[1], s = d[2], q = d[3], L = d[4];
  const uint8_t *p = &d[5];
  Serial.printf("%7lu %s %-4s seq=%3u ", (unsigned long)millis(), tag, srcName(s), q);
  switch (t) {
    case MSG_BEACON:
      if (L == 4) {
        uint16_t cyc = p[0] | (p[1] << 8);
        Serial.printf("BEACON cyc=%u flags=%02X[%s%s%s%s] sig=%u", cyc, p[2],
                      (p[2] & 1) ? "RUN " : "", (p[2] & 2) ? "V2V " : "",
                      (p[2] & 4) ? "PINV " : "", (p[2] & 8) ? "ZONE" : "", p[3]);
      } else Serial.printf("BEACON len?%u", L);
      break;
    case MSG_LEADER:
      if (L == 2) Serial.printf("LEADER pwm=%u%% mode=%u", p[0], p[1]);
      else Serial.printf("LEADER len?%u", L);
      break;
    case MSG_EBRAKE:
      Serial.printf("*** EBRAKE reason=%u ***", L ? p[0] : 0);
      break;
    case MSG_CAR_CMD:
      if (L == 3) Serial.printf("CAR_CMD target=%s%u cmd=%s token=%u",
                                p[0] == 0xFF ? "ALL/" : "", p[0],
                                p[1] == 1 ? "STOP" : p[1] == 2 ? "RESUME" : "?", p[2]);
      else Serial.printf("CAR_CMD len?%u", L);
      break;
    default:
      Serial.printf("type=0x%02X len=%u :", t, L);
      for (int i = 0; i < L; i++) Serial.printf(" %02X", p[i]);
  }
  if (rssi != 127) Serial.printf("  rssi=%d", rssi);
  Serial.println();
}

// 출력할지 결정: verbose 1이면 비콘·리더(초당 10번씩)는 빼고 출력
static bool worthPrinting(uint8_t type) {
  if (verbose >= 2) return true;
  if (verbose == 0) return false;
  return !(type == MSG_BEACON || type == MSG_LEADER);
}

// ---------------- 무선 수신 (WiFi 태스크에서 불림: 짧게) ----------------
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  int8_t rssi = (info && info->rx_ctrl) ? info->rx_ctrl->rssi : 0;
  if (!validFrame(data, len)) { a_rxbad++; return; }

  uint8_t type = data[1], src = data[2];
  if (type == MSG_DBG_PING || type == MSG_DBG_PONG) {   // ESP끼리 시험: 보드로 안 넘김
    a_rxdbg++;
    LogItem it; it.dir = (type == MSG_DBG_PING) ? DIR_PING : DIR_PONG;
    it.len = len; it.rssi = rssi; memcpy(it.mac, info->src_addr, 6); memcpy(it.d, data, len);
    if (xQueueSend(logQ, &it, 0) != pdTRUE) logDrop++;
    return;
  }

  u_txbytes += LINK.write(data, len);       // ★ 핵심: 받은 프레임을 바로 보드로
  a_rx++;
  if (src < 10) { lastAirFromSrc[src] = millis(); lastRssi[src] = rssi; }
  if (type == MSG_BEACON) cntAirBeacon++;
  if (type == MSG_LEADER) cntAirLeader++;
  ledUntil = millis() + 15;

#if ROLE != ROLE_SNIFFER
  if (worthPrinting(type)) {
    LogItem it; it.dir = DIR_AIR2UART; it.len = len; it.rssi = rssi;
    memcpy(it.mac, info->src_addr, 6); memcpy(it.d, data, len);
    if (xQueueSend(logQ, &it, 0) != pdTRUE) logDrop++;
  }
#endif
}

// ---------------- 무선 송신 ----------------
static void airSend(const uint8_t *d, int n) {
  if (esp_now_send(BCAST, d, n) == ESP_OK) a_tx++;
  else a_txfail++;
  ledUntil = millis() + 15;
}

#if ROLE != ROLE_SNIFFER
// ---------------- 진단 출력 ----------------
static uint32_t prevUB, prevAB, prevUL, prevAL, prevUF, prevAR;

static void printStat() {
  uint32_t now = millis();
  uint32_t dUF = u_frames - prevUF, dAR = a_rx - prevAR;
  uint32_t dUB = cntUartBeacon - prevUB, dAB = cntAirBeacon - prevAB;
  uint32_t dUL = cntUartLeader - prevUL, dAL = cntAirLeader - prevAL;
  prevUF = u_frames; prevAR = a_rx; prevUB = cntUartBeacon; prevAB = cntAirBeacon;
  prevUL = cntUartLeader; prevAL = cntAirLeader;

  Serial.printf("[STAT %s] 보드->무선 %lu (bytes %lu, badchk %lu, badlen %lu, 끊김 %lu, txfail %lu) | "
                "무선->보드 %lu (bad %lu) | 최근2s: 보드발 %lu, 무선발 %lu, 비콘 U%lu/A%lu, 리더 U%lu/A%lu\n",
                roleName(ROLE), (unsigned long)u_frames, (unsigned long)u_bytes,
                (unsigned long)u_badchk, (unsigned long)u_badlen, (unsigned long)u_gap,
                (unsigned long)a_txfail, (unsigned long)a_rx, (unsigned long)a_rxbad,
                (unsigned long)dUF, (unsigned long)dAR,
                (unsigned long)dUB, (unsigned long)dAB, (unsigned long)dUL, (unsigned long)dAL);

  // 누가 들리는지
  Serial.print("        들리는 상대:");
  bool any = false;
  for (int s = 0; s < 10; s++) {
    if (!lastAirFromSrc[s]) continue;
    uint32_t age = now - lastAirFromSrc[s];
    if (age > 5000) continue;
    Serial.printf(" %s(%lums전, rssi %d)", srcName(s), (unsigned long)age, lastRssi[s]);
    any = true;
  }
  if (!any) Serial.print(" 없음");
  Serial.println();

  // 진단 힌트
#if ROLE == ROLE_ZYBO
  if (dUB == 0)
    Serial.println("  ! Zybo 비콘이 UART로 안 들어옴 → Zybo Run 했는지, JE1→GPIO16 선, GND(JE5) 공통인지 확인");
  else if (u_badchk + u_badlen > 0 && dUF < dUB)
    Serial.println("  ! 깨진 프레임 있음 → 선 길이·접촉, GND 확인");
  if (dUB && dAL == 0)
    Serial.println("  ! 1번 차 LEADER가 무선으로 안 옴 → 차 ESP 전원/채널/코드, 차가 비콘을 받는지(차 PuTTY rx=) 확인");
  if (dAL)
    Serial.println("  ✓ 1번 차 LEADER 수신 중 → Zybo 콘솔에 leader alive가 떠야 함. 안 뜨면 GPIO17→JE2 선 확인 ('u' 키로 시험)");
#else
  if (dAB == 0)
    Serial.println("  ! Zybo 비콘이 무선으로 안 옴 → Zybo쪽 ESP 전원/채널, Zybo가 Run 중인지 확인 ('p' 키로 무선만 시험)");
  else
    Serial.println("  ✓ 비콘 수신 중 → 차 PuTTY의 rx=가 늘어야 함. 안 늘면 GPIO17→PA10(D2) 선, GND 확인 ('u' 키로 시험)");
#if ROLE == ROLE_CAR1
  if (dAB && dUL == 0)
    Serial.println("  ! 비콘은 받는데 차가 LEADER를 안 보냄 → PA9(D8)→GPIO16 선 확인, 차가 리더(1번) 코드인지 확인");
#endif
#endif
  if (logDrop) { Serial.printf("  (출력 밀림 %lu개 생략 — 전달은 정상)\n", (unsigned long)logDrop); logDrop = 0; }
}

static void help() {
  Serial.println();
  Serial.println("==== 키 명령 (시리얼 모니터 위 입력칸에 치고 Enter) ====");
  Serial.println(" 0 / 1 / 2 : 출력 양  0=STAT만  1=중요 프레임(기본)  2=비콘까지 전부");
  Serial.println(" s : 상태 지금 출력      c : 카운터 0으로");
  Serial.println(" p : 무선 핑 → 켜져 있는 다른 ESP들이 PONG으로 대답 (보드 없이 무선만 시험)");
#if ROLE == ROLE_ZYBO
  Serial.println(" u : 보드 선 시험 → Zybo에 가짜 LEADER(1번 차) 1개 보냄. Zybo 콘솔에 leader alive 뜨면 GPIO17→JE2 OK");
  Serial.println(" b : 가짜 비콘(RUN 꺼짐)을 무선으로 → 차들 rx= 증가 확인 (Zybo 없이 차 쪽 시험)");
#else
  Serial.println(" u : 보드 선 시험 → 차에 가짜 비콘(RUN 꺼짐) 1개 보냄. 차 PuTTY rx= 가 늘면 GPIO17→PA10 OK");
  Serial.println(" b : 가짜 비콘(RUN 꺼짐)을 무선으로 → 다른 차 rx= 증가 확인");
#endif
  Serial.println(" h : 이 도움말");
  Serial.println("=======================================================");
}

static void fakeBeacon(uint8_t *o, int &n) {
  static uint16_t cyc = 60000;
  uint8_t p[4] = { (uint8_t)(cyc & 0xFF), (uint8_t)(cyc >> 8), 0x00, 0 };  // flags 0 = RUN 꺼짐 (차 안 움직임)
  cyc++;
  n = build(o, MSG_BEACON, SRC_ZYBO, 200 + (mySeq++ % 50), p, 4);
}

static void handleKey(char k) {
  uint8_t f[MAXF]; int n;
  switch (k) {
    case '0': case '1': case '2': verbose = k - '0'; Serial.printf("[cmd] verbose=%u\n", verbose); break;
    case 's': printStat(); break;
    case 'c':
      u_bytes = u_frames = u_badchk = u_badlen = u_gap = 0;
      a_tx = a_txfail = a_rx = a_rxbad = a_rxdbg = u_txbytes = 0;
      Serial.println("[cmd] 카운터 초기화"); break;
    case 'p': {
      uint8_t p[1] = { (uint8_t)ROLE };
      n = build(f, MSG_DBG_PING, SRC_PC, mySeq++, p, 1);
      airSend(f, n);
      Serial.println("[cmd] PING 보냄 → 1초 안에 PONG이 와야 함 (안 오면 상대 ESP 전원/채널/이 코드인지 확인)");
      break;
    }
    case 'u':
#if ROLE == ROLE_ZYBO
    { uint8_t p[2] = { 0, 0 };   // pwm 0, mode IDLE
      n = build(f, MSG_LEADER, SRC_CAR1, 100 + (mySeq++ % 100), p, 2); }
#else
      fakeBeacon(f, n);
#endif
      LINK.write(f, n);
      printFrame("[시험→보드]", f, n, 127);
      break;
    case 'b':
      fakeBeacon(f, n);
      airSend(f, n);
      printFrame("[시험→무선]", f, n, 127);
      break;
    case 'h': case '?': help(); break;
  }
}
#endif  // !SNIFFER

// ---------------- setup / loop ----------------
void setup() {
  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
#if ROLE == ROLE_SNIFFER
  Serial.begin(921600);
#else
  Serial.begin(DBG_BAUD);
  Serial2.setRxBufferSize(512);
  Serial2.begin(LINK_BAUD, SERIAL_8N1, PIN_RX, PIN_TX);
#endif
  logQ = xQueueCreate(32, sizeof(LogItem));

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_ps(WIFI_PS_NONE);
  esp_err_t ce = esp_wifi_set_channel(CH, WIFI_SECOND_CHAN_NONE);

  (void)ce;
  bool ok = (esp_now_init() == ESP_OK);
  if (ok) {
    esp_now_peer_info_t p = {};
    memcpy(p.peer_addr, BCAST, 6);
    p.channel = CH;
    p.ifidx = WIFI_IF_STA;
    p.encrypt = false;
    ok = (esp_now_add_peer(&p) == ESP_OK) && (esp_now_register_recv_cb(onRecv) == ESP_OK);
  }

#if ROLE != ROLE_SNIFFER
  delay(300);
  Serial.println();
  Serial.println("==============================================");
  Serial.printf(" 카오스 하이웨이 ESP32 브리지 (디버그판)  역할: %s\n", roleName(ROLE));
  Serial.printf(" MAC %s   채널 %d%s\n", WiFi.macAddress().c_str(), CH, ce == ESP_OK ? "" : " (채널 설정 실패!)");
  Serial.printf(" 보드 UART: RX=GPIO%d  TX=GPIO%d  %d bps\n", PIN_RX, PIN_TX, LINK_BAUD);
  Serial.printf(" ESP-NOW: %s\n", ok ? "준비됨" : "초기화 실패 → 3초 뒤 재부팅");
  Serial.println("==============================================");
  help();
#endif
  if (!ok) { delay(3000); ESP.restart(); }
}

void loop() {
  uint32_t now = millis();

  // 1) 보드 → 무선
  while (LINK.available()) {
    uint8_t b = LINK.read();
    u_bytes++;
    int r = feed(upar, b, now);
    if (r == 1) {
      int n = upar.need;
      airSend(upar.buf, n);
      u_frames++;
      if (upar.buf[1] == MSG_BEACON) cntUartBeacon++;
      if (upar.buf[1] == MSG_LEADER) cntUartLeader++;
#if ROLE != ROLE_SNIFFER
      if (worthPrinting(upar.buf[1])) printFrame("[보드→무선]", upar.buf, n, 127);
#endif
    } else if (r == -1) {
      u_badchk++;
    } else if (r == -2) {
      u_badlen++;
    }
  }

#if ROLE != ROLE_SNIFFER
  // 2) 무선 수신 로그 출력 + PING 응답
  LogItem it;
  while (xQueueReceive(logQ, &it, 0) == pdTRUE) {
    if (it.dir == DIR_PING) {
      uint8_t f[MAXF];
      uint8_t p[1] = { (uint8_t)ROLE };
      int n = build(f, MSG_DBG_PONG, SRC_PC, it.d[3], p, 1);
      airSend(f, n);
      Serial.printf("[무선] PING 받음 (보낸 쪽 역할 %s, MAC ..%02X:%02X, rssi %d) → PONG 보냄\n",
                    roleName(it.d[5]), it.mac[4], it.mac[5], it.rssi);
    } else if (it.dir == DIR_PONG) {
      Serial.printf("[무선] PONG ← %s  (MAC ..%02X:%02X, rssi %d)  ✓ 무선 OK\n",
                    roleName(it.d[5]), it.mac[4], it.mac[5], it.rssi);
    } else {
      printFrame("[무선→보드]", it.d, it.len, it.rssi);
    }
  }

  // 3) 키 입력
  while (Serial.available()) {
    char k = Serial.read();
    if (k != '\r' && k != '\n' && k != ' ') handleKey(k);
  }

  // 4) 주기 상태
  static uint32_t lastStat = 0;
  if (now - lastStat >= STAT_MS) { lastStat = now; printStat(); }
#endif

  // 5) LED
  digitalWrite(PIN_LED, (int32_t)(ledUntil - millis()) > 0 ? HIGH : LOW);
  delay(1);   // 1 ms 양보 (UART 버퍼 512 B면 1 ms에 11 B밖에 안 쌓여서 충분)
}
