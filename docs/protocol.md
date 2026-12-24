# 통신 규격

[← README](../README.md)

## 프레임

유선과 무선이 같은 형식을 사용합니다. 전체 길이는 최대 14바이트입니다.

```text
[0xAA] [TYPE] [SRC] [SEQ] [LEN] [PAYLOAD 0~8] [CHK]
```

- **CHK:** TYPE부터 PAYLOAD 끝까지 XOR
- **SRC:** Zybo 0, 차량 1~3, Uno 4, PC 시험 도구 9
- 연속으로 받은 프레임의 TYPE, SRC, SEQ가 같으면 중복으로 처리합니다.

## 메시지

| TYPE | 이름 | 방향 | 내용과 시점 |
|---|---|---|---|
| `0x01` | BEACON | Zybo → 차량 | 제어 플래그와 신호 상태, 100 ms마다 및 상태 갱신 시 |
| `0x02` | LEADER | 리더 → Zybo·추종차 | 리더 PWM과 모드, 유효한 비콘 수신 직후 |
| `0x0F` | HB | Zybo → Uno | 연결 감시, 200 ms마다 |
| `0x20` | EBRAKE | Zybo 또는 리더 → 차량 | 급제동 원인, 같은 순번으로 3회 |
| `0x21` | CAR_CMD | Zybo → 차량 | 대상 ID, STOP/RESUME, 토큰 |
| `0x50` | SIGNAL | Uno → Zybo | 신호 상태와 다리 위 차량 수, 변화 시 및 200 ms마다 |
| `0x51` | ZONE_CMD | Zybo → Uno | 다리 모드 활성화·비활성화·초기화 |
| `0x52` | ALL_RED | Zybo → Uno | 전체 적색 요청 |
| `0x53` | STOPLINE | Uno → Zybo | 리셋 세대, 도착 수, 정지선 차량 ID, 입구 통과 수, 상태, 변화 시 및 200 ms마다 |

STOP과 RESUME은 결정할 때 3회 보내고, 필요한 동안 500 ms마다 다시 보냅니다.

## 통신이 끊겼을 때

| 감시 위치 | 기준 | 동작 | 복구 |
|---|---|---|---|
| 추종차 | LEADER 500 ms 미수신 | 독립 주행: 목표 간격 400 mm, PWM 상한 60 % | LEADER를 다시 받으면 협력 주행 |
| Zybo | LEADER 500 ms 미수신 | 새 출발 불가 | LEADER 재수신 |
| Uno | HB 600 ms 미수신 | 황색 점멸 | HB 재수신 후 신호 재판정 |
| Zybo | SIGNAL 600 ms 미수신 | 다리 신규 진입 중단 | SIGNAL 재수신 후 조건 재확인 |
