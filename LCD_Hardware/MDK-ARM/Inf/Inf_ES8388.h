#ifndef __INF_ES8388_H__
#define __INF_ES8388_H__

/*
 * 音频接口层（ES8388 音频 CODEC）
 *
 * 本层属 Inf（接口层），只把 ES8388 的寄存器配置与音频发送封装成
 * 稳定接口给 App 层，纯转调 BSP_Beep 同类风格的 BSP_ES8388：
 *   - GPIO / I2C / SAI 寄存器配置在 BSP 层（BSP_ES8388.c），本层只转调；
 *   - 音符表、节拍、播放任务在 App 层（app.c）。
 *
 * 对外接口：
 *   ES8388_Init()         —— 上电初始化 + 播放模式配置（开 LOUT2 喇叭通道）
 *   ES8388_SetVolume()    —— 设置喇叭音量
 *   ES8388_PlayPCM()      —— 发送一段 16bit 立体声 PCM
 */
#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ES8388 播放采样率（App 层生成 PCM 时按此速率计算音符时长）。
 * 与 BSP 层 SAI 配置保持一致：MCLK = 256 × fs。 */
#define ES8388_SAMPLE_RATE     48000U

/* SAI TX DMA 传输完成回调（bufIndex=刚播完、可重填的 buffer 0/1）。
 * 运行在中断上下文，App 回调内只能用 xTaskXxxFromISR。 */
typedef void (*ES8388_DMA_Callback)(uint8_t bufIndex);

uint8_t ES8388_Init(void);
void    ES8388_SetVolume(uint8_t volume);
uint8_t ES8388_PlayPCM(uint16_t *pcm, uint32_t sampleCount, uint32_t timeout);
void    ES8388_DumpRegs(const char *tag);   /* 打印关键寄存器快照，供播放各阶段对比 */
void    ES8388_ClearSAIFlags(void);         /* 播放前清 SAI sticky 错误标志，判定本次 underrun */

/* SAI TX DMA 双缓冲：根治阻塞轮询的 FIFO underrun。
 *   buf0/buf1：两块 16bit 立体声 PCM；framesPerBuf：每块帧数；cb：传输完成回调。
 *   返回 0=成功。App 只需在 cb 里通知任务填下一块 PCM。 */
uint8_t ES8388_PlayDMA_Start(uint16_t *buf0, uint16_t *buf1,
                              uint32_t framesPerBuf, ES8388_DMA_Callback cb);
void    ES8388_PlayDMA_Stop(void);
void    ES8388_DumpDMAStatus(const char *tag); /* 打印 GPDMA/SAI 实际状态与中断计数，判定无声 */

#ifdef __cplusplus
}
#endif

#endif /* __INF_ES8388_H__ */
