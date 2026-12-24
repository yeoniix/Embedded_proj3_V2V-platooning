# 하드웨어

[← README](../README.md)

## 구성

| 구분 | 부품 |
|---|---|
| 차량 ×3 | STM32 Nucleo-F103RB, HC-SR04 초음파 센서, L298N 모터 드라이버, DC 모터, ESP32 |
| 관제 | Zybo Z7-20 (AXI UART Lite 2개, AXI GPIO), ESP32 |
| 신호등 | Arduino Uno, IR 센서 3개, 신호등 LED |

## 핀 연결

### Zybo ↔ Arduino Uno (38400 bps)

| Zybo | Uno | 비고 |
|---|---|---|
| JD1 (TX) | D0 (RX) | |
| JD2 (RX) | D1 (TX) | **1 kΩ + 2 kΩ 분압 필수.** Uno의 5 V 신호를 3.3 V로 낮춤 |
| GND | GND | 공통 접지 |

<img src="images/uart-divider.png" width="720" alt="Uno와 Zybo 사이의 UART 분압 회로">

### 제어 보드 ↔ ESP32 (115200 bps)

| 제어 보드 | ESP32 |
|---|---|
| Zybo JE1 (TX) / JE2 (RX) / JE5 (GND) | GPIO16 (RX) / GPIO17 (TX) / GND |
| Nucleo D8 = PA9 (TX) / D2 = PA10 (RX) / GND | GPIO16 (RX) / GPIO17 (TX) / GND |

### Arduino Uno

| 핀 | 기능 |
|---|---|
| D2 / D3 / D4 | 다리 입구 / 출구 / 정지선 IR 센서 (INPUT_PULLUP, 감지 시 LOW) |
| D9 / D10 / D11 | 적색 / 황색 / 녹색 LED |
| D13 | 경고 출력 |

## 레인

양옆에 벽을 세운 직선 레인입니다. 정지선, 다리 입구, 다리 출구에 IR 센서를 놓고 신호등은 다리 앞에 설치했습니다.

<img src="images/lane.jpg" height="360" alt="신호등을 설치한 직선 레인"> <img src="images/signal-ir.jpg" height="360" alt="신호등 LED와 IR 센서">
