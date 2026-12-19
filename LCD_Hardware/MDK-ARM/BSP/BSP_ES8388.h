#ifndef __BSP_ES8388_H__
#define __BSP_ES8388_H__

/*
 * BSP 层：ES8388 音频 CODEC 的底层硬件配置（寄存器 / GPIO / 外设）
 *
 * 职责：只负责 STM32 侧与 ES8388 通信所需的外设与引脚配置——
 *       I2C2（寄存器配置口，硬件 I2C，PB10=SCL / PB3=SDA，AF4）、
 *       SAI1A（I2S 音频数据口，走 HAL），以及底层读写/发送接口。
 *       不含任何音量/音符/曲目等业务逻辑，那些在 Inf/App 层。
 *
 * 硬件连接（与原理图一致）：
 *   I2C : PB10 = I2C2_SCL, PB3 = I2C2_SDA   —— ES8388 CCLK/CDATA（AF4）
 *   SAI1A: PC0 = MCLK, PC6 = SCK, PE4 = LRCK, PC1 = SD_A （AF6）
 *          MCLK 由 STM32 输出（主模式），要求 MCLK = 256 × fs
 *   喇叭链路: ES8388 LOUT2 -> SPK_IN -> MD8002A(D类功放) -> 喇叭
 *   ES8388 I2C 地址: 0x10 (CE=0)，上电探测 0x10/0x11 自动切换。
 *
 * 2026-12-18 变更：寄存器口由 GPIO 软件模拟改为硬件 I2C2。
 *   软件 I2C 的 GPIO 位翻转会被 SysTick / UART 中断打断（vTaskSuspendAll
 *   挡不住中断），实测单笔事务普遍需 1~3 次重试、回读数据位仍会错乱。
 *   硬件 I2C 由外设产生 SCL/SDA 波形并建立/保持时间，不受 CPU 执行流影响。
 *   引脚 PB10/PB3 原生支持 I2C2_SCL/SDA (AF4)，无需改线。
 *   BSP 对外接口签名保持不变，Inf / App 层零改动。
 */
#include "main.h"
#include "stm32h5xx_hal_i2c.h"
#include "stm32h5xx_hal_sai.h"
#include "stm32h5xx_hal_dma.h"
#include "stm32h5xx_hal_dma_ex.h"
#include "ES8388_Debug.h"

#ifdef __cplusplus
extern "C" {
#endif

/*---------------- I2C2 硬件引脚（ES8388 寄存器配置口）----------------*/
#define ES_I2C_SCL_GPIO_PORT   GPIOB
#define ES_I2C_SCL_GPIO_PIN    GPIO_PIN_10
#define ES_I2C_SDA_GPIO_PORT   GPIOB
#define ES_I2C_SDA_GPIO_PIN    GPIO_PIN_3
#define ES_I2C_GPIO_AF         GPIO_AF4_I2C2

/* I2C2 TIMINGR：PCLK1=250MHz(APB1 DIV1)，tI2CCLK=4ns。
 * 【2026-12-18 修正】原值 0x70838CAB 的 PRESC=7 是 2^7=128 分频，
 *   tI2CCLK=512ns，实际 SCL 约 6.2kHz（不是旧注释误算的 100kHz）。
 *   慢 16 倍导致 ES8388 软复位后的多字节 Mem_Write 全部 NACK。
 * 标准模式 100kHz 正确值：PRESC[31:28]=3 -> 2^3=8 分频 -> tI2CCLK=32ns；
 *   SCLH=140 -> tHIGH=(140+1)*32=4512ns；SCLL=171 -> tLOW=(171+1)*32=5504ns；
 *   周期 10.016us ≈ 99.8kHz；
 *   SCLDEL=8 -> tSU;DAT=288ns(>=250ns)；SDADEL=3 -> tHD;DAT=96ns。
 * 字段：PRESC[31:28] | SCLDEL[23:20] | SDADEL[19:16] | SCLH[15:8] | SCLL[7:0]
 *   = 0x3<<28 | 0x8<<20 | 0x3<<16 | 0x8C<<8 | 0xAB = 0x30838CAB */
#define ES_I2C_TIMING         0x30838CABU
#define ES_I2C_TIMEOUT_MS     100U           /* 单笔 Mem_Write/Read 超时 */
#define ES_I2C_RETRY          2U             /* 保险重试（硬件通常一次即成） */

/*---------------- SAI1A 引脚（I2S 音频数据口）----------------*/
#define ES_SAI_MCLK_GPIO_PORT  GPIOC
#define ES_SAI_MCLK_GPIO_PIN   GPIO_PIN_0
#define ES_SAI_SCK_GPIO_PORT   GPIOC
#define ES_SAI_SCK_GPIO_PIN    GPIO_PIN_6
#define ES_SAI_FS_GPIO_PORT    GPIOE
#define ES_SAI_FS_GPIO_PIN     GPIO_PIN_4
#define ES_SAI_SD_GPIO_PORT    GPIOC
#define ES_SAI_SD_GPIO_PIN     GPIO_PIN_1
#define ES_SAI_GPIO_AF         GPIO_AF6_SAI1

#define ES8388_I2C_ADDR        0x10U          /* 7位地址，CE=0 */
#define ES_SAI_SAMPLE_RATE     48000U         /* BSP SAI 采样率：MCLK = 256 × fs */

/*---------------- 底层接口（签名不变，Inf 层无需改动）----------------*/
void     BSP_ES8388_I2C_Init(void);
uint8_t  BSP_ES8388_I2C_Probe(void);   /* 探测 0x10/0x11，命中自动切换地址；0=成功 */
uint8_t  BSP_ES8388_GetAddr(void);     /* 返回当前使用的 7 位地址 */
uint8_t  BSP_ES8388_WriteReg(uint8_t reg, uint8_t val);
uint8_t  BSP_ES8388_ReadReg(uint8_t reg);

uint8_t  BSP_ES8388_SAI_Init(void);    /* 0=成功；1=时钟配置失败；2=SAI_Init 失败 */
uint8_t  BSP_ES8388_SAI_Transmit(uint16_t *pData, uint32_t len, uint32_t timeout);
void     BSP_ES8388_SAI_DumpStatus(const char *tag);  /* 打印 SAI CR1/SR 实际硬件状态，判定无声根因 */
void     BSP_ES8388_SAI_ClearFlags(void);  /* 清 SAI 错误标志(OVRUDR/FREQ/...)，供播放前归零判定本次 underrun */

/*---------------- SAI DMA 双缓冲（根治阻塞轮询 FIFO underrun）----------------
 * 用 GPDMA1_Channel0 循环链表把 buf0/buf1 交替送往 SAI，DMA 自主取数，
 * 不受 CPU 打日志/被抢占影响。每播完一块，中断回调通过 cb 通知上层
 * （只传刚播完的 buffer 索引，上层在任务上下文填充下一块 PCM）。
 * 回调运行在中断上下文且 NVIC 优先级=5（FreeRTOS 可管理），
 * 上层 cb 内只能用 xTaskXxxFromISR，不得做 sin/printf 等重活。 */
#define ES_SAI_DMA_CH            GPDMA1_Channel0
#define ES_SAI_DMA_IRQn          GPDMA1_Channel0_IRQn
#define ES_SAI_DMA_IRQ_PRIORITY  5U     /* 必须 >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5) */

/* 传输完成回调：bufIndex=刚播完、现在可安全重填的 buffer(0 或 1) */
typedef void (*ES_SAI_DMA_Callback)(uint8_t bufIndex);

uint8_t BSP_ES8388_SAI_DMA_Start(uint16_t *buf0, uint16_t *buf1,
                                  uint32_t framesPerBuf, ES_SAI_DMA_Callback cb);
void    BSP_ES8388_SAI_DMA_Stop(void);
void    BSP_ES8388_SAI_DMA_IRQHandler(void);  /* 供 stm32h5xx_it.c 转调 */
void    BSP_ES8388_SAI_DMA_DumpStatus(const char *tag); /* 打印 GPDMA/SAI 实际状态与中断计数，判定无声 */

#ifdef __cplusplus
}
#endif

#endif /* __BSP_ES8388_H__ */
