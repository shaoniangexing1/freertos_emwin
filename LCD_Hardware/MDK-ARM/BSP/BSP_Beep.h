#ifndef __BSP_BEEP_H__
#define __BSP_BEEP_H__

/*
 * BSP 层：蜂鸣器底层驱动配置（寄存器 / GPIO）
 *
 * 职责：只负责 PE0 的硬件初始化与电平翻转——GPIO 时钟使能、推挽输出
 *       模式配置、置高/置低。所有 GPIO 寄存器细节集中在本层。
 *
 * 上层接口：Inf 层 (Inf_Beep.h) 的 BEEP_Init/On/Off 只转调本层接口。
 * 硬件：板载电磁式有源蜂鸣器，BEEP=PE0，
 *       PE0 高电平 -> S8050 导通 -> 响；低电平 -> 截止 -> 停。
 */
#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 蜂鸣器控制脚（BEEP = PE0） */
#define BEEP_GPIO_PORT          GPIOE
#define BEEP_GPIO_PIN           GPIO_PIN_0
#define BEEP_GPIO_CLK_ENABLE()  __HAL_RCC_GPIOE_CLK_ENABLE()

/* 底层电平操作宏（Inf 层通过接口函数间接使用，不直接摸寄存器） */
#define BEEP_PIN_ON()     HAL_GPIO_WritePin(BEEP_GPIO_PORT, BEEP_GPIO_PIN, GPIO_PIN_SET)
#define BEEP_PIN_OFF()    HAL_GPIO_WritePin(BEEP_GPIO_PORT, BEEP_GPIO_PIN, GPIO_PIN_RESET)

void BSP_Beep_Init(void);   /* 使能 GPIOE 时钟 + PE0 推挽输出，上电先关断 */
void BSP_Beep_On(void);     /* PE0 置高 */
void BSP_Beep_Off(void);    /* PE0 置低 */

#ifdef __cplusplus
}
#endif

#endif /* __BSP_BEEP_H__ */
