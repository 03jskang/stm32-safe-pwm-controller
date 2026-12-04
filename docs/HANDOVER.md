# 프로젝트 인수인계서 (Cross-PC Handover Guide)

- **프로젝트명:** `stm32-safe-pwm-controller` (서버/PC 무인 관제용 안전 감시형 스마트 쿨링팬 PWM 제어기)
- **타깃 환경:** 실보드 `NUCLEO-F103RB` (`STM32F103RBTx`) / 시뮬레이션 Proteus 8 (`STM32F103C8`)
- **문서 목적:** 다른 PC로 워크스페이스를 이전하여 시뮬레이션·실보드(AD2) 검증, 시연 영상 촬영 및 최종 제출을 이어서 진행하기 위한 인수인계 문서입니다.

---

## 1. 현재 진행 현황 요약

### 완료된 작업
1. **펌웨어 전 기능 구현 완료 (`Core/Src/main.c`, `Core/Inc/main.h`, `Core/Src/stm32f1xx_hal_msp.c`)**
   - 모든 코드는 `/* USER CODE BEGIN ... */` ~ `/* USER CODE END ... */` 내부에만 작성됨 (`float` 미사용 100% 정수 연산).
   - **클럭:** `HSE 8 MHz (BYPASS) × PLL 9 = 72 MHz`, `ADC 12 MHz (/6)`, `LSI 40 kHz`.
   - **1단계:** `TIM1_CH1`(`PA8`) `20 kHz` PWM (`PSC=0, ARR=3599, MOE 활성화`), `IWDG` 약 `1.0 s` 주기적 갱신, `USART2`(`PA2/PA3`, `115200 bps`) `200 ms` 주기 상태 출력.
   - **2단계:** `TIM3 TRGO`(`1 kHz`) + `ADC1`(`PA0`) Circular `DMA1_Channel1` 연동, 완료 콜백마다 `PB0` 토글(`500.0 Hz` 구형파 출력) 및 실시간 듀티 추종.
   - **3단계:** 과전압 보호 히스테리시스(`> 2800 mV` 진입 시 `PA5` 점등 + 듀티 상한 `80.0%` / `CCR<=2880` 제한, `< 2700 mV` 해제), 버튼 단타(`AUTO` ↔ `MANUAL 50%`), `1.5 s` 이상 장타(무한루프 진입 → `IWDG` 자동 리셋 및 부팅 시 `[RECOVERY] IWDG Reset Detected` 출력).
2. **빌드 및 보안 설정 완료 (`platformio.ini`, `scripts/gen_hex.py`, `.gitignore`)**
   - 빌드 시 `.pio/build/nucleo_f103rb/firmware.hex`가 자동 생성되도록 후처리 스크립트 연동 완료.
   - `.gitignore` 필수 제외 항목(`.claude/`, `.pio/`, `.vscode/`, `Debug/`, `Release/`, `*.elf`, `*.o`, `*.pdf` 등) 반영 완료.
3. **Proteus 시뮬레이션 패치 완료 (`Embedded_task.pdsprj`)**
   - 불필요한 Arduino 템플릿 제거, `U1` 클럭 `OSC=72MHz` 및 `Clock Scale=Off` 고정, `PWRRAILS.DAT` `3.3V` 전원 레일(`LF` 포맷) 바인딩 복구, `PB1` 버튼 입력 미러링 반영 완료.
4. **제출 문서 및 핀맵 이미지 완료 (`README.md`, `docs/TESTING_GUIDE.md`, `docs/pinmap.png`)**
5. **실보드 AD2 오실로스코프 및 로직 분석기(`DIO 0` → `A3/PB0`, `2+`/`2-` 제거 후 `IWDG` 리셋 검증) 테스트 영상 촬영 완료**

### 다른 PC에서 이어서 진행할 남은 작업
- [ ] **1)** 새 PC에서 PlatformIO 최초 1회 빌드(`pio run`) 후 **Proteus 버튼(단타/장타) 동작 확인 및 화면 촬영/캡처**
- [ ] **2)** 촬영된 실보드(Scope + Logic Analyzer `IWDG` 검증) 영상과 Proteus 시뮬레이션 영상을 합쳐 **5분 이내 시연 동영상 편집/완성**
- [ ] **3)** *(선택 권장)* STM32CubeMX GUI에서 `.ioc` 3개 설정 동기화 후 `GENERATE CODE` (아래 4절 참고)
- [ ] **4)** **YouTube 업로드(`전체 공개` 또는 `비공개+공유`) → `README.md` 4번 섹션에 링크 기재**
- [ ] **5)** 최종 보고서 PDF 작성(사이버캠퍼스 제출용 — GitHub에는 PDF 업로드 금지!) 및 최종 태그 **`v1.0-final`** 푸시 *(마감: 12월 13일 23:59)*

---

## 2. 다른 PC에서 열자마자 실행할 최초 세팅 순서 (필수!)

> **가장 중요한 주의사항:** `.gitignore` 보안 규칙으로 인해 `.pio/` 폴더와 빌드된 `*.hex` 파일은 Git 저장소에 포함되지 않습니다. 따라서 **다른 PC에서 클론(또는 복사)한 직후 반드시 아래 1번 빌드를 먼저 실행해야 Proteus가 `firmware.hex`를 찾을 수 있습니다.**

1. **필수 설치 프로그램 확인**
   - VS Code + **PlatformIO IDE** 확장 프로그램
   - **ST-LINK USB Driver** (실보드 연결 및 가상 COM 포트 인식용)
   - **Digilent WaveForms** (AD2 계측용) / **Proteus 8.17 이상** (시뮬레이션용)
2. **최초 1회 펌웨어 빌드 (`firmware.hex` 생성)**
   - VS Code로 프로젝트 폴더를 열고 PlatformIO 초기 로딩이 끝나면 하단 바의 **체크 아이콘(`✓` Build)** 을 클릭하거나 터미널에 아래 명령을 실행합니다:
     ```bash
     pio run -e nucleo_f103rb
     ```
   - 빌드가 끝나면 `.pio/build/nucleo_f103rb/firmware.hex` 파일이 자동 생성됩니다.
3. **시리얼 모니터 포트 `Auto` 확인 (실보드 연결 시)**
   - `Ctrl + Shift + P` → `PlatformIO: Set upload/monitor/test port` → **`Auto`** 선택
   - 실보드 업로드 및 시리얼 모니터 실행:
     ```bash
     pio run -e nucleo_f103rb -t upload
     pio device monitor -b 115200
     ```
4. **Proteus 실행**
   - 빌드가 완료된 상태에서 `Embedded_task.pdsprj`를 더블클릭해 열고 좌측 하단 **Play(`▶`)** 를 클릭합니다.

---

## 3. 핵심 트러블슈팅 이력 및 유지해야 할 설계 포인트

다른 PC에서 코드를 수정하거나 다른 AI 도구를 사용할 때 아래 사항을 임의로 되돌리면 오류가 재발하므로 반드시 유지하세요.

1. **Proteus 버튼 미러 핀 (`PB1` + `PC13` 병렬 입력):**
   - **이유:** Proteus의 `STM32F103C8` 모델(`CM3_STM32F103C8.MDF`)은 백업 도메인 핀인 `PC13_RTC`의 외부 디지털 입력 변화를 `GPIOC->IDR`에 반영하지 못하는 모델 버그가 있습니다.
   - **해결 구조:** `Embedded_task.pdsprj` 회로도에서는 버튼(`SW1`) 신호를 `U1`의 **`PB1` 핀**(`PB0` 바로 아래)으로 연결했고, `main.c`의 `App_IsButtonPressed()`에서는 **`PC13`(실보드 파란 버튼 `B1`) 또는 `PB1`(Proteus 버튼 `SW1`) 중 하나라도 `LOW`이면 눌린 것으로 판정**합니다. 실보드에서 `PB1`은 비어 있고 내부 풀업(`GPIO_PULLUP`)이 걸려 항상 `HIGH`를 유지하므로 실보드 동작에는 영향이 전혀 없습니다.
2. **Proteus `U1` 클럭 설정 (`OSC=72MHz`, `Clock Scale=Off`):**
   - Proteus Cortex-M3 모델은 외부 크리스탈(`8MHz`)이 아닌 PLL 체배 후 최종 코어 클럭(`72MHz`)을 `OSC` 속성에 입력받습니다. `8MHz`나 `Clock Scale=8 Times`로 바꾸면 `USART2` 보레이트가 깨져 Virtual Terminal에 아무것도 출력되지 않습니다.
3. **Proteus `SCRIPTS/PWRRAILS.DAT` 줄바꿈 포맷 (`LF` 전용):**
   - `PWRRAILS.DAT`에 Windows식 `CRLF`(`\r\n`)가 들어가면 Proteus가 `{3.3V=VCC/VDD}` 바인딩을 읽지 못해 전원 넷 에러가 발생합니다. 반드시 `LF`(`\n`) 단일 줄바꿈을 유지하세요.
4. **부팅 직후 `IWDG` 리셋 플래그 선점 확인 (`USER CODE BEGIN 1`):**
   - `SystemClock_Config()`나 `MX_IWDG_Init()`이 `RCC->CSR` 레지스터를 건드리기 전에 `main()` 최상단(`USER CODE BEGIN 1`)에서 `__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST)`를 먼저 읽어 `g_boot_iwdg_reset`에 저장한 뒤 플래그를 지웁니다. *(만약 Proteus 시뮬레이터 버전 한계로 `IWDG` 자체 타임아웃 리셋이 동작하지 않더라도, 실보드 `Nucleo-F103RB`에서는 100% 하드웨어 리셋 및 `[RECOVERY] IWDG Reset Detected`가 출력됩니다.)*
5. **`USART2_RX` (`PA3`) 입력 모드 보정 (`stm32f1xx_hal_msp.c`):**
   - 기본 생성 코드에서 `PA3`가 `GPIO_MODE_AF_PP`로 설정되어 발생하는 신호 충돌을 막기 위해 `USER CODE BEGIN USART2_MspInit 1`에서 `GPIO_MODE_INPUT` (`GPIO_PULLUP`)으로 재설정했습니다.

---

## 4. 작업 절대 규칙 체크리스트 (엄수)

1. **`.ioc` 파일 텍스트 직접 편집 금지:** CubeMX 변경이 필요하면 반드시 STM32CubeMX GUI에서만 수정 후 `GENERATE CODE` 실행:
   - `Analog → ADC1 → External Trigger Conversion Source`: **`Timer 3 Trigger Out event`**
   - `PB0`: **`GPIO_Output`** (`ADC_DBG`)
   - `PC13`: **`GPIO_Input`** (`Pull-up`, `B1`)
   *(현재 `main.c`의 `USER CODE` 블록에 런타임 재설정 방어 코드가 들어가 있어 CubeMX 재생성 전후 모두 동일하게 동작합니다.)*
2. **`USER CODE` 블록 외부 수정 금지:** CubeMX 재생성 시 코드가 날아가지 않도록 항상 `USER CODE BEGIN/END` 내부만 수정.
3. **개인정보 및 빌드 파일 커밋 금지:** 코드 주석, `README.md`, 커밋 메시지, 시연 화면에 **학번·실명·개인 이메일 절대 노출 금지**.
4. **48핀(`STM32F103C8`) 호환성 유지:** `PC0~PC12`, `PD2` 핀 절대 사용 금지.
5. **정수 연산 유지:** 전압(`mV`) 및 듀티 계산에 `float` / `double` 사용 금지.

---

## 5. 빠른 배선 및 검증 요약 (실보드 `Nucleo-F103RB` + `AD2`)

상세 배선도는 `docs/pinmap.png` 및 `docs/TESTING_GUIDE.md`에 정리되어 있습니다.

| AD2 플라이와이어 | Nucleo-F103RB 헤더 위치 | 기능 및 정상 관측값 |
| :--- | :--- | :--- |
| **검은선 (`⏚` GND)** | 좌측 상단 `CN6(POWER)` **6번 `GND`** | 시스템 공통 접지 |
| **주황+흰 줄무늬 (`1-`)** | 좌측 상단 `CN6(POWER)` **7번 `GND`** | Scope CH1 차동 기준 접지 |
| **파란+흰 줄무늬 (`2-`)** | 우측 상단 `CN5(DIGITAL)` **`GND` (`D13` 위)** | Scope CH2 차동 기준 접지 |
| **노란선 (`W1`)** | 좌측 하단 `CN8(ANALOG)` **맨 위 `A0` (`PA0`)** | `0.0 V ~ 3.3 V` 인가 (**과전압 인가 절대 주의!**) |
| **주황선 (`1+`)** | 우측 하단 `CN9(DIGITAL)` **맨 위 `D7` (`PA8`)** | **`20.00 kHz`** PWM (`20 µs/div`에서 측정) |
| **파란선 (`2+`)** | 좌측 하단 `CN8(ANALOG)` **4번째 `A3` (`PB0`)** | **`500.0 Hz`** 구형파 (`500 µs/div` Scope 측정 = `1 kHz` ADC 증명) |
| **분홍선 (`DIO 0`)** | 좌측 하단 `CN8` **4번째 `A3` (`PB0`)** *(`2+`/`2-` 제거 후 연결)* | WaveForms `Logic` 분석기로 **`IWDG` 리셋 및 자동 재기동 구간** 검증 |
| *(내장 소자)* | 녹색 **`LD2`(`PA5`)** / 파란 **`B1`(`PC13`)** / USB | `>2.8V` 점등+`80%` 제한, `<2.7V` 해제 / 단타 `MANUAL 50%`, `1.5s` 장타 `IWDG` 복구 |
