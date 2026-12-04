/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <string.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef enum
{
  CTRL_MODE_AUTO = 0U,   /* ADC tracking mode (CCR: 0 ~ 3599) */
  CTRL_MODE_MANUAL = 1U  /* Fixed 50% duty mode (CCR: 1800)   */
} CtrlMode_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define ADC_MAX_RAW           4095UL
#define ADC_VREF_MV           3300UL

#define PWM_ARR_MAX           3599UL
#define PWM_PERIOD_COUNTS     3600UL   /* ARR + 1 */
#define PWM_CCR_HALF          1800UL   /* 50.0% duty */
#define PWM_CCR_OVP_LIMIT     2880UL   /* 80.0% duty upper limit */

#define OVP_ENTER_MV          2800UL   /* Over-voltage enter threshold (> 2800 mV) */
#define OVP_EXIT_MV           2700UL   /* Over-voltage exit threshold  (< 2700 mV) */

#define BTN_DEBOUNCE_MS       10UL
#define BTN_LONG_PRESS_MS     1500UL
#define UART_REPORT_PERIOD_MS 200UL
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;
DMA_HandleTypeDef hdma_adc1;

IWDG_HandleTypeDef hiwdg;

TIM_HandleTypeDef htim1;
TIM_HandleTypeDef htim3;

UART_HandleTypeDef huart2;

/* USER CODE BEGIN PV */
static volatile uint16_t g_adc_raw = 0U;
static volatile uint32_t g_voltage_mv = 0U;
static volatile uint16_t g_pwm_ccr = PWM_CCR_HALF;
static volatile CtrlMode_t g_ctrl_mode = CTRL_MODE_AUTO;
static volatile uint8_t g_ovp_active = 0U;
static uint8_t g_boot_iwdg_reset = 0U;

/* Button polling & debouncing state (PC13, Active-Low) */
static uint8_t g_btn_last_raw = 0U;
static uint8_t g_btn_stable_pressed = 0U;
static uint8_t g_btn_long_handled = 0U;
static uint32_t g_btn_debounce_tick = 0U;
static uint32_t g_btn_press_tick = 0U;
/* Per-pin arming: a button pin is honored only after it has been seen HIGH (released) once.
 * - Proteus C8: PC13_RTC reads stuck LOW in VSM -> never armed -> PB1 alone drives the logic
 * - Nucleo RB : button held across an IWDG reset is ignored until it is released */
static uint8_t g_btn_armed_pc13 = 0U;
static uint8_t g_btn_armed_pb1 = 0U;

/* Periodic UART telemetry timestamp */
static uint32_t g_uart_last_tick = 0U;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_ADC1_Init(void);
static void MX_TIM3_Init(void);
static void MX_USART2_UART_Init(void);
static void MX_IWDG_Init(void);
static void MX_TIM1_Init(void);
/* USER CODE BEGIN PFP */
static void App_SendString(const char *str);
static void App_ApplyPwmControl(uint16_t raw_adc);
static uint8_t App_IsButtonPressed(void);
static void App_ProcessButton(uint32_t now_ms);
static void App_SendStatusReport(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void App_SendString(const char *str)
{
  HAL_UART_Transmit(&huart2, (const uint8_t *)str, (uint16_t)strlen(str), 100U);
}

static void App_ApplyPwmControl(uint16_t raw_adc)
{
  if (raw_adc > ADC_MAX_RAW)
  {
    raw_adc = (uint16_t)ADC_MAX_RAW;
  }

  /* Integer-only mV conversion: (0..4095) -> (0..3300 mV) */
  uint32_t voltage_mv = ((uint32_t)raw_adc * ADC_VREF_MV) / ADC_MAX_RAW;

  /* Over-voltage protection with hysteresis (>2800 mV enter, <2700 mV exit) */
  uint8_t ovp = g_ovp_active;
  if (voltage_mv > OVP_ENTER_MV)
  {
    ovp = 1U;
  }
  else if (voltage_mv < OVP_EXIT_MV)
  {
    ovp = 0U;
  }
  g_ovp_active = ovp;
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, (ovp != 0U) ? GPIO_PIN_SET : GPIO_PIN_RESET);

  /* Calculate target TIM1 CCR1 (0..3599) */
  uint32_t target_ccr;
  if (g_ctrl_mode == CTRL_MODE_AUTO)
  {
    target_ccr = ((uint32_t)raw_adc * PWM_ARR_MAX) / ADC_MAX_RAW;
  }
  else
  {
    target_ccr = PWM_CCR_HALF;
  }

  /* Cap PWM duty at 80% (CCR <= 2880) while over-voltage warning is active */
  if ((ovp != 0U) && (target_ccr > PWM_CCR_OVP_LIMIT))
  {
    target_ccr = PWM_CCR_OVP_LIMIT;
  }

  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, target_ccr);
  g_voltage_mv = voltage_mv;
  g_pwm_ccr = (uint16_t)target_ccr;
}

static uint8_t App_IsButtonPressed(void)
{
  /* Active-Low on PC13 (Nucleo B1) or PB1 (Proteus VSM mirror pin) */
  uint8_t pc13_low = (HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin) == GPIO_PIN_RESET) ? 1U : 0U;
  uint8_t pb1_low  = (HAL_GPIO_ReadPin(B1_SIM_GPIO_Port, B1_SIM_Pin) == GPIO_PIN_RESET) ? 1U : 0U;

  if (pc13_low == 0U) { g_btn_armed_pc13 = 1U; }
  if (pb1_low == 0U)  { g_btn_armed_pb1 = 1U; }

  if (((g_btn_armed_pc13 != 0U) && (pc13_low != 0U)) ||
      ((g_btn_armed_pb1 != 0U) && (pb1_low != 0U)))
  {
    return 1U;
  }
  return 0U;
}

static void App_ProcessButton(uint32_t now_ms)
{
  /* Active-Low button state */
  uint8_t raw_pressed = App_IsButtonPressed();

  if (raw_pressed != g_btn_last_raw)
  {
    g_btn_last_raw = raw_pressed;
    g_btn_debounce_tick = now_ms;
  }

  if ((now_ms - g_btn_debounce_tick) >= BTN_DEBOUNCE_MS)
  {
    if (g_btn_stable_pressed != raw_pressed)
    {
      g_btn_stable_pressed = raw_pressed;

      if (g_btn_stable_pressed == 1U)
      {
        /* Button press confirmed */
        g_btn_press_tick = now_ms;
        g_btn_long_handled = 0U;
      }
      else
      {
        /* Button released: toggle AUTO <-> MANUAL if it was a short press */
        if (g_btn_long_handled == 0U)
        {
          if (g_ctrl_mode == CTRL_MODE_AUTO)
          {
            g_ctrl_mode = CTRL_MODE_MANUAL;
            App_ApplyPwmControl(g_adc_raw);
            App_SendString("[MODE] Switched to MANUAL (50.0% Fixed, CCR=1800)\r\n");
          }
          else
          {
            g_ctrl_mode = CTRL_MODE_AUTO;
            App_ApplyPwmControl(g_adc_raw);
            App_SendString("[MODE] Switched to AUTO (ADC Tracking)\r\n");
          }
        }
      }
    }

    /* Long press (>= 1.5 s): intentional infinite loop to verify IWDG auto-recovery */
    if ((g_btn_stable_pressed == 1U) && (g_btn_long_handled == 0U))
    {
      if ((now_ms - g_btn_press_tick) >= BTN_LONG_PRESS_MS)
      {
        g_btn_long_handled = 1U;
        App_SendString("[FAULT] Button held >=1.5s -> Entering infinite loop (IWDG reset in ~1.0s)...\r\n");
        while (1)
        {
          /* Stop refreshing IWDG intentionally to trigger hardware watchdog reset */
          __NOP();
        }
      }
    }
  }
}

static void App_SendStatusReport(void)
{
  char msg[128];
  uint32_t mv = g_voltage_mv;
  uint32_t ccr = g_pwm_ccr;
  CtrlMode_t mode = g_ctrl_mode;
  uint8_t ovp = g_ovp_active;

  /* Integer duty calculation in 0.1% steps: (CCR * 1000) / 3600 */
  uint32_t duty_x10 = (ccr * 1000UL) / PWM_PERIOD_COUNTS;
  uint32_t duty_int = duty_x10 / 10UL;
  uint32_t duty_dec = duty_x10 % 10UL;

  int len = snprintf(
      msg,
      sizeof(msg),
      "[STAT] V=%4lumV | Duty=%2lu.%1lu%% (CCR=%4lu) | Mode=%s | OVP=%s | Rst=%s\r\n",
      (unsigned long)mv,
      (unsigned long)duty_int,
      (unsigned long)duty_dec,
      (unsigned long)ccr,
      (mode == CTRL_MODE_AUTO) ? "AUTO  " : "MANUAL",
      (ovp != 0U) ? "WARN(80%)" : "NORMAL   ",
      (g_boot_iwdg_reset != 0U) ? "IWDG" : "NORM");

  if (len > 0)
  {
    uint16_t tx_len = ((size_t)len < sizeof(msg)) ? (uint16_t)len : (uint16_t)(sizeof(msg) - 1U);
    HAL_UART_Transmit(&huart2, (uint8_t *)msg, tx_len, 50U);
  }
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
  /* Capture IWDG reset flag at the very start of main() before RCC/IWDG init touches RCC->CSR */
  if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) != RESET)
  {
    g_boot_iwdg_reset = 1U;
  }
  else
  {
    g_boot_iwdg_reset = 0U;
  }
  __HAL_RCC_CLEAR_RESET_FLAGS();
  SET_BIT(RCC->CSR, RCC_CSR_RMVF);
  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC1_Init();
  MX_TIM3_Init();
  MX_USART2_UART_Init();
  MX_IWDG_Init();
  MX_TIM1_Init();
  /* USER CODE BEGIN 2 */
  /* Report Watchdog Recovery or Normal Boot over USART2 */
  if (g_boot_iwdg_reset != 0U)
  {
    App_SendString("\r\n[RECOVERY] IWDG Reset Detected\r\n");
  }
  else
  {
    App_SendString("\r\n[BOOT] Safe PWM Controller Ready (Normal Reset)\r\n");
  }

  HAL_IWDG_Refresh(&hiwdg);

  /* Start 20 kHz PWM on TIM1_CH1 (PA8) at initial 50% duty (CCR = 1800) */
  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, PWM_CCR_HALF);
  if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  __HAL_TIM_MOE_ENABLE(&htim1);

  /* Calibrate ADC1 and start 1 kHz TIM3-triggered DMA acquisition */
  if (HAL_ADCEx_Calibration_Start(&hadc1) != HAL_OK)
  {
    /* Recover state if simulator (e.g., Proteus VSM) does not clear CAL bit */
    hadc1.State = HAL_ADC_STATE_READY;
  }
  if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)&g_adc_raw, 1U) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_Base_Start(&htim3) != HAL_OK)
  {
    Error_Handler();
  }

  g_uart_last_tick = HAL_GetTick();
  g_btn_debounce_tick = g_uart_last_tick;
  /* Arm button pins that are currently released (a pin stuck/held LOW stays disarmed) */
  g_btn_armed_pc13 = 0U;
  g_btn_armed_pb1 = 0U;
  g_btn_last_raw = App_IsButtonPressed();   /* always 0 here: only released pins get armed */
  g_btn_stable_pressed = g_btn_last_raw;
  App_SendString((g_btn_armed_pb1 != 0U) ? "[BTN] PB1 armed (Proteus SW1)\r\n" : "[BTN] PB1 LOW at boot -> disarmed\r\n");
  App_SendString((g_btn_armed_pc13 != 0U) ? "[BTN] PC13 armed (Nucleo B1)\r\n" : "[BTN] PC13 LOW at boot -> disarmed\r\n");
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    uint32_t now_ms = HAL_GetTick();

    /* Refresh Independent Watchdog (~1.0 s timeout) */
    HAL_IWDG_Refresh(&hiwdg);

    /* Poll & debounce PC13 button (short: mode toggle, >=1.5s: IWDG fault test) */
    App_ProcessButton(now_ms);

    /* Periodic 200 ms UART telemetry report */
    if ((now_ms - g_uart_last_tick) >= UART_REPORT_PERIOD_MS)
    {
      g_uart_last_tick = now_ms;
      App_SendStatusReport();
    }
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSI|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_55CYCLES_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */
  /* Ensure TIM3 TRGO external trigger is active even before CubeMX regeneration */
  if (hadc1.Init.ExternalTrigConv != ADC_EXTERNALTRIGCONV_T3_TRGO)
  {
    hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T3_TRGO;
    if (HAL_ADC_Init(&hadc1) != HAL_OK)
    {
      Error_Handler();
    }
    if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
    {
      Error_Handler();
    }
  }
  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief IWDG Initialization Function
  * @param None
  * @retval None
  */
static void MX_IWDG_Init(void)
{

  /* USER CODE BEGIN IWDG_Init 0 */

  /* USER CODE END IWDG_Init 0 */

  /* USER CODE BEGIN IWDG_Init 1 */

  /* USER CODE END IWDG_Init 1 */
  hiwdg.Instance = IWDG;
  hiwdg.Init.Prescaler = IWDG_PRESCALER_64;
  hiwdg.Init.Reload = 624;
  if (HAL_IWDG_Init(&hiwdg) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN IWDG_Init 2 */

  /* USER CODE END IWDG_Init 2 */

}

/**
  * @brief TIM1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM1_Init(void)
{

  /* USER CODE BEGIN TIM1_Init 0 */

  /* USER CODE END TIM1_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};
  TIM_BreakDeadTimeConfigTypeDef sBreakDeadTimeConfig = {0};

  /* USER CODE BEGIN TIM1_Init 1 */

  /* USER CODE END TIM1_Init 1 */
  htim1.Instance = TIM1;
  htim1.Init.Prescaler = 0;
  htim1.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim1.Init.Period = 3599;
  htim1.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim1.Init.RepetitionCounter = 0;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
  if (HAL_TIM_Base_Init(&htim1) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim1, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_Init(&htim1) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim1, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 1800;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCNPolarity = TIM_OCNPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  sConfigOC.OCIdleState = TIM_OCIDLESTATE_RESET;
  sConfigOC.OCNIdleState = TIM_OCNIDLESTATE_RESET;
  if (HAL_TIM_PWM_ConfigChannel(&htim1, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  sBreakDeadTimeConfig.OffStateRunMode = TIM_OSSR_DISABLE;
  sBreakDeadTimeConfig.OffStateIDLEMode = TIM_OSSI_DISABLE;
  sBreakDeadTimeConfig.LockLevel = TIM_LOCKLEVEL_OFF;
  sBreakDeadTimeConfig.DeadTime = 0;
  sBreakDeadTimeConfig.BreakState = TIM_BREAK_DISABLE;
  sBreakDeadTimeConfig.BreakPolarity = TIM_BREAKPOLARITY_HIGH;
  sBreakDeadTimeConfig.AutomaticOutput = TIM_AUTOMATICOUTPUT_DISABLE;
  if (HAL_TIMEx_ConfigBreakDeadTime(&htim1, &sBreakDeadTimeConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM1_Init 2 */

  /* USER CODE END TIM1_Init 2 */
  HAL_TIM_MspPostInit(&htim1);

}

/**
  * @brief TIM3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM3_Init(void)
{

  /* USER CODE BEGIN TIM3_Init 0 */

  /* USER CODE END TIM3_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM3_Init 1 */

  /* USER CODE END TIM3_Init 1 */
  htim3.Instance = TIM3;
  htim3.Init.Prescaler = 71;
  htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim3.Init.Period = 999;
  htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim3, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM3_Init 2 */

  /* USER CODE END TIM3_Init 2 */

}

/**
  * @brief USART2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART2_UART_Init(void)
{

  /* USER CODE BEGIN USART2_Init 0 */

  /* USER CODE END USART2_Init 0 */

  /* USER CODE BEGIN USART2_Init 1 */

  /* USER CODE END USART2_Init 1 */
  huart2.Instance = USART2;
  huart2.Init.BaudRate = 115200;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = UART_PARITY_NONE;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART2_Init 2 */

  /* USER CODE END USART2_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Channel1_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : B1_Pin */
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : LD2_Pin */
  GPIO_InitStruct.Pin = LD2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LD2_GPIO_Port, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(B1_EXTI_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(B1_EXTI_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */
  /* Configure PB0 as Push-Pull Output for 1 kHz ADC DMA callback toggle (500 Hz square wave) */
  HAL_GPIO_WritePin(ADC_DBG_GPIO_Port, ADC_DBG_Pin, GPIO_PIN_RESET);
  GPIO_InitStruct.Pin = ADC_DBG_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(ADC_DBG_GPIO_Port, &GPIO_InitStruct);

  /* Ensure PC13 (B1) and PB1 (Proteus button mirror) operate as Active-Low inputs with Pull-Up */
  HAL_NVIC_DisableIRQ(EXTI15_10_IRQn);
  GPIO_InitStruct.Pin = B1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(B1_GPIO_Port, &GPIO_InitStruct);

  GPIO_InitStruct.Pin = B1_SIM_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(B1_SIM_GPIO_Port, &GPIO_InitStruct);
  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
  {
    /* Toggle PB0 every 1 ms (1 kHz ADC completion -> 500 Hz square wave on AD2/Proteus) */
    HAL_GPIO_TogglePin(ADC_DBG_GPIO_Port, ADC_DBG_Pin);

    /* Compute mV, check OVP hysteresis, and update 20 kHz PWM CCR in real time */
    App_ApplyPwmControl(g_adc_raw);
  }
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
