# CubeMX 보완, Proteus 시뮬레이션 및 WaveForms(AD2) 실측 가이드

본 문서는 `stm32-safe-pwm-controller` 프로젝트를 **STM32CubeMX**에서 정합성 있게 유지하고, **Proteus 8 (`STM32F103C8`)** 시뮬레이션과 **Digilent Analog Discovery 2 (WaveForms)** 실보드 계측을 수행하는 단계별 절차를 안내합니다.

---

## 1. STM32CubeMX (`.ioc`) GUI 보완 안내

현재 `Core/Src/main.c`의 `USER CODE` 블록에 방어 초기화 코드가 반영되어 있어 **즉시 빌드·동작 가능**하지만, `.ioc` 설계 파일과 코드의 100% 일치를 위해 CubeMX GUI에서 아래 3가지를 설정한 뒤 **`GENERATE CODE`**를 눌러주시는 것을 권장합니다.

1. **`ADC1` 외부 트리거 소스 변경 (필수 확인)**
   - 경로: `Pinout & Configuration` → `Analog` → `ADC1` → `Parameter Settings` → `ADC_Regular_ConversionMode`
   - `External Trigger Conversion Source`: `Regular Conversion launched by software` → **`Timer 3 Trigger Out event`** 로 변경
   - 확인: `Continuous Conversion Mode` = `Disabled`, `Rank 1 Sampling Time` = `55.5 Cycles`
2. **`PB0` 핀 추가 (`1 kHz` ADC 콜백 토글 검증용)**
   - 경로: `Pinout view`에서 **`PB0`** 핀 좌클릭 → **`GPIO_Output`** 선택
   - (선택) `System Core` → `GPIO` → `PB0` 선택 → `Maximum output speed` = `High`, `User Label` = `ADC_DBG`
3. **`PC13` 버튼 입력 모드 정리 (폴링 방식 통일)**
   - 경로: `Pinout view`에서 **`PC13`** 핀 좌클릭 → **`GPIO_Input`** 선택 (기존 `GPIO_EXTI13` 대체)
   - `System Core` → `GPIO` → `PC13` 선택 → `GPIO Pull-up/Pull-down` = `Pull-up`, `User Label` = `B1`
4. 우측 상단 **`GENERATE CODE`** 클릭 (`Keep User Code when re-generating` 옵션 체크 유지).

---

## 2. Proteus 8 (`STM32F103C8`) 시뮬레이션 테스트 방법

### 2.1 시뮬레이션용 HEX / ELF 빌드 (`proteus_f103c8` 환경 지정 필수)
기본 빌드(`pio run` / VS Code `Build`)는 실보드용 `nucleo_f103rb`만 빌드합니다. Proteus 회로(`Embedded_task.pdsprj`)는 **`STM32F103C8`** 전용 환경의 `.pio/build/proteus_f103c8/firmware.elf`를 참조하므로, 터미널에서 아래 명령을 실행하거나 VS Code에서 `PlatformIO: Toggle between Multi Environment Project Tasks` → `proteus_f103c8` → `Build`를 실행해 `firmware.elf`와 `firmware.hex`를 생성합니다.
```bash
pio run -e proteus_f103c8
```
> **팁:** `platformio.ini`에 `-gdwarf-4` 및 자동 `.hex` 생성 스크립트(`scripts/gen_hex.py`)가 적용되어 있어 `firmware.elf`와 `firmware.hex`가 함께 생성됩니다. Proteus 버전에 따라 ELF 경고가 뜰 경우 `U1`의 `Program File`을 같은 폴더의 **`firmware.hex`** 로 지정해도 동일하게 동작합니다.

### 2.2 Proteus 회로 구성 부품 및 핀 배선표
Proteus에서 **`STM32F103C8`** (또는 `STM32F103R6`) 소자를 배치하고 아래와 같이 배선합니다.

| 기능 | MCU 핀 | Proteus 연결 부품 (Library / Instrument) | 설정 및 주의사항 |
| :--- | :--- | :--- | :--- |
| **MCU 클럭 설정** | `U1` (`STM32F103C8`) | 컴포넌트 속성 (`Edit Component`) | **중요:** Proteus `STM32F103C8` 모델은 PLL 체배 후 코어 클럭을 직접 입력받으므로 **`OSC Frequency = 72MHz`**, **`Clock Scale = Off`** 로 설정해야 `115200 bps` UART가 정상 출력됩니다. |
| **아날로그 전압 입력** | `PA0` (`ADC1_IN0`) | **`POT-HG`** (가변저항, `10k`) + **`DC Voltmeter`** | 가변저항 양단을 `+3.3V` Power 터미널과 `GND`에 연결하고, 가운데 탭(Wiper)을 `PA0`에 연결합니다. |
| **20 kHz PWM 파형 관측** | `PA8` (`TIM1_CH1`) | Virtual Instruments → **`OSCILLOSCOPE` (`CH A`)** | 주기 `50 µs` (`20 kHz`), 가변저항 조작 시 듀티 `0% ~ 99.9%` 변화 확인 |
| **1 kHz ADC 토글 관측** | `PB0` | Virtual Instruments → **`OSCILLOSCOPE` (`CH B`)** | `1 ms`마다 반전되는 **`500 Hz` 구형파** (`주기 2.0 ms`, High `1 ms` / Low `1 ms`) 확인 |
| **과전압 경고 LED** | `PA5` | **`LED-GREEN`** + 직렬 저항 **`220Ω ~ 330Ω`** → `GND` | `PA0 > 2.80 V` 시 점등, `< 2.70 V` 시 소등 |
| **모드/리셋 버튼** | `PB1` (`PC13` 미러) | **`BUTTON`(`SW1`)** → `GND` (+ `10kΩ` 풀업 저항 → `+3.3V`) | Proteus `PC13_RTC` 디지털 입력 미지원 한계로 `PB1`에 연결, 풀업 저항은 **`Primitive = Digital`** 로 설정 (Active-Low) |
| **UART 상태 모니터** | `PA2` (`USART2_TX`) | Virtual Instruments → **`VIRTUAL TERMINAL` (`RXD`)** | Virtual Terminal 속성: **`Baud Rate = 115200`**, `8 Data Bits`, `No Parity`, `1 Stop Bit` (`PA2` → 터미널 `RXD` 연결) |
| **아날로그 기준전압** | `VDDA` / `VSSA` | `Design` → `Configure Power Rails` | `VDDA`가 `+3.3V`, `VSSA`가 `GND`에 연결되어 있는지 반드시 확인 (미연결 시 ADC가 `0` 또는 `4095`로 고정됨) |

### 2.3 Proteus 시나리오별 점검 체크리스트
1. **초기 부팅:** Virtual Terminal에 `[BOOT] Safe PWM Controller Ready (Normal Reset)` 출력 후 `200 ms` 간격으로 `[STAT]` 라인이 출력되는지 확인합니다.
2. **오실로스코프 타임베이스 설정:**
   - **`CH A` (`PA8`, `20 kHz` PWM):** Horizontal Timebase를 **`10 µs/div` ~ `20 µs/div`** 로 설정하면 `50 µs` 주기의 깔끔한 PWM 듀티 변화를 볼 수 있습니다.
   - **`CH B` (`PB0`, `500 Hz` 토글):** Horizontal Timebase를 **`500 µs/div`** 로 설정하면 `1 ms`마다 반전되는 `500 Hz` 구형파를 확인할 수 있습니다.
3. **과전압 보호(OVP) 테스트:** `POT-HG`를 올려 `PA0` 전압을 **`2.85 V` 이상**으로 올리면 `PA5` LED가 켜지고, PWM 듀티가 **`80.0%` (`CCR=2880`, High 폭 `40 µs`)** 이상 올라가지 않고 클램핑되는지 확인합니다. 이후 `2.75 V`에서는 경고 유지(히스테리시스), **`2.65 V` 이하**로 내렸을 때 해제되는지 확인합니다.
4. **버튼 모드 전환 및 워치독 복구:**
   - `BUTTON`을 짧게 클릭하면 `Mode=MANUAL`, `Duty=50.0% (CCR=1800)`으로 고정되고, 다시 클릭하면 `Mode=AUTO`로 복귀합니다.
   - `BUTTON` 옆의 래치 아이콘을 누르거나 `1.5초 이상` 누르고 있으면 `[FAULT] Button held >=1.5s...` 출력 후 약 `1초` 뒤 리셋되어 `[RECOVERY] IWDG Reset Detected`와 `Rst=IWDG`가 출력됩니다. *(참고: Proteus 시뮬레이션 CPU 부하로 인해 Virtual Time 기준 약 `1.0 s` 동안 기다려야 하며, 화면 하단 시뮬레이션 경과 시간 `ANIMATING` 타임스탬프로 정확히 `1.0 s`를 확인하세요.)*

---

## 3. Digilent Analog Discovery 2 (WaveForms) 실보드 테스트 방법

### 3.1 하드웨어 배선 전 필수 안전 수칙
> **경고 (과전압 인가 절대 주의):** STM32 아날로그 입력 핀(`PA0`)은 **5V Tolerant 핀이 아닙니다!** AD2 파형발생기(`W1`) 출력이 음전압(`< 0 V`)이나 `> 3.3 V`로 나가지 않도록 **반드시 먼저 WaveForms에서 파형 범위를 설정한 뒤 점퍼선을 연결**하거나 직렬 보호 저항(`1 kΩ`)을 거쳐 연결하세요.

### 3.2 Nucleo-F103RB ↔ Analog Discovery 2 핀 연결표

| AD2 핀 이름 (선 색상) | Nucleo-F103RB 핀 (Arduino / Morpho 헤더) | 역할 |
| :--- | :--- | :--- |
| **`GND`** (검은색 화살표 `⏚`, 2개 이상 권장) | **`GND`** (`CN6 Pin 6/7` 또는 `CN7 Pin 20/22`) | **공통 접지 필수 연결** |
| **`W1`** (노란색, Wavegen 1) | **`PA0`** (Arduino **`A0`**, `CN8 Pin 1`) | `0.0 V ~ 3.3 V` 모의 센서 전압 인가 |
| **`1+`** (주황색, Scope CH1+) | **`PA8`** (Arduino **`D7`**, `CN9 Pin 8`) | `20 kHz` PWM 출력 파형 및 듀티 측정 |
| **`1-`** (주황/흰 줄무늬, Scope CH1-) | **`GND`** | 차동 오실로스코프 기준 접지 |
| **`2+`** (파란색, Scope CH2+) | **`PB0`** (Arduino **`A3`**, `CN8 Pin 4`) | `1 kHz` ADC 콜백 토글(`500 Hz` 구형파) Scope 측정 |
| **`2-`** (파란/흰 줄무늬, Scope CH2-) | **`GND`** | 차동 오실로스코프 기준 접지 |
| **`DIO 0`** (분홍색, Logic Analyzer) | **`PB0`** (Arduino **`A3`**, **`2+`/`2-` 제거 후 연결**) | 로직 분석기 기반 `500 Hz` 디지털 파형 및 **`IWDG` 리셋 복구** 계측 |
| *(USB 케이블)* | Nucleo Mini-USB (`CN1` ST-LINK) | 전원 공급 + 플래시 업로드 + `115200 bps` UART VCP 모니터 |

*(온보드 녹색 LED `LD2`(`PA5`)와 파란색 버튼 `B1`(`PC13`)은 Nucleo 보드에 이미 내장되어 있어 별도 배선이 필요 없습니다.)*

### 3.3 WaveForms 소프트웨어 계측 설정 (단계별)

#### Step 1: `Wavegen` (`W1` — 아날로그 입력 신호 생성)
1. **정적 전압별 테스트 (`DC` 모드):**
   - `Type`: **`DC`** 선택
   - `Offset`: `0 V` → `1.65 V` (`50%`) → `2.90 V` (`OVP 진입`) → `2.75 V` (`히스테리시스 유지`) → `2.60 V` (`OVP 해제`) 순으로 변경하며 UART 출력값(`mV`), `LD2` LED, Scope 듀티를 대조합니다.
2. **동적 실시간 추종 및 80% 클램핑 테스트 (`Triangle` / `Sine` 모드):**
   - `Type`: **`Triangle`** (삼각파), `Frequency`: **`1 Hz` ~ `5 Hz`**
   - **`Amplitude`: `1.60 V`**, **`Offset`: `1.65 V`** → 출력 전압 범위 **`0.05 V ~ 3.25 V`** (`0 ~ 3.3 V` 안전 범위 엄수!)
   - `Run` 클릭 시 PWM 듀티가 삼각파를 따라 부드럽게 증감하다가 `2.80 V`를 넘는 상단 구간에서 **`80%`로 평평하게 제한**되고 `LD2`가 깜빡이는 모습을 한눈에 시연할 수 있습니다.

#### Step 2: `Scope` (`CH1: PA8 PWM`, `CH2: PB0 500 Hz`)
1. **기본 수직축 설정:**
   - `Channel 1 (PA8)` & `Channel 2 (PB0)`: `Offset = 1.65 V`, `Range = 1 V/div`
2. **측정 항목 추가 (`View` → `Measurements` → `Add` → `Defined Measurement`):**
   - `Channel 1` → `Horizontal` → **`Frequency`** (기대값: **`20.00 kHz`**)
   - `Channel 1` → `Horizontal` → **`PosDuty`** (기대값: `0.0% ~ 80.0%` / `MANUAL` 시 **`50.0%`**)
   - `Channel 2` → `Horizontal` → **`Frequency`** (기대값: **`500.0 Hz`** → `1 ms`마다 토글 = **`1 kHz` 샘플링 입증**)
3. **권장 Timebase 2가지 캡처 (보고서 및 시연 영상용):**
   - **화면 A (`20 kHz` PWM 정밀 확인):** `Time Position = 0 s`, `Base = 20 µs/div`, `Trigger = Normal, Channel 1, Rising, 1.65 V` → `50 µs` 주기와 `PosDuty` 수치 캡처
   - **화면 B (`1 kHz` ADC 토글 확인):** `Base = 500 µs/div`, `Trigger = Normal, Channel 2, Rising, 1.65 V` → `CH2` `500.0 Hz` 구형파와 `CH1` `20 kHz` PWM 열을 동시에 캡처

#### Step 3: 시리얼 모니터 동시 확인 (VS Code / PuTTY / Tera Term)
- 포트 설정: STMicroelectronics STLink Virtual COM Port, **`115200 bps`**, `8N1`
- VS Code 터미널 명령: `pio device monitor -b 115200`
- 파란색 **`B1` 버튼(`PC13`)** 테스트:
  - **짧게 클릭:** `[MODE] Switched to MANUAL (50.0% Fixed, CCR=1800)` 출력 + Scope `CH1 PosDuty = 50.0%` 고정 확인 → 재클릭 시 `AUTO` 복귀
  - **`1.5초 이상` 길게 누름:** `[FAULT] Button held >=1.5s...` 출력 후 약 `1.0초` 정지 뒤 자동 재부팅되며 **`[RECOVERY] IWDG Reset Detected`** 및 상태줄 `Rst=IWDG` 표시 확인

#### Step 4: `Logic` (로직 분석기) 기반 `IWDG` 리셋 기능 검증 (`DIO 0` 연결)
1. **배선 전환:**
   - Nucleo **`A3`(`PB0`)** 핀과 `GND`에 연결되어 있던 Scope CH2 선(**`2+` 파란선 및 `2-` 파란+흰 줄무늬선**)을 제거합니다.
   - 그 자리에 AD2 디지털 입출력 **`DIO 0` (분홍색 단색선)** 을 Nucleo **`A3`(`PB0`)** 핀에 연결합니다 (`GND` 검은색 공통 접지선은 그대로 유지).
2. **WaveForms `Logic` 탭 설정 (16K 샘플 버퍼 고려):**
   - 좌측 메뉴에서 **`Logic`** 탭 열기 → `Click to Add Channels` (`+`) → **`Signal`** → **`DIO 0`** 추가.
   - AD2 로직 분석기는 채널당 버퍼가 최대 `16K` 샘플이므로, 약 `1.0 s`의 `IWDG` 타임아웃 및 재부팅 전후 긴 구간을 한 화면에 포착하기 위해 샘플링 속도(`Rate`)를 낮춰 설정합니다 (예: `5 kHz ~ 20 kHz` 대역 또는 `Record` 모드 활용).
3. **`IWDG` 리셋 및 자동 복구 파형 관측:**
   - `Logic` 실행 상태에서 보드의 파란색 **`B1`(`PC13`) 버튼을 `1.5초 이상` 길게 누름** → `IWDG` 하드웨어 리셋이 발생하는 순간 `DIO 0`(`PB0`)의 `500 Hz` 토글 신호가 리셋·재초기화 구간 동안 일시 정지되었다가, 재부팅 완료 즉시 `500 Hz` 정주기 토글로 자동 복구되는 파형과 시리얼 모니터의 `[RECOVERY] IWDG Reset Detected` 출력을 교차 검증합니다.
