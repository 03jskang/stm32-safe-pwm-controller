# stm32-safe-pwm-controller

> **한 줄 요약:** `TIM3` 기반 `1 kHz` `ADC1+DMA` 정주기 전압 계측으로 `20 kHz` `TIM1` PWM 듀티를 실시간 제어하고, 히스테리시스 과전압 보호·버튼 모드 전환·`IWDG` 워치독 자동 복구 및 `USART2` 모니터링을 수행하는 안전 감시형 실시간 PWM 제어기입니다.

---

## 1. 프로젝트 개요
- **프로젝트명:** `stm32-safe-pwm-controller`
- **타깃 보드 / MCU:**
  - **실보드 검증:** `NUCLEO-F103RB` (`STM32F103RBTx`, LQFP64)
  - **시뮬레이션 호환:** Proteus `STM32F103C8` (LQFP48 핀맵 100% 호환 — `PC0~PC12`, `PD2` 미사용)
- **개발 환경:** VS Code + PlatformIO (`framework = stm32cube`) + STM32CubeMX

### 시스템 구성도
![STM32F103 안전 감시형 PWM 제어기 시스템 구성](<docs/시스템 구성도.png>)

---

## 2. 시스템 스펙 (클럭 및 주변장치 6종 구성)

### 2.1 클럭 설정 (`Nucleo-F103RB` 기준)
| 클럭 도메인 | 설정값 | 비고 |
| :--- | :--- | :--- |
| **HSE** | `8 MHz` (`BYPASS`) | Nucleo 온보드 ST-LINK MCO 클럭 입력 |
| **SYSCLK / HCLK** | `72 MHz` | `HSE 8 MHz × PLL 9 = 72 MHz` |
| **APB1 Peripheral / Timer** | `36 MHz` / `72 MHz` | APB1 Prescaler `/2` (타이머 클럭 `×2 = 72 MHz`) |
| **APB2 Peripheral / Timer** | `72 MHz` / `72 MHz` | APB2 Prescaler `/1` |
| **ADC Clock** | `12 MHz` | `PCLK2 72 MHz / 6 = 12 MHz` (`14 MHz` 이하 규격 준수) |
| **IWDG Clock** | `40 kHz` (`LSI`) | 독립 워치독 전용 내부 저속 오실레이터 |

### 2.2 주변장치 구성 (필수 3종 + 후보 3종 = 총 6종)

#### 필수 주변장치 (3종)
| 구분 | 주변장치 | 사용 핀 | 핵심 설정 및 타이밍 계산식 |
| :--- | :--- | :--- | :--- |
| **필수 1** | **`ADC1`** (+`TIM3` TRGO) | `PA0` (`ADC1_IN0`) | • **`TIM3` 트리거 주파수:** `72 MHz / ((71 + 1) × (999 + 1)) = 1,000 Hz` (`1 ms` 주기 `TRGO` Update Event)<br>• **`ADC1` 설정:** Continuous `Disabled`, External Trigger = `TIM3 TRGO`, Sampling Time = `55.5 Cycles`<br>• **변환 소요 시간:** `(55.5 + 12.5) / 12 MHz ≈ 5.67 µs` |
| **필수 2** | **`TIM1`** (PWM 출력) | `PA8` (`TIM1_CH1`) | • **PWM 주파수:** `72 MHz / ((0 + 1) × (3599 + 1)) = 20,000 Hz` (`20 kHz`, 주기 `50 µs`)<br>• **듀티 분해능:** `CCR = 0 ~ 3599` (`3600` 단계, Auto-reload preload `Enable`, 고급 타이머 `MOE` 활성화) |
| **필수 3** | **`USART2`** (모니터링) | `PA2`(TX), `PA3`(RX) | • **통신 규격:** Asynchronous `115200 bps`, `8N1` (ST-LINK USB VCP 직결)<br>• **보레이트 계산 (`APB1 = 36 MHz`, Oversampling 16):** `USARTDIV = 36,000,000 / (16 × 115200) = 19.53` → `DIV_Mantissa = 19`, `DIV_Fraction = round(0.53 × 16) = 8` → **`USART2->BRR = 0x138`** → 실제 `36 MHz / (16 × 19.5) ≈ 115,385 bps` (오차 `+0.16%`)<br>• **출력 주기:** `200 ms`마다 전압(`mV`), 듀티(`%`), 모드, 과전압 경고, 부팅 리셋 원인 전송 |

#### 후보 주변장치 (3종)
| 구분 | 주변장치 | 사용 핀 | 핵심 설정 및 계산식 |
| :--- | :--- | :--- | :--- |
| **후보 1** | **`DMA`** (`DMA1_Channel1`) | 내부 채널 | • **`ADC1` 연동:** `Peripheral-to-Memory`, `Circular` 모드, 데이터 폭 `Half Word`(`16-bit`), NVIC 인터럽트 활성화<br>• CPU 개입 없이 `1 kHz` 샘플 데이터를 메모리에 자동 전송 후 완료 콜백 호출 |
| **후보 2** | **`GPIO`** | `PA5`, `PB0`, `PC13` | • `PA5` (`Output`): 과전압 보호(`OVP`) 경고 표시용 녹색 LED (`LD2`)<br>• `PB0` (`Output`): `HAL_ADC_ConvCpltCallback()` 진입 시마다 토글 → **`500 Hz` 구형파** 출력 (Scope `CH2` 정주기 실측 및 `2+`/`2-` 분리 후 Logic Analyzer **`DIO 0`** 연결을 통한 `IWDG` 리셋·재기동 검증)<br>• `PC13` (`Input`): 사용자 버튼(`B1`, Active-Low), 폴링 + 디바운싱 처리 |
| **후보 3** | **`IWDG`** (독립 워치독) | 내부 모듈 | • **리셋 타임아웃 계산:** `(64 × (624 + 1)) / 40,000 Hz = 40,000 / 40,000 = 1.000 s` (`Prescaler=64`, `Reload=624`)<br>• 시스템 행(무한루프) 발생 시 약 `1.0 s` 후 하드웨어 자동 리셋 및 복구 감지 |

### 2.3 하드웨어 핀맵 (`Nucleo-F103RB` 헤더 & `AD2` 배선)
![하드웨어 핀맵 및 AD2 배선도](docs/pinmap.png)

### 2.4 시뮬레이션(`STM32F103C8`) vs 실보드(`Nucleo-F103RB`) 비교 및 한계 사유
| 비교 항목 | 실보드 (`Nucleo-F103RB`, LQFP64) | 시뮬레이션 (`Proteus STM32F103C8`, LQFP48) | 차이 및 시뮬레이션 한계 사유 |
| :--- | :--- | :--- | :--- |
| **클럭 소스** | `HSE 8 MHz (BYPASS)` × `PLL 9` = `72 MHz` | `OSC Frequency = 72MHz`, `Clock Scale = Off` | Proteus Cortex-M3 모델은 PLL 체배 후 최종 코어 클럭을 속성으로 직접 지정 |
| **버튼 입력 핀** | **`PC13`** (온보드 `B1` 파란 버튼, Active-Low) | **`PB1`** (`SW1` 푸시버튼 + `10kΩ` 풀업, Active-Low) | Proteus `C8` 모델의 백업 도메인 핀(`PC13_RTC`) 디지털 입력 미지원 한계로 인해 `PB1`로 매핑 (실보드 구동으로 `PC13` 동작 검증) |
| **필수/후보 핀** | `PA0`, `PA2/PA3`, `PA5`, `PA8`, `PB0` | `PA0`, `PA2/PA3`, `PA5`, `PA8`, `PB0` 동일 | 설계 단계부터 `48핀` 미존재 핀(`PC0~PC12`, `PD2`)을 배제하여 100% 호환 |
| **워치독(`IWDG`)** | 하드웨어 `LSI 40 kHz` 기반 `1.0 s` 리셋 및 `IWDGRSTF` 복구 감지 | 시뮬레이터 VSM `LSI`/`IWDG` 리셋 미지원 | Proteus `STM32F103C8` VSM 모델이 내부 `LSI` 기반 `IWDG` 하드웨어 리셋을 에뮬레이션하지 않음 → 실보드(`Nucleo-F103RB`) 및 AD2·시리얼 로그로 최종 입증 |

---

## 3. 입력 → 출력 동작 요약

| 입력 조건 / 이벤트 | 내부 처리 로직 (정수 연산 기반) | 출력 반응 (`PWM` / `GPIO` / `UART`) |
| :--- | :--- | :--- |
| **아날로그 전압 인가**<br>(`PA0`, `0 ~ 3300 mV`) | • `TIM3 TRGO`(`1 kHz`)마다 `ADC1+DMA` 변환 완료 콜백 실행<br>• `voltage_mv = (adc_raw * 3300UL) / 4095UL` | • **`PB0`:** `1 ms`마다 반전하여 **`500 Hz` 구형파** 출력<br>• **`PA8` (`AUTO` 모드):** 입력 전압에 비례해 `20 kHz` PWM 듀티(`CCR 0~3599`) 실시간 제어 |
| **과전압 발생 / 해제**<br>(히스테리시스 적용) | • **진입:** `voltage_mv > 2800 mV` 시 `OVP` 활성화<br>• **해제:** `voltage_mv < 2700 mV` 시 `OVP` 해제 (`2700~2800 mV` 구간 상태 유지) | • **`PA5` (`LD2`):** 과전압 시 **점등(ON)**, 해제 시 **소등(OFF)**<br>• **`PA8` (`TIM1_CH1`):** PWM 듀티 상한 **`80.0%` (`CCR <= 2880`)** 강제 제한<br>• **`USART2`:** `OVP=WARN(80%)` 상태 출력 |
| **버튼 짧게 누름**<br>(`PC13` / Proteus `PB1`, `< 1.5 s`) | • `10 ms` 디바운싱 후 릴리즈 시점 감지<br>• 제어 모드 토글 (`AUTO` ↔ `MANUAL`) | • **`MANUAL` 모드:** 입력 전압과 무관하게 **`50.0%` 고정 듀티 (`CCR = 1800`)** 출력<br>• **`AUTO` 모드:** 즉시 ADC 추종 제어 복귀 및 `USART2` 모드 변경 알림 |
| **버튼 길게 누름**<br>(`PC13` / Proteus `PB1`, `>= 1.5 s`) | • 의도적 무한루프(`while(1)`) 진입으로 메인 루프의 `HAL_IWDG_Refresh()` 중단 | • 약 **`1.0 s` 경과 후 `IWDG` 하드웨어 리셋** 발생<br>• 재부팅 직후 `RCC_FLAG_IWDGRST` 감지 → `USART2`로 **`[RECOVERY] IWDG Reset Detected`** 출력 후 정상 제어 자동 복귀 |

---

## 4. 시연 동영상 (YouTube) & 실측 검증 요약
- **시연 영상 링크:** https://youtu.be/RBsNL2ymDe8
- **공개 방식:** 비공개+공유 (제출 안내에 따른 지정 계정 공유 — Proteus 시뮬레이션 + 실보드 AD2 실측 통합 시연)
- **주요 시연 항목:**
  1. `PB0`(`A3`) `500 Hz` 구형파(`1 kHz` ADC+DMA 샘플링 검증) 및 `PA8`(`D7`) `20 kHz` 가변 PWM 파형 측정 (AD2 Scope)
  2. `2.8 V` 초과 과전압 인가 시 `PA5` LED 점등 + 듀티 `80%` 제한 및 `2.7 V` 미만 복귀 히스테리시스 확인
  3. `PC13`(`B1`) 버튼 단타(`AUTO` ↔ `MANUAL` 50% 고정 전환) 및 `1.5 s` 장타 시 `IWDG` 자동 리셋·복구 메시지 확인
  4. **AD2 Logic Analyzer (`DIO 0` → `A3/PB0`, `2+`/`2-` 제거 구성)** 를 활용한 디지털 토글 스트림 및 `IWDG` 리셋 후 자동 복구 동작 계측

### 계산값 vs Proteus vs 실보드(AD2) 검증 요약
| 검증 항목 | 이론 계산값 | Proteus (`STM32F103C8`) | 실보드 + AD2 (`NUCLEO-F103RB`) | 판정 |
| :--- | :--- | :--- | :--- | :---: |
| **TIM1 PWM 주파수 (`PA8`)** | `20.000 kHz` (`50.00 µs`) | `20.00 kHz` (`50 µs` 파형 일치) | `20.000 kHz` (`19.997~20.000 kHz`) | `0.00%` (합격) |
| **ADC+DMA 주기 (`PB0`)** | `1,000.00 Hz` (`PB0 500.00 Hz`) | `1,000 Hz` (`PB0 500 Hz` 구형파) | `999.96~1,000.00 Hz` (`PB0 499.98~500.00 Hz`) | `-0.004%` (합격) |
| **AUTO 비례 제어 (`1.65 V` / `1.748 V`)** | `50.0%` (`CCR=1800`) / `52.9%` | `1748 mV → 52.9%` (`CCR=1907`) | `1664 mV → 50.386%` (`CCR=1814`) | `+0.38%p` (합격) |
| **OVP 진입·80% 제한 (`>2.8 V`)** | `Duty ≤ 80.000%` (`CCR=2880`) | `2904 mV → 80.0%` (`D1` 점등) | `2911 mV → 79.998%` (`LD2` 점등) | `-0.002%p` (합격) |
| **OVP 히스테리시스 유지·해제** | `2.7~2.8 V` 유지 / `<2.7 V` 해제 | `2739 mV` 유지 → `2673 mV` 복귀 | `2.91→2.61 V` 해제 (`79.137%` 복귀) | 동작 일치 (합격) |
| **버튼 단타 (`MANUAL 50%`)** | `50.000%` (`CCR=1800`) | `PB1(SW1)` → `50.0%` (`CCR=1800`) | `PC13(B1)` → `49.997%` (`CCR=1800`) | `-0.003%p` (합격) |
| **버튼 장타 (`≥1.5 s`) & `IWDG`** | `1.5 s` 후 `1.000 s` 뒤 자동 리셋 | 시뮬레이터 VSM LSI/IWDG 미지원 | `[FAULT]` → 약 `1.0 s` 후 `[RECOVERY] Rst=IWDG` | 실보드 완벽 검증 |

---

## 5. 빌드 및 업로드 방법 (PlatformIO)

본 프로젝트는 `platformio.ini`에 **실보드용(`nucleo_f103rb`, 기본 타깃)** 과 **Proteus 시뮬레이션용(`proteus_f103c8`)** 두 환경을 분리해 구성했습니다.

| 환경 (`-e`) | 대상 MCU / 보드 | 용도 및 생성 경로 |
| :--- | :--- | :--- |
| **`nucleo_f103rb`** *(기본값)* | `STM32F103RB` (LQFP64, 128 KB Flash) | 실보드 업로드용 — `.pio/build/nucleo_f103rb/firmware.{elf,hex}` |
| **`proteus_f103c8`** | `STM32F103C8` (LQFP48, 64 KB Flash, `-DPROTEUS_SIM`) | Proteus 시뮬레이션용 — `.pio/build/proteus_f103c8/firmware.{elf,hex}` |

```bash
# 1) 실보드(Nucleo-F103RB) 빌드 및 업로드 (기본 환경)
pio run -e nucleo_f103rb
pio run -e nucleo_f103rb -t upload
pio device monitor -b 115200

# 2) Proteus 시뮬레이션용(STM32F103C8) ELF/HEX 이미지 생성 (시뮬레이션 실행 전 필수)
pio run -e proteus_f103c8
```
> **Proteus 실행 시 주의:** `.pio/` 빌드 산출물은 `.gitignore`로 제외되어 있으며, VS Code 기본 빌드(`Build`)는 `default_envs = nucleo_f103rb`만 빌드합니다. `Embedded_task.pdsprj`는 `.pio\build\proteus_f103c8\firmware.hex`를 참조하므로 **Proteus 실행 전 반드시 `pio run -e proteus_f103c8`을 실행**하거나, VS Code 명령 팔레트(`Ctrl+Shift+P`)에서 `PlatformIO: Toggle between Multi Environment Project Tasks` (또는 `Pick Project Environment`)로 `proteus_f103c8` 환경을 선택해 빌드해 주세요.
- 상세 회로 연결 및 계측 절차는 [`docs/TESTING_GUIDE.md`](docs/TESTING_GUIDE.md)를 참고하세요.
