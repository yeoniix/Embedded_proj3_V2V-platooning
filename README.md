<div align="center">

<img src="docs/images/banner.jpg" width="820" alt="Chaos Highway">

# 카오스 하이웨이 v2

### 협력형 자동 제동과 스마트 신호등

모형 차량 3대가 앞차의 급제동을 **무선으로 공유해 함께 멈추고**, 신호등과 관제의 허가를 받아 **정원 2대인 다리**를 차례로 통과합니다.

![FreeRTOS](https://img.shields.io/badge/FreeRTOS-3%20boards-009639)
![STM32](https://img.shields.io/badge/STM32-NUCLEO--F103RB%20%C3%973-03234B?logo=stmicroelectronics&logoColor=white)
![Zybo](https://img.shields.io/badge/Zybo-Z7--20-E01F27?logo=amd&logoColor=white)
![Arduino](https://img.shields.io/badge/Arduino-Uno-00878F?logo=arduino&logoColor=white)
![ESP32](https://img.shields.io/badge/ESP32%20%C3%974-ESP--NOW-E7352C?logo=espressif&logoColor=white)

</div>

## 시연

### ① 앞차가 멈추면? — V2V 끔 / 켬

<img src="docs/images/v2v-off-on.gif" width="640" alt="왼쪽 V2V OFF는 차간 간격이 좁고, 오른쪽 V2V ON은 간격을 두고 정지">

V2V를 켜면 리더의 급제동 메시지를 받자마자 제동해 **접촉 없이 정지**했습니다. 끄면 각자 초음파로 앞차를 감지한 뒤에야 제동해 간격이 줄거나 접촉하는 경우가 있었습니다.

### ② 제동보다 기록이 먼저라면? — 우선순위 변경

<img src="docs/images/priority.gif" width="640" alt="왼쪽 제동 우선은 간격을 두고 정지, 오른쪽 우선순위 반전은 앞차와 접촉">

V2V를 켠 상태에서 기록용 태스크의 우선순위만 제동 태스크보다 높였더니 **앞차와 접촉**했습니다. 메시지가 빨리 도착해도 제동 태스크가 바로 실행되지 못하면 늦는다는 것을 보여 줍니다.

### ③ 다리 위는 두 대까지 — 진입 제어

<img src="docs/images/bridge.gif" width="414" alt="두 대가 통과하고 세 번째 차량은 정지선에서 대기한 뒤 재출발">

두 대가 들어가면 신호가 빨간색으로 바뀌고 **세 번째 차량은 정지선에서 기다립니다.** 앞차 한 대가 빠져나가면 신호가 초록색으로 바뀌고 다시 출발합니다.

> 결과는 영상으로 정지와 접촉 여부를 비교한 것이며, 제동 지연 시간은 계측하지 않았습니다.

## 시스템 구조

```mermaid
flowchart LR
    IR["IR 센서 ×3<br/>입구 · 출구 · 정지선"] --> UNO["Arduino Uno<br/>신호등"]
    UNO <-->|"UART 38400"| Z["Zybo Z7-20<br/>관제"]
    P["버튼 · 스위치"] --> Z
    Z <-->|"UART 115200"| E0["ESP32"]
    E0 <-.->|ESP-NOW| E["ESP32 ×3"]
    E <-->|"UART 115200"| C["STM32 차량 ×3<br/>1 리더 · 2, 3 추종"]
```

| 보드 | 역할 | 주요 동작 |
|---|---|---|
| **STM32 ×3** | 차량 | 거리 측정, 주행과 제동. 같은 펌웨어에서 `MY_ID`가 1이면 리더, 2·3이면 추종 |
| **Zybo Z7-20** | 관제 | 출발 조건 확인, 차량별 다리 진입 허가, 연결 감시 |
| **Arduino Uno** | 신호등 | 다리 위 차량 수와 정지선 도착 감지, LED 제어 |
| **ESP32 ×4** | 무선 중계 | UART 프레임을 ESP-NOW로 전달. 관제에 1개, 차량마다 1개 |

<div align="center">
<img src="docs/images/platoon.jpg" height="300" alt="레인에 줄지어 선 차량 3대">
<img src="docs/images/car.jpg" height="300" alt="STM32 모형 차량">
</div>

## 급제동 경로

```mermaid
flowchart LR
    subgraph ON["V2V 켬"]
        A1["리더 급제동<br/>EBRAKE 3회 방송"] --> A2["추종차 수신 ISR<br/>TYPE 확인"]
    end
    subgraph OFF["V2V 끔"]
        B1["SensorTask<br/>60 ms마다 거리 측정"] --> B2["150 mm 미만<br/>2회 연속"]
    end
    A2 -->|Task Notification| S["SafetyTask<br/>우선순위 6"]
    B2 -->|Task Notification| S
    S --> M["모터 제동"]
```

수신 ISR은 프레임이 다 도착하기 전, 메시지 종류를 읽는 순간 제동 태스크를 깨웁니다. 체크섬 확인 전이라 손상된 데이터로 불필요하게 멈출 수는 있지만, **틀리더라도 안전한 쪽**을 택했습니다.

## FreeRTOS를 쓴 곳

| 요소 | 적용 위치 | 이유 |
|---|---|---|
| **Task Notification** | 차량 수신 ISR → SafetyTask, IR 센서 ISR → ZoneTask | 급한 이벤트를 주기 작업보다 먼저 처리 |
| **선점형 우선순위** | SafetyTask를 다른 주행 태스크보다 높게 설정 | 다른 작업 중에도 제동을 먼저 실행 |
| **Counting Semaphore** | Uno의 다리 남은 자리 (0~2) | 정원 관리 |
| **Event Group** | Zybo의 리더·Uno 연결 비트 | 둘 다 연결되어야 출발 허가 |
| **Mutex** | 리더의 송신 UART | 주기 상태와 급제동 메시지가 섞이지 않게 보호 |
| **Stream Buffer / Queue** | 차량 수신 바이트 / Zybo 송신 요청 | ISR과 파서, 판단과 전송을 분리 |
| **Software Timer** | 비콘, 하트비트, 연결 감시, 황색 신호 | 주기와 시간 제한 관리 |

보드별 태스크와 우선순위는 [RTOS 설계 문서](docs/rtos.md)에 있습니다.

## 설계 포인트

- **진입 예약:** 허가를 받았지만 아직 입구를 지나지 않은 차량도 자리를 차지한 것으로 셉니다. 센서가 반응하기 전에 정원을 넘겨 허가하는 상황을 막습니다.
- **FIFO 대기열:** 정지선에 먼저 도착한 차량부터 진입을 허가합니다.
- **정지 상태 분리:** 정지선 대기와 급제동을 따로 관리해, 출발 명령을 받아도 급제동은 풀리지 않습니다.
- **통신 두절 대비:** 추종차가 리더 신호를 500 ms 동안 못 받으면 독립 주행으로 바꾸고, Uno가 관제 신호를 600 ms 동안 못 받으면 황색 점멸로 바꿉니다.

## 조작

| Zybo | 기능 |
|---|---|
| BTN0 / BTN1 / BTN2 / BTN3 | 출발·정지 / 급제동 / 다리 초기화 / 전체 적색 |
| SW0 / SW1 / SW2 | V2V / 다리 제어 / 기록 태스크 우선순위 상향 |
| LD0 / LD1 / LD2 / LD3 | 주행 중 / V2V / 리더 연결 / Uno 연결 |

1. 차량 1·2·3을 출발선에 순서대로 놓습니다.
2. LD2와 LD3이 켜졌는지 확인합니다. 둘 다 연결되어야 출발합니다.
3. SW0~SW2로 시험 조건을 고르고 BTN0을 누릅니다.

## 문서

| 문서 | 내용 |
|---|---|
| [하드웨어](docs/hardware.md) | 부품, 핀 연결, 레인 구성 |
| [통신 규격](docs/protocol.md) | 프레임 형식, 메시지 종류, 통신 두절 처리 |
| [RTOS 설계](docs/rtos.md) | 보드별 태스크, 우선순위, 다리 진입 판단 |

## 한계와 개선 방향

| 한계 | 개선 방향 |
|---|---|
| 정지선의 차량 ID를 도착 순서로 추정 | 차량을 직접 식별하는 수단 추가 |
| 영상으로 접촉 여부만 비교 | 급제동 수신부터 모터 정지까지의 지연 계측 |
| 리더만 급제동을 방송 | 추종차도 장애물을 감지하면 방송 |

---

<div align="center">
<sub>경희대학교 임베디드시스템 설계 프로젝트 3 · 7조 (7인 팀) · 2026</sub>
</div>
