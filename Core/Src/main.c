/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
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
#include <stdbool.h>
#include <stdint.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define C1TREC     0x01Cu  // Tx/Rx error counters (데이터시트 기준)
#define C1TXQSTA   0x054u  // TXQ status

// --- MCP2518FD 칩 셀렉트(GPIO) ---
#define MCP_CS_GPIO   GPIOD
#define MCP_CS_PIN    GPIO_PIN_14

// --- MCP2518FD 레지스터 주소 (32-bit 접근 기준) ---
#define C1CON      0x000u
#define C1NBTCFG   0x004u
#define C1DBTCFG   0x008u
#define C1TDC      0x00Cu
#define C1TXQCON   0x050u
#define C1TXQSTA   0x054u
#define C1TXQUA    0x058u
#define OSC_REG    0xE00u

// --- C1CON 필드 ---
#define C1CON_REQOP_Pos 24
#define C1CON_REQOP(n)  ((uint32_t)(n) << C1CON_REQOP_Pos)  // 4=Config, 0=Normal

// --- NBTCFG/DBTCFG 필드 ---
#define BTCFG_BRP_Pos    24
#define BTCFG_TSEG1_Pos  16
#define BTCFG_TSEG2_Pos  8
#define BTCFG_SJW_Pos    0

// --- TDC 필드 ---
#define TDC_TDCMOD_Pos   16   // 10b = Auto 권장
#define TDC_TDC_Pos      8
#define TDC_TDCV_Pos     0

// --- TXQCON 필드 ---
#define TXQCON_PLSIZE_Pos 29  // 7=64B, 0=8B
#define TXQCON_FSIZE_Pos  24  // 0=깊이 1
#define TXQCON_TXAT_Pos   21
#define TXQCON_TXPRI_Pos  16
#define TXQCON_FRESET     (1u<<10)
#define TXQCON_TXREQ      (1u<<9)
#define TXQCON_UINC       (1u<<8)
#define TXQCON_TXEN       (1u<<7)

// --- SPI opcodes ---
#define OPC_RESET        0x00
#define OPCODE_WRITE_SFR   0x02u
#define OPCODE_READ_SFR    0x03u

// --- FIFO 레지스터 매크로 ---
#define C1FIFOCON(n)   (0x05Cu + 0x0Cu*((n)-1))
#define C1FIFOSTA(n)   (0x060u + 0x0Cu*((n)-1))
#define C1FIFOUA(n)    (0x064u + 0x0Cu*((n)-1))

// CiFIFOCON 비트
#define FIFOCON_PLSIZE_Pos 29   // 7=64B
#define FIFOCON_FSIZE_Pos  24   // 0=깊이1
#define FIFOCON_FRESET     (1u<<10)
#define FIFOCON_TXEN       (1u<<7)   // 1:TX, 0:RX

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */
extern UART_HandleTypeDef huart3;
extern SPI_HandleTypeDef hspi1;

static inline void CS_L(void){ HAL_GPIO_WritePin(MCP_CS_GPIO, MCP_CS_PIN, GPIO_PIN_RESET); }
static inline void CS_H(void){ HAL_GPIO_WritePin(MCP_CS_GPIO, MCP_CS_PIN, GPIO_PIN_SET); }

// printf -> UART3
int _write(int file, char *ptr, int len){
  HAL_UART_Transmit(&huart3, (uint8_t*)ptr, len, 100);
  return len;
}
/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

SPI_HandleTypeDef hspi1;
DMA_HandleTypeDef hdma_spi1_rx;

UART_HandleTypeDef huart3;

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MPU_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_SPI1_Init(void);
static void MX_USART3_UART_Init(void);
static void MX_NVIC_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
// --- SPI SFR/RAM read-write (4바이트 단위 권장) ---
// 단일 트랜잭션 READ (opcode+addr+dummy+data)
// SFR 32bit READ: hdr(3) -> dummy(1) -> data(4)
// SFR 32bit READ: [opcode, AHi, ALo, dummy, 0,0,0,0] → [x,x,x,x,D0,D1,D2,D3]
static bool mcp_read32(uint16_t a, uint32_t* out){
  uint8_t tx[8] = {OPCODE_READ_SFR, (uint8_t)(a>>8), (uint8_t)a, 0x00, 0,0,0,0};
  uint8_t rx[8] = {0};
  CS_L();
  HAL_StatusTypeDef st = HAL_SPI_TransmitReceive(&hspi1, tx, rx, sizeof(tx), 50);
  CS_H();
  if(st != HAL_OK){ printf("SPI TRX ERR=%d\r\n", st); return false; }

  // 디버그: 원시 수신 확인
  printf("RX: %02X %02X %02X %02X | %02X %02X %02X %02X\r\n",
         rx[0],rx[1],rx[2],rx[3], rx[4],rx[5],rx[6],rx[7]);

  *out = (uint32_t)rx[4] | ((uint32_t)rx[5]<<8) | ((uint32_t)rx[6]<<16) | ((uint32_t)rx[7]<<24);
  return true;
}

static bool mcp_write32(uint16_t a, uint32_t v){
  uint8_t tx[7] = {OPCODE_WRITE_SFR, (uint8_t)(a>>8), (uint8_t)a,
                   (uint8_t)v, (uint8_t)(v>>8), (uint8_t)(v>>16), (uint8_t)(v>>24)};
  CS_L();
  HAL_StatusTypeDef st = HAL_SPI_Transmit(&hspi1, tx, sizeof(tx), 30);
  CS_H();
  return (st == HAL_OK);
}
static uint32_t rd32(uint16_t a){ uint32_t v=0; (void)mcp_read32(a,&v); return v; }
static void     wr32(uint16_t a, uint32_t v){ (void)mcp_write32(a,v); }

static bool mcp_ram_write(uint16_t a, const void* src, uint16_t n){
  uint8_t tx[3] = {OPCODE_WRITE_SFR, (uint8_t)(a>>8), (uint8_t)a};
  CS_L(); if(HAL_SPI_Transmit(&hspi1, tx, 3, 50)!=HAL_OK){ CS_H(); return false; }
  HAL_StatusTypeDef st = HAL_SPI_Transmit(&hspi1, (uint8_t*)src, n, 50);
  CS_H(); return st==HAL_OK;
}
//
//static bool mcp_ram_read(uint16_t a, void* dst, uint16_t n){
//  uint8_t hdr[3] = {OPCODE_READ_SFR, (uint8_t)(a>>8), (uint8_t)a}, dummy=0;
//  CS_L();
//  if(HAL_SPI_Transmit(&hspi1, hdr, 3, 20) != HAL_OK){ CS_H(); return false; }
//  if(HAL_SPI_Transmit(&hspi1, &dummy, 1, 20) != HAL_OK){ CS_H(); return false; }
//  HAL_StatusTypeDef st = HAL_SPI_Receive(&hspi1, (uint8_t*)dst, n, 20);
//  CS_H(); return (st == HAL_OK);
//}

static bool wait_opmod(uint8_t expect, uint32_t ms, const char* tag){
  uint32_t t0 = HAL_GetTick();
  while(1){
    uint32_t c1con = rd32(C1CON);
    uint8_t opmod = (uint8_t)((c1con >> 21) & 0x7);  // OPMOD 비트
    if(opmod == expect){
      printf("%s: OPMOD=%u OK (C1CON=0x%08lX)\r\n", tag, opmod, (unsigned long)c1con);
      return true;
    }
    if(HAL_GetTick() - t0 > ms){
      printf("%s: OPMOD=%u != %u (C1CON=0x%08lX) TIMEOUT\r\n",
             tag, opmod, expect, (unsigned long)c1con);
      return false;
    }
  }
}


// --- MCP2518FD 초기화 (Nominal 500k, Data 2M @ Fsys=40MHz 가정) ---
static void mcp2518fd_init_500k_2M(void){

  // RESET
  uint8_t cmd = OPC_RESET; CS_L(); HAL_SPI_Transmit(&hspi1,&cmd,1,10); CS_H();
  HAL_Delay(3);
  printf("STEP0: RESET done\r\n");

  // (선택) 통신 스모크 테스트: C1CON 읽기
  uint32_t c1 = rd32(C1CON);
  printf("STEP1: C1CON after reset = 0x%08lX\r\n", (unsigned long)c1);

  // Config 모드 진입 요청
  wr32(C1CON, (4u << C1CON_REQOP_Pos));
  if(!wait_opmod(4, 200, "STEP2 enter CONFIG"));

  // 비트타이밍: Nominal 500k
  uint32_t nbt = ((4u<<BTCFG_BRP_Pos) | (12u<<BTCFG_TSEG1_Pos) |
                  (3u<<BTCFG_TSEG2_Pos) | (3u<<BTCFG_SJW_Pos));
  wr32(C1NBTCFG, nbt);
  printf("STEP3: NBTCFG=0x%08lX\r\n", (unsigned long)rd32(C1NBTCFG));

  // 비트타이밍: Data 2M
  uint32_t dbt = ((0u<<BTCFG_BRP_Pos) | (14u<<BTCFG_TSEG1_Pos) |
                  (5u<<BTCFG_TSEG2_Pos) | (5u<<BTCFG_SJW_Pos));
  wr32(C1DBTCFG, dbt);
  printf("STEP4: DBTCFG=0x%08lX\r\n", (unsigned long)rd32(C1DBTCFG));

  // TDC: Auto
  wr32(C1TDC, (2u<<TDC_TDCMOD_Pos));
  printf("STEP5:  TDC=0x%08lX\r\n", (unsigned long)rd32(C1TDC));

  // TXQ: base=0x400, 64B, 깊이1, enable
  wr32(C1TXQUA, 0x00000400u);
  uint32_t q = ((7u<<TXQCON_PLSIZE_Pos) | (0u<<TXQCON_FSIZE_Pos) | TXQCON_TXEN);
  wr32(C1TXQCON, q);
  printf("STEP6:  TXQUA=0x%08lX, TXQCON=0x%08lX\r\n",
         (unsigned long)rd32(C1TXQUA), (unsigned long)rd32(C1TXQCON));

  // 디버그용 RX FIFO1: 64B, 깊이1, UA=0x480
  uint32_t f1 = ((7u<<FIFOCON_PLSIZE_Pos) | (0u<<FIFOCON_FSIZE_Pos)); // RX (TXEN=0)
  wr32(C1FIFOCON(1), f1);                 // (1) 구성
  wr32(C1FIFOUA(1), 0x00000480u);         // (2) 베이스 주소
  wr32(C1FIFOCON(1), f1 | FIFOCON_FRESET);// (3) 리셋 트리거
  uint32_t t0 = HAL_GetTick();
  while (rd32(C1FIFOCON(1)) & FIFOCON_FRESET){
    if(HAL_GetTick() - t0 > 20) break;
  }
  printf("STEP7: FIFO1 UA=0x%08lX (expect 0x00000480)\r\n", (unsigned long)rd32(C1FIFOUA(1)));

  // Normal-FD 모드
  uint32_t con = rd32(C1CON);
  con &= ~(7u << C1CON_REQOP_Pos);
  con |=  (0u << C1CON_REQOP_Pos);       // REQOP=0
  wr32(C1CON, con);
  (void)wait_opmod(0, 50, "STEP8 enter NORMAL");

  printf("STEP9: init done\r\n");
}

// --- 표준ID 0x123, 8B, FD+BRS=1 송신. 성공하면 true ---
static bool mcp2518fd_tx_std_8B(uint16_t sid, const uint8_t data[8]){
  // T0/T1 + data = 12 + 8 = 20B → 4바이트 배수(24B)로 패딩
  uint32_t T0 = (sid & 0x7FFu) << 18;   // T0[10:0] = SID
  uint32_t T1 = 0;
  uint8_t  DLC = 8;               // 8 bytes
  T1 |= (1u<<7);   // FDF=1
  T1 |= (1u<<6);   // BRS=1
  T1 |= (0u<<5);   // RTR=0
  T1 |= (0u<<4);   // IDE=0 (standard)
  T1 |= (DLC & 0xFu);

  uint8_t frame[24] = {0}; // 4-byte aligned
  memcpy(&frame[0], &T0, 4);
  memcpy(&frame[4], &T1, 4);
  memcpy(&frame[8], data, 8);

  // UINC + TXREQ
  uint32_t con = rd32(C1TXQCON);
  wr32(C1TXQCON, con | TXQCON_UINC | TXQCON_TXREQ);

  // TXREQ 클리어될 때까지 대기 (타임아웃 50ms)
  uint32_t t0 = HAL_GetTick();
  while(rd32(C1TXQCON) & TXQCON_TXREQ){
    if (HAL_GetTick() - t0 > 50) return false;
  }
  return true;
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

  /* MPU Configuration--------------------------------------------------------*/
  MPU_Config();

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
  MX_SPI1_Init();
  MX_USART3_UART_Init();

  /* Initialize interrupts */
  MX_NVIC_Init();
  /* USER CODE BEGIN 2 */
  printf("\r\n[MCP2518FD] init start\r\n");
  mcp2518fd_init_500k_2M();
  printf("[MCP2518FD] init done (Normal mode)\r\n");

  printf("TXQUA = 0x%08lX\r\n", (unsigned long)rd32(C1TXQUA));  // 기대값: 0x00000400

  // 테스트 페이로드
  uint8_t payload[8] = {0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88};

  // 한 번 보내고 결과 출력
  bool ok = mcp2518fd_tx_std_8B(0x123, payload);
  printf(ok ? "[MCP2518FD] TX OK (SID=0x123, DLC=8, FD+BRS)\r\n"
            : "[MCP2518FD] TX FAIL (timeout)\r\n");
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
	  bool ok = mcp2518fd_tx_std_8B(0x123, payload);
//	  uint32_t trec = rd32(C1TREC);
//	  uint32_t txsta = rd32(C1TXQSTA);
//
//	  printf("TREC=0x%08lX TXQSTA=0x%08lX\r\n", (unsigned long)trec, (unsigned long)txsta);

	  printf(ok ? "TX OK\r\n" : "TX FAIL\r\n");
	  HAL_Delay(1000);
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

  /** Supply configuration update enable
  */
  HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY);

  /** Configure the main internal regulator output voltage
  */
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE0);

  while(!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY)) {}

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_DIV1;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 60;
  RCC_OscInitStruct.PLL.PLLP = 2;
  RCC_OscInitStruct.PLL.PLLQ = 5;
  RCC_OscInitStruct.PLL.PLLR = 2;
  RCC_OscInitStruct.PLL.PLLRGE = RCC_PLL1VCIRANGE_3;
  RCC_OscInitStruct.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
  RCC_OscInitStruct.PLL.PLLFRACN = 0;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2
                              |RCC_CLOCKTYPE_D3PCLK1|RCC_CLOCKTYPE_D1PCLK1;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.SYSCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB3CLKDivider = RCC_APB3_DIV2;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_APB1_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_APB2_DIV2;
  RCC_ClkInitStruct.APB4CLKDivider = RCC_APB4_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief NVIC Configuration.
  * @retval None
  */
static void MX_NVIC_Init(void)
{
  /* SPI1_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(SPI1_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(SPI1_IRQn);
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
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_128;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 0x0;
  hspi1.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
  hspi1.Init.NSSPolarity = SPI_NSS_POLARITY_LOW;
  hspi1.Init.FifoThreshold = SPI_FIFO_THRESHOLD_01DATA;
  hspi1.Init.TxCRCInitializationPattern = SPI_CRC_INITIALIZATION_ALL_ZERO_PATTERN;
  hspi1.Init.RxCRCInitializationPattern = SPI_CRC_INITIALIZATION_ALL_ZERO_PATTERN;
  hspi1.Init.MasterSSIdleness = SPI_MASTER_SS_IDLENESS_00CYCLE;
  hspi1.Init.MasterInterDataIdleness = SPI_MASTER_INTERDATA_IDLENESS_00CYCLE;
  hspi1.Init.MasterReceiverAutoSusp = SPI_MASTER_RX_AUTOSUSP_DISABLE;
  hspi1.Init.MasterKeepIOState = SPI_MASTER_KEEP_IO_STATE_DISABLE;
  hspi1.Init.IOSwap = SPI_IO_SWAP_DISABLE;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief USART3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART3_UART_Init(void)
{

  /* USER CODE BEGIN USART3_Init 0 */

  /* USER CODE END USART3_Init 0 */

  /* USER CODE BEGIN USART3_Init 1 */

  /* USER CODE END USART3_Init 1 */
  huart3.Instance = USART3;
  huart3.Init.BaudRate = 115200;
  huart3.Init.WordLength = UART_WORDLENGTH_8B;
  huart3.Init.StopBits = UART_STOPBITS_1;
  huart3.Init.Parity = UART_PARITY_NONE;
  huart3.Init.Mode = UART_MODE_TX_RX;
  huart3.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart3.Init.OverSampling = UART_OVERSAMPLING_16;
  huart3.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart3.Init.ClockPrescaler = UART_PRESCALER_DIV1;
  huart3.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart3) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetTxFifoThreshold(&huart3, UART_TXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_SetRxFifoThreshold(&huart3, UART_RXFIFO_THRESHOLD_1_8) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_UARTEx_DisableFifoMode(&huart3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART3_Init 2 */

  /* USER CODE END USART3_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Stream1_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream1_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream1_IRQn);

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
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOD, GPIO_PIN_14, GPIO_PIN_RESET);

  /*Configure GPIO pin : PD14 */
  GPIO_InitStruct.Pin = GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */
  // CS 핀: PB6 출력, 초기 High
  HAL_GPIO_WritePin(MCP_CS_GPIO, MCP_CS_PIN, GPIO_PIN_SET);  // 기본 High
  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

 /* MPU Configuration */

void MPU_Config(void)
{
  MPU_Region_InitTypeDef MPU_InitStruct = {0};

  /* Disables the MPU */
  HAL_MPU_Disable();

  /** Initializes and configures the Region and the memory to be protected
  */
  MPU_InitStruct.Enable = MPU_REGION_ENABLE;
  MPU_InitStruct.Number = MPU_REGION_NUMBER0;
  MPU_InitStruct.BaseAddress = 0x0;
  MPU_InitStruct.Size = MPU_REGION_SIZE_4GB;
  MPU_InitStruct.SubRegionDisable = 0x87;
  MPU_InitStruct.TypeExtField = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_NO_ACCESS;
  MPU_InitStruct.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;

  HAL_MPU_ConfigRegion(&MPU_InitStruct);
  /* Enables the MPU */
  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);

}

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
