/*
 * BSP 层实现：蜂鸣器 GPIO 寄存器配置
 *
 * 本文件集中 PE0 的所有底层硬件配置（时钟使能 + GPIO_Init）。
 * Inf_Beep.c 只调用本层接口，不含任何寄存器操作。
 */
#include "BSP_Beep.h"

void BSP_Beep_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    BEEP_GPIO_CLK_ENABLE();

    /* 上电先关断，避免初始化瞬间误响（NPN 低电平截止） */
    BEEP_PIN_OFF();

    gpio.Pin   = BEEP_GPIO_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(BEEP_GPIO_PORT, &gpio);
}

void BSP_Beep_On(void)
{
    BEEP_PIN_ON();
}

void BSP_Beep_Off(void)
{
    BEEP_PIN_OFF();
}
