// esp32/esp_bridge/esp_bridge.ino — 브리지와 스니퍼 한 파일 (팀별 구현 가이드 6절)
// Arduino-ESP32 3.x. 보드: ESP32 Dev Module
// 일반(차량·Zybo에 붙는 4대): UART(Serial2, GPIO16/17, 115200) <-> ESP-NOW 브로드캐스트
// 스니퍼(PC USB에 꽂는 1대): 아래 주석을 풀고 굽는다 -> PC USB(921600) <-> ESP-NOW
//   frame_tool.py COMx 921600 으로 모든 무선 프레임을 보고, 키를 눌러 비콘·EBRAKE를 쏠 수 있다
// #define SNIFFER
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define CH 6   // 모든 ESP32가 같은 채널. 손실이 많으면 1이나 11로
#ifdef SNIFFER
  #define LINK Serial
#else
  #define LINK Serial2
#endif
static uint8_t BCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

// Arduino-ESP32 2.x를 쓰면 첫 인자를 const uint8_t *mac 으로 바꾼다
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  LINK.write(data, len);   // 받은 프레임을 그대로 보드로
}

void setup() {
#ifdef SNIFFER
  Serial.begin(921600);
#else
  Serial2.begin(115200, SERIAL_8N1, 16, 17);   // RX=16, TX=17
#endif
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(CH, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_ps(WIFI_PS_NONE);   // 절전 끄기: 수신 지연이 줄고 일정해진다
  if (esp_now_init() != ESP_OK) ESP.restart();
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, BCAST, 6);
  p.channel = CH;
  p.encrypt = false;
  esp_now_add_peer(&p);
  esp_now_register_recv_cb(onRecv);
}

void loop() {   // UART에서 프레임 하나를 모아 패킷 하나로
  static uint8_t buf[16];
  static int n = 0, need = 0;
  while (LINK.available()) {
    uint8_t b = LINK.read();
    if (n == 0 && b != 0xAA) continue;          // 시작 바이트 대기
    buf[n++] = b;
    if (n == 5) {
      if (buf[4] > 8) { n = 0; continue; }      // LEN이 이상하면 버림
      need = 6 + buf[4];
    }
    if (need && n == need) {
      esp_now_send(BCAST, buf, n);
      n = need = 0;
    }
  }
}
