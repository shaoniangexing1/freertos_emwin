#ifndef __INF_BEEP_H__
#define __INF_BEEP_H__

/*
 * 蜂鸣器接口层（板载有源蜂鸣器）
 *
 * 本层只提供稳定的硬件接口给 App 层，不含寄存器配置、业务逻辑、
 * 节奏数据或 FreeRTOS 任务：
 *   - GPIO / 寄存器配置在 BSP 层（BSP_Beep.c），本层只转调；
 *   - 生日歌节奏 + 播放任务在 App 层（app.c）。
 *
 * 硬件：BEEP(PE0) -> R19(1K) -> S8050(NPN) 基极 -> 蜂鸣器接 VCC3.3 与集电极，
 *       R20(10K) 基极下拉防误响。PE0 高电平 -> 三极管导通 -> 响；低电平 -> 停。
 * 注意：有源蜂鸣器自带振荡、频率固定，只能控制响/停，不能变调。
 */

#ifdef __cplusplus
extern "C" {
#endif

void BEEP_Init(void);   /* 转调 BSP_Beep_Init() */
void BEEP_On(void);     /* 转调 BSP_Beep_On() */
void BEEP_Off(void);    /* 转调 BSP_Beep_Off() */

#ifdef __cplusplus
}
#endif

#endif /* __INF_BEEP_H__ */
