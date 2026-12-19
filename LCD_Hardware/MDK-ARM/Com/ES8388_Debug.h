#ifndef __ES8388_DEBUG_H__
#define __ES8388_DEBUG_H__

/*
 * ES8388 音频链路统一调试日志（VOFA 文本模式 / USART1 PA9-PA10 115200）
 *
 * 用法：全工程只改下面的 ES8388_DEBUG 总开关即可
 *   1 = 打开所有音频链路日志（I2C / SAI / 寄存器 / 播放流程）
 *   0 = 关闭，ES_DBG 展开为空，不产生任何代码与字符串开销
 *
 * 也可在编译命令行 -D ES8388_DEBUG=0 覆盖，无需改本文件。
 * 需要更细粒度时，可在具体层用 #if ES8388_DEBUG 包住附加打印。
 */
#ifndef ES8388_DEBUG
#define ES8388_DEBUG 1
#endif

#if ES8388_DEBUG
#include <stdio.h>
/* 串口重定向的 printf：带 \r\n 便于 VOFA/串口助手分行 */
#define ES_DBG(...)  do { printf(__VA_ARGS__); printf("\r\n"); } while (0)
#else
#define ES_DBG(...)  ((void)0)
#endif

/* 播放热路径专用日志开关（低风险验证用）。
 * printf 走 USART1 轮询，单行 5~7ms，远大于 SAI FIFO 排空时间(~83us)。
 * 播放期间若在每个 PCM 块之间打日志，CPU 会被串口阻塞而无法喂 FIFO，
 * 造成 OVRUDR(FIFO 下溢) —— 表现为滋滋声而非连续音乐。
 *   1 = 保留 note/progress 详细日志（正常开发调试）
 *   0 = 静默播放热路径日志（验证 underrun 假说，推荐）
 * 注意：初始化/播放开始结束/寄存器快照等"非热路径"日志不受此开关影响，
 * 仍由上面的 ES8388_DEBUG 控制，便于判定。 */
#ifndef ES8388_PLAY_LOG
/* 滴滴对照版含阻塞 HAL_SAI_Transmit 路径，热路径必须静默：
 * BSP 的 TX progress / App 的 refill 日志一旦每几十块 printf 一次(5~7ms)，
 * 就会让 SAI FIFO(83us) 断供 → 滋滋声，破坏"复刻出声参考点"的前提。
 * 上一轮已用日志证明 DMA 段 50ms refill 正常，本轮靠听感判定即可。 */
#define ES8388_PLAY_LOG 0
#endif
#if (ES8388_DEBUG && ES8388_PLAY_LOG)
#define ES_PLAY_DBG(...) do { printf(__VA_ARGS__); printf("\r\n"); } while (0)
#else
#define ES_PLAY_DBG(...) ((void)0)
#endif

#endif /* __ES8388_DEBUG_H__ */
