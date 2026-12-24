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

## 목차

1. [프로젝트 소개](#프로젝트-소개)
2. [시연](#시연)
3. [시스템 구조](#시스템-구조)
4. [부품과 연결](#부품과-연결)
5. [차량 주행 제어](#차량-주행-제어)
6. [급제동 경로](#급제동-경로)
7. [다리 진입 제어](#다리-진입-제어)
8. [통신](#통신)
9. [태스크 설계](#태스크-설계)
10. [FreeRTOS를 쓴 곳](#freertos를-쓴-곳)
11. [설계 포인트](#설계-포인트)
12. [조작](#조작)
13. [시험 방법과 결과](#시험-방법과-결과)
14. [폴더 구조](#폴더-구조)
15. [문서](#문서)
16. [한계와 개선 방향](#한계와-개선-방향)

## 프로젝트 소개

앞차가 급정거하면 뒤차는 거리가 줄어든 것을 센서로 확인한 뒤에야 멈춥니다. 그사이 간격이 좁아지고 연쇄 추돌로 이어질 수 있습니다. 또 약한 다리나 공사 구간처럼 **동시에 지나갈 수 있는 차량 수가 정해진 길**에서는 진입 순서와 대수를 함께 관리해야 합니다.

카오스 하이웨이는 이 두 상황을 모형으로 재현했습니다.

| 문제 | 해결 방법 |
|---|---|
| 앞차의 급정거를 늦게 알아차림 | 리더가 급제동을 무선(V2V)으로 알리고, 뒤차가 바로 제동 |
| 좁은 구간에 차량이 몰림 | 센서로 차량 수를 세고, 관제가 차량마다 정지·출발 지시 |
| 다른 작업 때문에 제동이 늦어짐 | FreeRTOS에서 제동 태스크를 주행·기록 태스크보다 높은 우선순위로 실행 |

차량은 거리 측정, 주행 판단, 모터 제어, 무선 통신, 로그 기록을 동시에 해야 합니다. 주기가 서로 다른 이 작업들 사이에서 **언제 올지 모르는 급제동을 먼저 처리**하기 위해 세 종류의 제어 보드에 모두 FreeRTOS를 적용했습니다.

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

## 부품과 연결

| 구분 | 부품 |
|---|---|
| 차량 ×3 | STM32 Nucleo-F103RB, HC-SR04 초음파 센서, L298N 모터 드라이버, DC 모터, ESP32 |
| 관제 | Zybo Z7-20, ESP32 |
| 신호등 | Arduino Uno, IR 센서 ×3, 신호등 LED |

| 연결 | 핀 | 속도 |
|---|---|---|
| Zybo ↔ Uno | JD1 → D0, JD2 ← D1 (1 kΩ + 2 kΩ 분압) | 38400 bps |
| Zybo ↔ ESP32 | JE1 → GPIO16, JE2 ← GPIO17 | 115200 bps |
| Nucleo ↔ ESP32 | D8 (PA9) → GPIO16, D2 (PA10) ← GPIO17 | 115200 bps |
| IR 센서 → Uno | D2 입구, D3 출구, D4 정지선 | - |

유선으로 연결한 장치는 GND를 공통으로 연결합니다. 회로도와 레인 사진은 [하드웨어 문서](docs/hardware.md)에 있습니다.

## 차량 주행 제어

차량 3대는 같은 펌웨어를 쓰고, V2V 설정과 통신 상태에 따라 주행 방식이 달라집니다.

| 상태 | 속도 결정 | 제동 계기 |
|---|---|---|
| 리더 | PWM 75 % | 초음파로 장애물 감지 |
| 추종차, V2V 켬 | 리더 PWM + 간격 보정 (목표 200 mm) | 리더의 `EBRAKE` 수신, 또는 초음파로 앞차 감지 |
| 추종차, V2V 끔 | PWM 75 % 고정 | 초음파로 앞차 감지 |
| 추종차, 리더 신호 끊김 | 간격 보정 (목표 400 mm), 상한 60 % | 초음파로 앞차 감지 |

추종차는 **리더의 속도는 무선으로, 바로 앞차와의 간격은 초음파로** 알아냅니다. 앞차가 200 mm보다 멀면 속도를 높이고, 가까우면 낮춥니다. 리더 신호가 500 ms 동안 오지 않으면 간격을 넓히고 속도를 낮춰 혼자 주행하며, 신호가 돌아오면 협력 주행으로 복귀합니다.

주행은 주기가 다른 세 태스크로 나눴습니다.

```mermaid
flowchart LR
    S["SensorTask · 60 ms<br/>거리 측정"] --> P["PlannerTask · 50 ms<br/>모드와 목표 PWM 결정"]
    R["RadioRxTask<br/>리더 상태 수신"] --> P
    P --> D["DriveTask · 10 ms<br/>PWM 가감속"]
    D --> M["모터"]
```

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

```c
if (b == MSG_EBRAKE && g_v2v_on) {   /* 빠른 경로: TYPE만 보고 Safety를 바로 깨움 */
    xTaskNotifyFromISR(hSafety, N_EBRAKE, eSetBits, &woken);
}
```

<sub>[`radio_stm32.c`](firmware/car/Core/Src/radio_stm32.c)의 USART1 수신 인터럽트에서 측정용 핀 제어를 뺀 부분입니다.</sub>

V2V가 켜져 있어도 각 차량의 초음파 감지는 계속 동작합니다. 무선 메시지를 놓치더라도 앞차가 150 mm 안으로 들어오면 스스로 제동합니다.

## 다리 진입 제어

Uno가 다리 위 차량 수를 세어 신호를 바꾸고, Zybo가 어느 차량을 들여보낼지 결정합니다.

```mermaid
sequenceDiagram
    participant C as 차량 3
    participant U as Uno (신호등)
    participant Z as Zybo (관제)
    Note over U: 차량 1, 2 진입, 남은 자리 0
    Note over U: 노란색, 약 1초 뒤 빨간색
    U->>Z: SIGNAL (다리 위 2대)
    Note over C: 정지선 도착
    U->>Z: STOPLINE (도착 감지)
    Z->>C: STOP
    Note over Z: 대기열에 추가
    Note over U: 차량 1이 출구 통과, 초록색
    U->>Z: SIGNAL (다리 위 1대)
    Z->>C: RESUME
    Note over C: 재출발, 입구 통과
```

**Uno — 자리 세기**

- 정원 2를 Counting Semaphore로 관리합니다. 입구를 지나면 Take, 출구를 지나면 Give합니다.
- 정지선 센서는 60 ms 이상 감지되면 도착, 500 ms 이상 감지되지 않으면 떠난 것으로 봅니다. 차량이 멈춰 있는 동안 여러 대로 세지 않기 위해서입니다.

**Zybo — 진입 허가**

주행과 다리 제어가 켜져 있고, Uno가 연결되어 있고, 신호가 초록색일 때 아래 조건을 확인합니다.

```text
(다리 위 차량 수) + (허가받았지만 아직 입구를 지나지 않은 차량 수) < 2
```

허가받은 차량이 5초 안에 입구를 지나지 않으면 예약을 취소합니다. 그 차량이 아직 정지선에 있으면 다시 `STOP`을 보냅니다.

관제 코드에서는 이 조건을 다음과 같이 확인합니다.

```c
static int allow(const View *v) {
    return v->zone && v->run && v->uno && v->sig == SIG_GREEN &&
           (int)v->cars + nPerm < BR_CAPACITY;
}
```

`STOP`과 `RESUME`에는 토큰을 넣어, 차량은 자신이 받은 `STOP`과 짝이 맞는 `RESUME`에만 출발합니다.

## 통신

유선과 무선이 같은 프레임을 사용하고, ESP32는 내용을 바꾸지 않고 전달만 합니다.

```text
[0xAA] [TYPE] [SRC] [SEQ] [LEN] [PAYLOAD 0~8] [CHK]
```

| 메시지 | 방향 | 역할 | 주기 |
|---|---|---|---|
| `BEACON` | Zybo → 차량 | 주행 여부, 스위치 설정, 신호 상태 | 100 ms |
| `LEADER` | 리더 → 추종차, Zybo | 리더의 PWM과 모드, 생존 신호 | 비콘을 받을 때마다 |
| `EBRAKE` | 리더 또는 Zybo → 차량 | 급제동 | 발생 시 3회 |
| `CAR_CMD` | Zybo → 차량 | 차량별 `STOP` / `RESUME` | 결정 시 3회, 이후 500 ms |
| `SIGNAL` | Uno → Zybo | 신호 색, 다리 위 차량 수 | 변화 시, 200 ms |
| `STOPLINE` | Uno → Zybo | 정지선 도착 수, 차량 ID | 변화 시, 200 ms |
| `HB` | Zybo → Uno | 연결 확인 | 200 ms |

급제동 메시지는 무선에서 유실될 수 있어 **같은 순번으로 3회** 보냅니다. 받는 쪽은 종류, 발신자, 순번이 같으면 중복으로 처리합니다.

### 통신이 끊기면

| 끊긴 구간 | 판단 기준 | 동작 |
|---|---|---|
| 리더 → 추종차 | 500 ms | 독립 주행 |
| 리더 → Zybo | 500 ms | 새로 출발할 수 없음 |
| Zybo → Uno | 600 ms | 신호등 황색 점멸 |
| Uno → Zybo | 600 ms | 다리 신규 진입 중단 |

## 태스크 설계

숫자가 클수록 우선순위가 높습니다. 급한 이벤트를 가장 높게, 기록처럼 늦어도 되는 작업을 가장 낮게 두었습니다.

**STM32 차량**

| 우선순위 | 태스크 | 실행 | 역할 |
|:-:|---|---|---|
| 6 | **SafetyTask** | 급제동 알림 | 모터 제동 |
| 5 | RadioRxTask | 데이터 수신 | 무선 프레임 해석 |
| 4 | DriveTask | 10 ms | PWM 가감속, 정지선 대기 |
| 3 | SensorTask | 60 ms | 초음파 거리 측정 |
| 3 | RadioTxTask | 송신 알림 | 리더 상태 송신 |
| 2 | PlannerTask | 50 ms | 주행 모드와 목표 속도 결정 |
| 1 | LoggerTask | 로그 큐 | 로그 출력 |
| 1 → 7 | BlackboxTask | 500 ms | 우선순위 시험용 CPU 부하 |

**Zybo 관제**

| 우선순위 | 태스크 | 역할 |
|:-:|---|---|
| 6 | SupervisorTask | 출발 조건, 연결 상태, 운행 관리 |
| 5 | UnoRxTask, RadioRxTask | 유선·무선 수신 |
| 4 | BridgeTask, PanelWatch | 다리 진입 판단, 버튼·스위치 감지 |
| 3 | UnoTxTask, RadioTxTask | 유선·무선 송신 |

**Arduino Uno 신호등**

| 우선순위 | 태스크 | 역할 |
|:-:|---|---|
| 3 | ZoneTask | 남은 자리 갱신, 신호 결정 |
| 2 | SlTask, LightTask | 정지선 감지, LED 제어 |
| 1 | CommTask | Zybo와 통신 |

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

## 시험 방법과 결과

| 시험 | V2V | 다리 제어 | 기록 태스크 | 결과 |
|---|:-:|:-:|:-:|---|
| 군집 주행 | 켬 | 끔 | 1 | 3대가 순서를 유지하며 주행 |
| 협력 급제동 | 켬 | - | 1 | 접촉 없이 정지 |
| 센서 제동 | **끔** | - | 1 | 간격이 줄거나 접촉하는 경우가 있음 |
| 다리 진입 | - | **켬** | 1 | 세 번째 차량이 대기 후 재출발 |
| 우선순위 변경 | 켬 | - | **7** | 제동 과정에서 접촉 |

급제동 시험은 장애물 위치, 출발 배치, 주행 설정을 같게 두고 조건 하나만 바꿔 비교했습니다.

우선순위 시험에서 BlackboxTask는 500 ms마다 약 300 ms 동안 CPU를 차지합니다. 급제동이 이 구간과 겹치면 SafetyTask가 기다려야 하므로, 제동이 늦어지는 정도는 급제동이 일어난 순간에 따라 달라집니다. 뮤텍스 때문에 생기는 고전적인 우선순위 역전이 아니라, 우선순위를 잘못 정했을 때의 결과를 일부러 재현한 시험입니다.

## 폴더 구조

```text
├── firmware/
│   ├── car/              # STM32 차량 (공통 코드, MY_ID로 구분)
│   ├── zybo/             # 관제: src(FreeRTOS 앱), vivado(하드웨어)
│   ├── uno/              # 신호등과 정지선 감지
│   ├── esp32/            # 무선 브리지, 디버그용 브리지
│   └── common/           # 공통 프레임 proto.h / proto.c
├── tools/frame_tool.py   # PC에서 프레임을 보고 보내는 시험 도구
└── docs/                 # 하드웨어, 통신, RTOS 설계
```

보드별로 올리는 방법은 [펌웨어 안내](firmware/README.md)에 있습니다. 2026-12-11 통합 단계의 코드이며, 차량 코드는 CubeMX 프로젝트와 모터·초음파 드라이버를 제외한 핵심 부분입니다.

| 핵심 코드 | 내용 |
|---|---|
| [`car_app.c`](firmware/car/Core/Src/car_app.c) | 차량 태스크 전체: 제동, 주행, 센서, 판단 |
| [`radio_stm32.c`](firmware/car/Core/Src/radio_stm32.c) | 급제동 빠른 경로, 무선 송수신 |
| [`supervisor.c`](firmware/zybo/src/supervisor.c) | 출발 조건과 패널 조작 |
| [`bridge.c`](firmware/zybo/src/bridge.c) | 다리 진입 허가와 대기열 |
| [`bridge_light.ino`](firmware/uno/bridge_light/bridge_light.ino) | 자리 세기, 정지선 상태기계, 신호등 |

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
