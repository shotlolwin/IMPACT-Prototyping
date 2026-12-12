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
#include "fatfs.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "sd_spi.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/

/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

SPI_HandleTypeDef hspi1;

/* USER CODE BEGIN PV */
volatile uint8_t sd_cmd8_r1 = 0xFF;
volatile uint8_t sd_cmd8_r7[4] = {0xFF, 0xFF, 0xFF, 0xFF};
volatile uint8_t sd_cmd55_response = 0xFF;
volatile uint8_t sd_acmd41_response = 0xFF;
volatile uint8_t sd_init_complete = 0;
volatile uint32_t sd_init_attempts = 0;
volatile uint8_t sd_cmd58_r1 = 0xFF;
volatile uint8_t sd_ocr[4] = {0xFF, 0xFF, 0xFF, 0xFF};
volatile uint8_t sd_card_type = 0;
volatile uint8_t sd_read_buffer[512];
volatile uint8_t sd_cmd17_r1 = 0xFF;
volatile uint8_t sd_data_token = 0xFF;
volatile uint8_t sd_read_success = 0;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_SPI1_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

#define SD_CS_PORT GPIOB
#define SD_CS_PIN  GPIO_PIN_6

// Select the SD card
static void SD_Select(void)
{
    HAL_GPIO_WritePin(SD_CS_PORT, SD_CS_PIN, GPIO_PIN_RESET);
}

// Deselect the SD card
static void SD_Deselect(void)
{
    HAL_GPIO_WritePin(SD_CS_PORT, SD_CS_PIN, GPIO_PIN_SET);
}

// Transmit one byte and receive one byte simultaneously
static uint8_t SPI_Transfer(uint8_t data)
{
    uint8_t received = 0xFF;

    volatile HAL_StatusTypeDef spi_status;

    spi_status = HAL_SPI_TransmitReceive(
        &hspi1,
        &data,
        &received,
        1,
        100
    );

    if (spi_status != HAL_OK)
    {
        return 0xFE;
    }

    return received;
}

static uint8_t SD_SendCommand(uint8_t cmd, uint32_t arg, uint8_t crc)
{
    uint8_t response = 0xFF;

    uint8_t command[6];

    command[0] = 0x40 | cmd;
    command[1] = (arg >> 24) & 0xFF;
    command[2] = (arg >> 16) & 0xFF;
    command[3] = (arg >> 8) & 0xFF;
    command[4] = arg & 0xFF;
    command[5] = crc;

    SD_Select();

    // Transmit the six-byte command packet
    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    // Wait for the R1 response
    for (int i = 0; i < 10; i++)
    {
        response = SPI_Transfer(0xFF);

        if ((response & 0x80) == 0)
        {
            break;
        }
    }

    SD_Deselect();

    // Send additional clock pulses
    SPI_Transfer(0xFF);

    return response;
}

static uint8_t SD_CMD55(void)
{
    return SD_SendCommand(55, 0x00000000, 0x01);
}

static uint8_t SD_ACMD41(void)
{
    return SD_SendCommand(41, 0x40000000, 0x01);
}

static void SD_InitializeCard(void)
{
    sd_init_complete = 0;
    sd_init_attempts = 0;

    // Try initialization up to 1000 times
    for (uint32_t i = 0; i < 1000; i++)
    {
        sd_init_attempts++;

        // Step 1: Tell the card the next command is an ACMD
        sd_cmd55_response = SD_CMD55();

        // Check whether CMD55 was accepted
        if (sd_cmd55_response != 0x01 &&
            sd_cmd55_response != 0x00)
        {
            break;
        }

        // Step 2: Request card initialization
        sd_acmd41_response = SD_ACMD41();

        // Step 3: Check whether initialization is complete
        if (sd_acmd41_response == 0x00)
        {
            sd_init_complete = 1;
            break;
        }

        // An R1 value of 0x01 means the card is still idle
        if (sd_acmd41_response != 0x01)
        {
            break;
        }

        // Give the card time to initialize
        HAL_Delay(10);
    }
}
static void SD_ReadOCR(void)
{
    uint8_t response = 0xFF;

    uint8_t command[6] = {
        0x7A, 0x00, 0x00, 0x00, 0x00, 0x01
    };

    SD_Select();

    // Send CMD58
    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    // Wait for R1
    for (int i = 0; i < 10; i++)
    {
        response = SPI_Transfer(0xFF);

        if ((response & 0x80) == 0)
        {
            break;
        }
    }

    sd_cmd58_r1 = response;

    // Read the four OCR bytes while CS remains LOW
    if (sd_cmd58_r1 == 0x00)
    {
        for (int i = 0; i < 4; i++)
        {
            sd_ocr[i] = SPI_Transfer(0xFF);
        }

        // Extract CCS, bit 6 of OCR byte 0
        sd_card_type = (sd_ocr[0] & 0x40) ? 1 : 0;
    }

    SD_Deselect();
    SPI_Transfer(0xFF);
}
// Send CMD0 and capture the SD card response
static uint8_t SD_SendCMD0(void)
{
    uint8_t response = 0xFF;

    uint8_t command[6] = {
        0x40,  // CMD0
        0x00,
        0x00,
        0x00,
        0x00,
        0x95   // Required CRC for CMD0
    };

    // Ensure the card is deselected
    SD_Deselect();

    // Send 80 clock pulses with CS HIGH
    for (int i = 0; i < 10; i++)
    {
        SPI_Transfer(0xFF);
    }

    // Select the SD card
    SD_Select();

    // Send all six bytes of CMD0
    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    volatile uint8_t spi_responses[10];

    for (int i = 0; i < 10; i++)
    {
        spi_responses[i] = SPI_Transfer(0xFF);
    }

    response = spi_responses[0];

    // Deselect the card
    SD_Deselect();

    // Send an additional clock with CS HIGH
    SPI_Transfer(0xFF);

    return response;
}

static void SD_SendCMD8(void)
{
    uint8_t command[6] = {
        0x48,  // CMD8
        0x00,
        0x00,
        0x01,  // Voltage range
        0xAA,  // Check pattern
        0x87   // CRC
    };

    SD_Select();

    // Send all 6 command bytes
    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    // Wait for the card's R1 response
    sd_cmd8_r1 = 0xFF;

    for (int i = 0; i < 10; i++)
    {
        sd_cmd8_r1 = SPI_Transfer(0xFF);

        if ((sd_cmd8_r1 & 0x80) == 0)
        {
            break;
        }
    }

    // If CMD8 was accepted, read the remaining 4 R7 bytes
    if (sd_cmd8_r1 == 0x01)
    {
        for (int i = 0; i < 4; i++)
        {
            sd_cmd8_r7[i] = SPI_Transfer(0xFF);
        }
    }

    SD_Deselect();

    // Provide additional clock pulses with CS HIGH
    SPI_Transfer(0xFF);
}

static void SD_ReadSingleBlock(uint32_t block_address)
{
    uint8_t command[6];
    uint8_t response = 0xFF;

    sd_read_success = 0;
    sd_cmd17_r1 = 0xFF;
    sd_data_token = 0xFF;

    // Construct CMD17 command packet
    command[0] = 0x40 | 17;
    command[1] = (block_address >> 24) & 0xFF;
    command[2] = (block_address >> 16) & 0xFF;
    command[3] = (block_address >> 8) & 0xFF;
    command[4] = block_address & 0xFF;
    command[5] = 0x01;

    // Select SD card
    SD_Select();

    // Send the six command bytes
    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    // Wait for R1 response
    for (int i = 0; i < 10; i++)
    {
        response = SPI_Transfer(0xFF);

        if ((response & 0x80) == 0)
        {
            break;
        }
    }

    sd_cmd17_r1 = response;

    // Continue only if command was accepted
    if (sd_cmd17_r1 == 0x00)
    {
        // Wait for data token 0xFE
        for (int i = 0; i < 10000; i++)
        {
            response = SPI_Transfer(0xFF);

            if (response == 0xFE)
            {
                sd_data_token = response;
                break;
            }
        }

        // Receive the 512-byte data block
        if (sd_data_token == 0xFE)
        {
            for (int i = 0; i < 512; i++)
            {
                sd_read_buffer[i] = SPI_Transfer(0xFF);
            }

            // Read and discard the two CRC bytes
            SPI_Transfer(0xFF);
            SPI_Transfer(0xFF);

            sd_read_success = 1;
        }
    }

    // Deselect SD card
    SD_Deselect();

    // Provide additional clock cycles
    SPI_Transfer(0xFF);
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
  MX_GPIO_Init();
  MX_SPI1_Init();
  MX_FATFS_Init();
  /* USER CODE BEGIN 2 */
  HAL_Delay(10);

  volatile uint8_t sd_init_result = SD_CardInit();
  FRESULT sd_mount_result;

  sd_mount_result = f_mount(&USERFatFS, USERPath, 1);
  /* Test writing a file to the SD card */

  volatile FRESULT sd_file_open_result = FR_DISK_ERR;
  volatile FRESULT sd_file_write_result = FR_DISK_ERR;
  volatile FRESULT sd_file_close_result = FR_DISK_ERR;

  UINT bytes_written = 0;

  const char message[] =
      "Hello from STM32!\r\n"
      "My first FatFs SD card write was successful!\r\n";

  if (sd_mount_result == FR_OK)
  {
      // Create or overwrite STM32.TXT
      sd_file_open_result = f_open(
          &USERFile,
          "0:/STM32.TXT",
          FA_CREATE_ALWAYS | FA_WRITE
      );

      if (sd_file_open_result == FR_OK)
      {
          // Write the message
          sd_file_write_result = f_write(
              &USERFile,
              message,
              sizeof(message) - 1,
              &bytes_written
          );

          // Close the file
          sd_file_close_result = f_close(&USERFile);
      }
  }
  // Unmount the filesystem
  f_mount(NULL, USERPath, 0);
  /* USER CODE END 2 */

  /* Initialize leds */
  BSP_LED_Init(LED2);

  /* Initialize USER push-button, will be used to trigger an interrupt each time it's pressed.*/
  BSP_PB_Init(BUTTON_USER, BUTTON_MODE_EXTI);

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {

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

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE3);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 16;
  RCC_OscInitStruct.PLL.PLLN = 336;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV4;
  RCC_OscInitStruct.PLL.PLLQ = 2;
  RCC_OscInitStruct.PLL.PLLR = 2;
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
}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_256;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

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
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_6, GPIO_PIN_RESET);

  /*Configure GPIO pins : USART_TX_Pin USART_RX_Pin */
  GPIO_InitStruct.Pin = USART_TX_Pin|USART_RX_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  GPIO_InitStruct.Alternate = GPIO_AF7_USART2;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : PB6 */
  GPIO_InitStruct.Pin = GPIO_PIN_6;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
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
