/* USER CODE BEGIN Header */
/**
 ******************************************************************************
 * @file    stm32h5xx_it.c
 * @brief   Interrupt Service Routines.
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
#include "stm32h5xx_it.h"
/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "FreeRTOS.h"
#include "task.h"
#include "stdio.h"
#include "Inf_FT6236.h"
#include "cm_backtrace.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN TD */

/* USER CODE END TD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */
uint8_t key1_pressed = 0;
extern TaskHandle_t TOUCH_Task_Handler;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/* External variables --------------------------------------------------------*/
extern SPI_HandleTypeDef hspi2;
extern UART_HandleTypeDef huart1;
extern TIM_HandleTypeDef htim2;

/* USER CODE BEGIN EV */
extern void xPortSysTickHandler(void);
/* USER CODE END EV */

/******************************************************************************/
/*           Cortex Processor Interruption and Exception Handlers          */
/******************************************************************************/
/**
  * @brief This function handles Non maskable interrupt.
  */
void NMI_Handler(void)
{
  /* USER CODE BEGIN NonMaskableInt_IRQn 0 */

  /* USER CODE END NonMaskableInt_IRQn 0 */
  /* USER CODE BEGIN NonMaskableInt_IRQn 1 */
  while (1)
  {
  }
  /* USER CODE END NonMaskableInt_IRQn 1 */
}

/**
  * @brief This function handles Hard fault interrupt.
  */
void HardFault_Ha12ndler(void)
{
	
  /* USER CODE BEGIN HardFault_IRQn 0 */
	// 获取当前栈指针 (SP)
    uint32_t sp = __get_MSP();      // 主栈指针
    // 或者如果使用了进程栈: uint32_t sp = __get_PSP();
    
    // 获取链接寄存器 (LR)
    //uint32_t lr = __get_LR();
	//cm_backtrace_fault();
/* 禁止中断 */
    __disable_irq();

    /* 读取故障寄存器 */
    uint32_t hfsr = SCB->HFSR;
    uint32_t cfsr = SCB->CFSR;
    uint32_t mmfar = SCB->MMFAR;
    uint32_t bfar = SCB->BFAR;
    uint32_t afsr = SCB->AFSR;

    /* 获取当前堆栈指针 */
    //uint32_t sp = __get_PSP();
    if ((__get_IPSR() != 0) || (SCB->CFSR & SCB_CFSR_MMARVALID_Msk)) {
        sp = __get_MSP();
    }

    /* 从堆栈提取寄存器 */
    uint32_t frame[8];
    for (int i = 0; i < 8; i++) frame[i] = ((uint32_t *)sp)[i];

    /* 使用 printf 输出故障信息 */
    printf("\n!!! Hard Fault !!!\n");
    printf("HFSR = 0x%08X\n", hfsr);
    printf("CFSR = 0x%08X\n", cfsr);
    printf("MMFAR = 0x%08X\n", mmfar);
    printf("BFAR = 0x%08X\n", bfar);
    printf("AFSR = 0x%08X\n", afsr);
    printf("SP = 0x%08X\n", sp);
    printf("R0 = 0x%08X\n", frame[0]);
    printf("R1 = 0x%08X\n", frame[1]);
    printf("R2 = 0x%08X\n", frame[2]);
    printf("R3 = 0x%08X\n", frame[3]);
    printf("R12 = 0x%08X\n", frame[4]);
    printf("LR = 0x%08X\n", frame[5]);
    printf("PC = 0x%08X\n", frame[6]);
    printf("PSR = 0x%08X\n", frame[7]);

    /* 解析 CFSR */
    if (cfsr & SCB_CFSR_IBUSERR_Msk)    printf(" -> I-Bus Error\n");
    if (cfsr & SCB_CFSR_PRECISERR_Msk)  printf(" -> Precise Data Bus Error\n");
    if (cfsr & SCB_CFSR_IMPRECISERR_Msk) printf(" -> Imprecise Data Bus Error\n");
    if (cfsr & SCB_CFSR_UNSTKERR_Msk)   printf(" -> Unstacking Error\n");
    if (cfsr & SCB_CFSR_STKERR_Msk)     printf(" -> Stacking Error\n");
    //if (cfsr & SCB_CFSR_LSERR_Msk)      printf(" -> MPU/Load-Store Error\n");
    if (cfsr & SCB_CFSR_DIVBYZERO_Msk)  printf(" -> Divide By Zero\n");
  /* USER CODE END HardFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_HardFault_IRQn 0 */
    /* USER CODE END W1_HardFault_IRQn 0 */
  }
}

/**
  * @brief This function handles Memory management fault.
  */
void MemManage_Handler(void)
{
  /* USER CODE BEGIN MemoryManagement_IRQn 0 */

  /* USER CODE END MemoryManagement_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_MemoryManagement_IRQn 0 */
    /* USER CODE END W1_MemoryManagement_IRQn 0 */
  }
}

/**
  * @brief This function handles Pre-fetch fault, memory access fault.
  */
void BusFault_Handler(void)
{
  /* USER CODE BEGIN BusFault_IRQn 0 */

  /* USER CODE END BusFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_BusFault_IRQn 0 */
    /* USER CODE END W1_BusFault_IRQn 0 */
  }
}

/**
  * @brief This function handles Undefined instruction or illegal state.
  */
void UsageFault_Handler(void)
{
  /* USER CODE BEGIN UsageFault_IRQn 0 */

  /* USER CODE END UsageFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_UsageFault_IRQn 0 */
    /* USER CODE END W1_UsageFault_IRQn 0 */
  }
}

/**
  * @brief This function handles System service call via SWI instruction.
  */
void SVC_Hand1ler(void)
{
  /* USER CODE BEGIN SVCall_IRQn 0 */

  /* USER CODE END SVCall_IRQn 0 */
  /* USER CODE BEGIN SVCall_IRQn 1 */

  /* USER CODE END SVCall_IRQn 1 */
}

/**
  * @brief This function handles Debug monitor.
  */
void DebugMon_Handler(void)
{
  /* USER CODE BEGIN DebugMonitor_IRQn 0 */

  /* USER CODE END DebugMonitor_IRQn 0 */
  /* USER CODE BEGIN DebugMonitor_IRQn 1 */

  /* USER CODE END DebugMonitor_IRQn 1 */
}

/**
  * @brief This function handles Pendable request for system service.
  */
void PendSV_Han1dler(void)
{
  /* USER CODE BEGIN PendSV_IRQn 0 */

  /* USER CODE END PendSV_IRQn 0 */
  /* USER CODE BEGIN PendSV_IRQn 1 */

  /* USER CODE END PendSV_IRQn 1 */
}

/**
  * @brief This function handles System tick timer.
  */
void SysTick_Han1dler(void)
{
  /* USER CODE BEGIN SysTick_IRQn 0 */

  /* USER CODE END SysTick_IRQn 0 */

  /* USER CODE BEGIN SysTick_IRQn 1 */

  /* USER CODE END SysTick_IRQn 1 */
}

/******************************************************************************/
/* STM32H5xx Peripheral Interrupt Handlers                                    */
/* Add here the Interrupt Handlers for the used peripherals.                  */
/* For the available peripheral interrupt handler names,                      */
/* please refer to the startup file (startup_stm32h5xx.s).                    */
/******************************************************************************/

/**
  * @brief This function handles EXTI Line1 interrupt.
  */
void EXTI1_IRQHandler(void)
{
  /* USER CODE BEGIN EXTI1_IRQn 0 */

  /* USER CODE END EXTI1_IRQn 0 */
  HAL_GPIO_EXTI_IRQHandler(KEY_0_Pin);
  /* USER CODE BEGIN EXTI1_IRQn 1 */

  /* USER CODE END EXTI1_IRQn 1 */
}

/**
  * @brief This function handles EXTI Line13 interrupt.
  */
void EXTI13_IRQHandler(void)
{
  /* USER CODE BEGIN EXTI13_IRQn 0 */

  /* USER CODE END EXTI13_IRQn 0 */
  HAL_GPIO_EXTI_IRQHandler(FT6236U_INT_Pin);
  /* USER CODE BEGIN EXTI13_IRQn 1 */

  /* USER CODE END EXTI13_IRQn 1 */
}

/**
  * @brief This function handles TIM2 global interrupt.
  */
void TIM2_IRQHandler(void)
{
  /* USER CODE BEGIN TIM2_IRQn 0 */

  /* USER CODE END TIM2_IRQn 0 */
  HAL_TIM_IRQHandler(&htim2);
  /* USER CODE BEGIN TIM2_IRQn 1 */

  /* USER CODE END TIM2_IRQn 1 */
}

/**
  * @brief This function handles SPI2 global interrupt.
  */
void SPI2_IRQHandler(void)
{
  /* USER CODE BEGIN SPI2_IRQn 0 */

  /* USER CODE END SPI2_IRQn 0 */
  HAL_SPI_IRQHandler(&hspi2);
  /* USER CODE BEGIN SPI2_IRQn 1 */

  /* USER CODE END SPI2_IRQn 1 */
}

/**
  * @brief This function handles USART1 global interrupt.
  */
void USART1_IRQHandler(void)
{
  /* USER CODE BEGIN USART1_IRQn 0 */

  /* USER CODE END USART1_IRQn 0 */
  HAL_UART_IRQHandler(&huart1);
  /* USER CODE BEGIN USART1_IRQn 1 */

  /* USER CODE END USART1_IRQn 1 */
}

/* USER CODE BEGIN 1 */

/* ES8388 SAI TX DMA（GPDMA1_Channel0）：转调 BSP 层处理传输完成中断。
 * 不在此 include BSP_ES8388.h，避免 Core 依赖 BSP 头；实现在 BSP_ES8388.c。 */
extern void BSP_ES8388_SAI_DMA_IRQHandler(void);
void GPDMA1_Channel0_IRQHandler(void)
{
  BSP_ES8388_SAI_DMA_IRQHandler();
}

void HAL_GPIO_EXTI_Falling_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == KEY_0_Pin)
  {
    /* Handle KEY1 press event here */
    key1_pressed = 1;
  }else if(GPIO_Pin == FT6236U_INT_Pin){
		/* FT6236 的 INT 是低有效、边沿触发。这里只做置标志 + 通知，
		 * 具体坐标读取交给高优先级的 Touch_task，避免在 ISR 里读电平/读寄存器
		 * 造成标志被竞争清除。 */
		BaseType_t xHigherPriorityTaskWoken = pdFALSE;
		TPR_Structure.TouchSta |= TP_COORD_UD;				//置位触摸标志位
		// 向触摸任务发送通知
		vTaskNotifyGiveFromISR(TOUCH_Task_Handler, &xHigherPriorityTaskWoken);

		// 如果有更高优先级的任务被唤醒，请求上下文切换
		portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
	}
}
int fputc(int ch, FILE *file)
{
  HAL_UART_Transmit(&huart1, (uint8_t *)&ch, 1, 1000);

  return ch;
}

/*
 *  ???????????
 *  xTask     ?????????????
 *  pcTaskName??????????
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    uint32_t R0, R1, R2, R3, LR, PC, xPSR;

    // ????ж?
    portDISABLE_INTERRUPTS();

    // ??? CPU ???????Cortex-M ??????????
    __asm volatile ("MOV %0, R0" : "=r"(R0));
    __asm volatile ("MOV %0, R1" : "=r"(R1));
    __asm volatile ("MOV %0, R2" : "=r"(R2));
    __asm volatile ("MOV %0, R3" : "=r"(R3));
    __asm volatile ("MOV %0, LR" : "=r"(LR));
    __asm volatile ("MOV %0, PC" : "=r"(PC));
    __asm volatile ("MRS %0, xPSR" : "=r"(xPSR));

    // ????????100% ????????
    printf("\r\n===== STACK OVERFLOW =====\r\n");
    printf("Task crashed: %s\r\n", pcTaskName);
    printf("MCU State: Halted\r\n");
    printf("Cause: Task stack overflow\r\n\r\n");

    printf("Registers:\r\n");
    printf("R0    = 0x%08X\r\n", R0);
    printf("R1    = 0x%08X\r\n", R1);
    printf("R2    = 0x%08X\r\n", R2);
    printf("R3    = 0x%08X\r\n", R3);
    printf("LR    = 0x%08X  (Return address)\r\n", LR);
    printf("PC    = 0x%08X  (Program counter)\r\n", PC);
    printf("xPSR  = 0x%08X  (Status register)\r\n", xPSR);
    printf("==========================\r\n");

	// ?????????????????
	while(1);
}

/* USER CODE END 1 */
