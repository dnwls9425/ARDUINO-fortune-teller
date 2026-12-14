# 아두이노 유리구슬 운세 측정기 UART 통신 프로토콜 명세서

## 1. 통신 기본 사양
| 항목 | 설정값 |
|---|---|
| 인터페이스 | USB-UART (Web Serial API / PC 시리얼) |
| 통신 속도 (Baud Rate) | `115200 bps` |
| 데이터 포맷 | `8N1` (8 Data bits, No Parity, 1 Stop bit) |
| 프레임 구분자 | 시작 `$`, 종료 `*`, 줄바꿈 `\n` (ASCII 문자열 기반) |

---

## 2. 상태 정의 (`SystemState`)
| 상태 코드 | 열거형 이름 | 설명 |
|---|---|---|
| `0` | `STATE_IDLE` | 대기 상태 (유리구슬 모터·네오픽셀 회전, 가변저항으로 카테고리 선택) |
| `5` | `STATE_BASELINE` | 5초간 기준 조도 평균 측정 후 상태 1로 전환 |
| `1` | `STATE_MEASURE` | 측정 중 (10초간 초음파·조도·DHT22 센서 측정) |
| `2` | `STATE_DONE` | 측정 완료 (1.5초간 결과 연산 및 `$RES` 전송) |
| `3` | `STATE_COUNTDOWN` | 결과 발표 카운트다운 (3초간 네오픽셀·부저 연출) |
| `4` | `STATE_RESULT` | 운세 확정 (서보모터 각도 이동, `$SHOW,1*` 및 등급 텍스트 출력) |

---

## 3. UNO → PC 송신 프레임 (센서값·상태·결과)

### 3.1 실시간 상태/센서 주기 전송 (`$STAT`)
- **송신 주기**: `200 ms`
- **형식**: `$STAT,<state>,<category>,<lightDelta>,<maxHumiDelta>,<fortuneGrade>*\n`

| 필드 | 타입 | 범위 / 값 | 설명 |
|---|---|---|---|
| `state` | `int` | `0 ~ 5` | 현재 `SystemState` |
| `category` | `int` | `0` / `1` / `2` | 운세 카테고리 (`0`: 애정, `1`: 금전, `2`: 건강) |
| `lightDelta` | `int` | `0 ~ 1023` | 기준 밝기와 각 조도 샘플 간 절대 차이의 평균 (얼굴 음양도) |
| `maxHumiDelta` | `float` | `0.0 ~` (소수점 1자리) | 측정 시작 대비 최대 습도 상승량 (`%`) |
| `fortuneGrade` | `int` | `0` / `1` / `2` | 산출된 운세 등급 (`0`: 흉, `1`: 길, `2`: 대길) |

- **예시**: `$STAT,1,0,498,6.4,1*`

### 3.2 측정 완료 요약 전송 (`$RES`)
- **송신 시점**: `STATE_DONE` 진입 시 1회
- **형식**: `$RES,<category>,<fortuneGrade>,<tremorSum>,<lightDelta>,<maxHumiDelta>*\n`

| 필드 | 타입 | 설명 |
|---|---|---|
| `category` | `int` | 선택된 카테고리 (`0`: 애정, `1`: 금전, `2`: 건강) |
| `fortuneGrade` | `int` | 최종 확정 등급 (`0`: 흉, `1`: 길, `2`: 대길) |
| `tremorSum` | `float` | 10초간 초음파 거리 변화량 누적합 (`cm`, 클수록 감점) |
| `lightDelta` | `int` | 기준 밝기와 각 조도 샘플 간 절대 차이의 평균 |
| `maxHumiDelta` | `float` | 최대 습도 변화량 (`%`) |

- **예시**: `$RES,2,2,4.2,505,8.7*`

### 3.3 결과 화면 전환 트리거 및 등급 문자열 (`$SHOW`, 결과 텍스트)
- **송신 시점**: `STATE_RESULT` 진입 시 `$SHOW,1*` 및 등급 문자열 출력 (`STATE_RESULT` 유지 중 `200 ms` 주기 `$STAT` 뒤에도 등급 문자열 함께 출력)
- **형식**:
  - `$SHOW,1*\n`
  - 등급별 텍스트:
    - `fortuneGrade == 0`: `BAD...\n` (흉, 서보 `165°`)
    - `fortuneGrade == 1`: `GOOD!!!\n` (길, 서보 `90°`)
    - `fortuneGrade == 2`: `EXCELLENT!!!!!\n` (대길, 서보 `15°`)

---

## 4. PC → UNO 수신 명령 (제어 프로토콜)

- **형식**: `$CMD,<명령>[,<인자>]*\n` (`processUartCommand()`에서 `$`·`*` 검증 후 처리)

| 명령 프레임 | 동작 | 비고 |
|---|---|---|
| `$CMD,START*\n` | 5초간 기준 밝기 측정 후 10초간 본 측정 | 물리 스위치(`PIN_SW`)와 동일한 측정 시작 |
| `$CMD,RESET*\n` | `STATE_IDLE` 대기 상태로 초기화 | 서보 `90°` 복귀, 모터 재가동 |
| `$CMD,FORCE,0*\n` | 강제로 `흉(0)` 결과 카운트다운(`STATE_COUNTDOWN`) 실행 | 시연·동작 검증용 |
| `$CMD,FORCE,1*\n` | 강제로 `길(1)` 결과 카운트다운(`STATE_COUNTDOWN`) 실행 | 시연·동작 검증용 |
| `$CMD,FORCE,2*\n` | 강제로 `대길(2)` 결과 카운트다운(`STATE_COUNTDOWN`) 실행 | 시연·동작 검증용 |

---

## 5. 요구사항 충족 점검 요약

1. **양방향 UART PC 연동**: [fortune_ui.html](../fortune_ui.html) (Web Serial API) ↔ [src/main.cpp](../src/main.cpp) 간 `$STAT`/`$RES`/`$SHOW` 수신 및 `$CMD,START*`/`$CMD,RESET*`/`$CMD,FORCE,*` 송신 구현 완료.
2. **입력 2종 이상 / 출력·구동장치 2종 이상**:
   - 입력(5종): 풀업 스위치(`D2`), DHT22 온습도(`D4`), HC-SR04 초음파(`D7`/`D8`), CdS 조도(`A1`), 가변저항(`A0`).
   - 출력·구동(5종): SG90 서보(`D9`), TB6612FNG DC 모터(`D5`/`D10`/`D11`), NeoPixel Ring 21구(`D6`), 수동 부저(`D3`), 카테고리 LED 3개(`A2`~`A4`) 및 릴레이(`D12`).
3. **인터럽트·타이머·PWM·ADC 중 2가지 이상 실제 기능 사용**:
   - **외부 인터럽트**: `attachInterrupt(digitalPinToInterrupt(PIN_SW), onButtonISR, FALLING)` (`INT0` 스위치 입력).
   - **ADC**: `analogRead(PIN_POT)`, `analogRead(PIN_CDS)`.
   - **타이머/PWM**: `Servo`(Timer1 50Hz PWM 서보 각도 제어), `tone()`(Timer2 주파수 구동), `millis()` 기반 비블로킹 상태 머신.
4. **기구적 완성도**: 유리구슬 내부 DC 모터·네오픽셀 장착 및 고양이 게이지 서보 지침 기구물 구성.
