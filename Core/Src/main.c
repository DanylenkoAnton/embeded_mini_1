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

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Black Pill: on-board LED is PC13 (active low), KEY button is PA0 (active low) */
#define LED_PIN           13U
#define BTN_PIN           0U
#define PERIOD_MIN_MS     100U
#define PERIOD_MAX_MS     1500U
#define DEBOUNCE_MS       30U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
extern volatile uint32_t app_tick;   /* 1 ms tick, incremented in SysTick_Handler */

static volatile uint32_t blink_period_ms = 500U;
static uint32_t prng_state = 0xA5F03C1DU;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
static void gpio_init_regs(void);
static uint32_t prng_next(void);
static void poll_button(void);
static void led_toggle(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void gpio_init_regs(void)
{
    /* Enable AHB1 clocks for GPIOA (bit 0) and GPIOC (bit 2) */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOCEN;
    (void)RCC->AHB1ENR; /* short delay after enabling peripheral clock */

    /* PC13 as general-purpose output, push-pull, low speed, no pull */
    GPIOC->MODER   &= ~(3U << (LED_PIN * 2));
    GPIOC->MODER   |=  (1U << (LED_PIN * 2));
    GPIOC->OTYPER  &= ~(1U << LED_PIN);
    GPIOC->OSPEEDR &= ~(3U << (LED_PIN * 2));
    GPIOC->PUPDR   &= ~(3U << (LED_PIN * 2));
    /* LED off: PC13 is active-low, drive it high */
    GPIOC->BSRR = (1U << LED_PIN);

    /* PA0 as input with internal pull-up (KEY button pulls to GND when pressed) */
    GPIOA->MODER &= ~(3U << (BTN_PIN * 2));
    GPIOA->PUPDR &= ~(3U << (BTN_PIN * 2));
    GPIOA->PUPDR |=  (1U << (BTN_PIN * 2));
}

/* xorshift32 — tiny PRNG, plenty for picking a random period */
static uint32_t prng_next(void)
{
    uint32_t x = prng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    prng_state = x;
    return x;
}

static void poll_button(void)
{
    static uint8_t  prev_level   = 1U;  /* idle high (pull-up) */
    static uint32_t last_edge_ms = 0U;

    uint8_t level = (GPIOA->IDR & (1U << BTN_PIN)) ? 1U : 0U;

    if (level != prev_level && (app_tick - last_edge_ms) > DEBOUNCE_MS)
    {
        last_edge_ms = app_tick;
        if (level == 0U) /* falling edge = press */
        {
            /* Mix current tick in so each press reseeds the sequence */
            prng_state ^= app_tick;
            uint32_t span = (PERIOD_MAX_MS - PERIOD_MIN_MS + 1U);
            blink_period_ms = PERIOD_MIN_MS + (prng_next() % span);
        }
        prev_level = level;
    }
}

static void led_toggle(void)
{
    /* Atomic toggle via BSRR: upper half resets, lower half sets */
    if (GPIOC->ODR & (1U << LED_PIN))
        GPIOC->BSRR = (1U << (LED_PIN + 16));
    else
        GPIOC->BSRR = (1U << LED_PIN);
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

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
  /* USER CODE BEGIN 2 */
  gpio_init_regs();
  uint32_t last_toggle_ms = app_tick;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    poll_button();

    if ((app_tick - last_toggle_ms) >= blink_period_ms)
    {
      last_toggle_ms = app_tick;
      led_toggle();
    }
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

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_NONE;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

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
