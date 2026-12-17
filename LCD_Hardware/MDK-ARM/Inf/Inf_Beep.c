/*
 * 蜂鸣器接口层实现 —— 纯转调 BSP 层，不含任何寄存器 / GPIO 配置。
 *
 * 分层：本层属 Inf（接口层），只把 BEEP_Init/On/Off 转调 BSP_Beep_*；
 *       PE0 的时钟使能、GPIO 初始化、电平翻转全部在 BSP 层 (BSP_Beep.c)。
 *       FreeRTOS 任务与生日歌节奏逻辑在 App 层 (app.c)。
 */
#include "Inf_Beep.h"
#include "BSP_Beep.h"

void BEEP_Init(void)
{
    BSP_Beep_Init();
}

void BEEP_On(void)
{
    BSP_Beep_On();
}

void BEEP_Off(void)
{
    BSP_Beep_Off();
}
