# esp_bridge_dbg — ESP32 브리지 디버그판 (12/11)

기존 esp_bridge.ino와 **전달 동작은 같고** (보드 UART2 ↔ ESP-NOW 채널 6), 디버깅 출력·시험 키가 추가됨.
Zybo·STM32 코드는 수정 없음. 4대 모두 이 코드를 올리고 **ROLE 한 줄만** 다르게.

| 붙는 곳 | ROLE | 배선 |
|---|---|---|
| Zybo | ROLE_ZYBO | JE1→GPIO16, GPIO17→JE2, JE5↔GND |
| 1/2/3번 차 | ROLE_CAR1/2/3 | PA9(D8)→GPIO16, GPIO17→PA10(D2), GND↔GND |
| PC 스니퍼 | ROLE_SNIFFER | USB만 (frame_tool.py COMx 921600) |

## 확인 순서 (ESP32를 노트북 USB에 꽂고 시리얼 모니터 115200)
1. 부팅 화면에 `ESP-NOW: 준비됨`
2. 다른 ESP 하나 켜고 `p` → `PONG ← ...  ✓ 무선 OK` (보드 없이 무선만 시험)
3. Zybo쪽: Zybo Run 하고 `[STAT]`의 `비콘 U20` 근처 → Zybo→ESP 선 OK
4. Zybo쪽: `u` → Zybo 콘솔 `leader alive` → ESP→Zybo 선 OK
5. 차쪽: `비콘 A20` 근처 → 무선 OK, `u` → 차 PuTTY `rx=` 증가 → ESP→차 선 OK
6. 1번 차쪽: `리더 U..` 증가 → 차→ESP 선 OK. Zybo쪽 `리더 A..` → Zybo가 leader를 받음

키: 0/1/2 출력 양, s 상태, c 초기화, p 핑, u 보드 선 시험, b 가짜 비콘(RUN 꺼짐, 차 안 움직임) 무선 송신, h 도움말.

검증 상태: PC에서 g++ 문법 검사만 통과(모의 헤더). 실제 보드 컴파일·동작은 미검증.
