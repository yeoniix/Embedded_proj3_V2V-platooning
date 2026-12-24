# 펌웨어

2026-12-11 통합 단계의 코드입니다. 이후 현장에서 조정한 값은 반영되어 있지 않을 수 있습니다.

| 폴더 | 대상 | 올리는 방법 |
|---|---|---|
| [`car/`](car) | STM32 차량 3대 | CubeIDE 프로젝트의 `Core/Inc`, `Core/Src`에 넣고 빌드. 차량마다 `MY_ID`를 1, 2, 3으로 설정 |
| [`zybo/src/`](zybo/src) | Zybo 관제 | Vitis 앱의 `src`에 넣고 빌드 (FreeRTOS BSP) |
| [`zybo/vivado/`](zybo/vivado) | Zybo 하드웨어 | `build_bd.tcl`로 블록 디자인 생성, `chaos_zybo.xdc`로 핀 지정 |
| [`uno/bridge_light/`](uno/bridge_light) | Arduino Uno | Arduino IDE, `Arduino_FreeRTOS`(feilipu) 라이브러리. **업로드할 때는 D0 선을 뽑습니다** |
| [`esp32/esp_bridge/`](esp32/esp_bridge) | ESP32 4대 | Arduino-ESP32 3.x, 보드는 `ESP32 Dev Module` |
| [`esp32/esp_bridge_dbg/`](esp32/esp_bridge_dbg) | ESP32 (문제 확인용) | `ROLE`만 바꿔 업로드. 통신 상태를 시리얼로 출력 |
| [`common/`](common) | 공통 프레임 | 모든 제어 보드가 같은 `proto.h`, `proto.c`를 사용 |

## 확인할 점

- **차량 코드는 일부만 있습니다.** CubeMX 프로젝트와 `motor`, `ultrasonic`, `radio.h`, `main` 파일이 없어 이 폴더만으로는 빌드되지 않습니다.
- `zybo/src/supervisor.c`의 `SUP_TEST`가 1이면 SW3으로 가짜 리더 신호를 만들 수 있습니다. 실제 주행에서는 0으로 바꿉니다.
