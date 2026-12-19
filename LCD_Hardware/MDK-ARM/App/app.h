#ifndef __APP_H__
#define __APP_H__

/*
 * 应用层公共头文件。
 *
 * 职责：
 *   1. 页面管理器类型定义与公共 API；
 *   2. 所有 FreeRTOS 任务的宏（栈大小 / 优先级 / 句柄）与任务入口声明，
 *      集中于此，方便统一查看与调整；
 *   3. 任务需要调用的页面管理接口（所有任务实现集中在 app.c）。
 *
 * 应用框架依赖已收敛到 AppDisplay.h：本文件不 include GUI.h / WM.h / DIALOG.h，
 * 因此切换 emWin/LVGL 不需要修改 app.h。
 */

#include "AppDisplay.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include "Inf_Touch_gesture.h"
#include "IWDG.h"
#include "stdio.h"
#include "stm32h5xx_hal_flash.h"

extern void SPI2_Init_Set_Prescaler(uint32_t prescaler);

/*===============================================================
 *  任务配置：栈大小 / 优先级 / 句柄（集中定义）
 *===============================================================*/

/* LCD 显示任务（含页面管理驱动） */
#define LCD_TASK_STACK_SIZE          8194U
#define LCD_TASK_PRIORITY            2U
#define APP_SWITCH_QUEUE_LENGTH      8U   /* 切页请求队列长度 */

/* 触摸采样任务 */
#define TOUCH_TASK_STACK_SIZE        2048U
#define TOUCH_TASK_PRIORITY          3U
#define TOUCH_SAMPLE_INTERVAL_MS     10U

/* 蜂鸣器播放任务（有源蜂鸣器生日歌节奏版） */
#define APP_BEEP_TASK_STACK_SIZE     512U
#define APP_BEEP_TASK_PRIORITY       1U
#define APP_BEEP_AUTO_PLAY_ON_BOOT   1    /* 上电自动播放一遍：1=播放，0=不播 */

/* ES8388 音乐播放任务（无源喇叭生日歌真旋律版） */
#define APP_MUSIC_TASK_STACK_SIZE    1024U
/* 低风险验证：音乐任务的阻塞轮询送数期间必须持续给 SAI FIFO 喂数据，
 * 优先级需高于 LCD(2)/Touch(3)，否则被抢占 >83us 就会 FIFO underrun。
 * 原值 1（最低）是滋滋声的可疑原因之一，临时提到 4 验证；若证实再改 DMA。 */
#define APP_MUSIC_TASK_PRIORITY      4U
#define APP_MUSIC_AUTO_PLAY_ON_BOOT  1    /* 上电自动播放一遍：1=播放，0=不播 */
/* 播放热路径日志开关统一在 Com/ES8388_Debug.h 的 ES8388_PLAY_LOG，App/BSP 共用 */

/* 诊断模式：排查"只有 pop 声无音乐"时，用持续单音一锤定音判定链路。
 *   0 = 正常生日歌旋律（默认）
 *   1 = 持续 1kHz 满幅单音 5 秒（能听到 → PCM/CODEC/功放链路正常，问题在旋律数据；
 *       仍只有 pop → 锁定时钟/MCLK/硬件输出级）
 *   2 = 持续方波直流跳变 5 秒（听不到 → 硬件链路/功放问题）
 * 判定完改回 0。 */
#ifndef APP_MUSIC_DIAG_MODE
/* 诊断完成（单音已能持续出声 → underrun 根因证实），切回生日歌旋律。
 * 若又要排查硬件链路，临时改回 1/2，判定完务必改回 0。 */
#define APP_MUSIC_DIAG_MODE  0
#endif

/* 高可闻度音阶判定（用户 14:42 反馈"300ms 完全听不出来"）。
 *   1 = 走 DMA 双缓冲依次播：① 1kHz 连续基准长音 2s（复刻唯一明确出声过的
 *       内容，作链路/听感校准）；② C 大调 1~7（523~988Hz）每音 600ms、
 *       间隔 100ms。波形为带限方波（基频+3/5 次谐波）。
 *   0 = 正常走 DMA 生日歌（15:20 用户"有旋律了"，判定完成，切回默认值）。
 * 需要再复核链路时置 1。 */
#ifndef APP_MUSIC_BEEP_TEST
#define APP_MUSIC_BEEP_TEST  0
#endif

/* 生日歌整体音调倍率（等比移调，音程关系不变，仍是同一首旋律）。
 * 原曲 G4~G5 = 392~784Hz；用户 15:20 反馈"声音有点低"，
 * 而实测可听清的音阶是 523~988Hz，故把旋律整体抬到该区间。
 *   1.0F = 原调（偏低沉）；1.3F = 510~1019Hz（贴合实测 523~988Hz 可听清区间）；
 *   1.5F = 588~1176Hz（15:24~15:47 & 19:13 定版：唯一明确"旋律是有的"基准点）；
 *   1.7F = 666~1333Hz（15:47 版，反馈"比刚才更低了"）；
 *   2.0F = 784~1568Hz（15:58 版，反馈"完全没有旋律了声音也更小"）。
 * 三轮实验结论：音调越高听感越差，1.5 最优，**不要再往上调**。
 * 只影响 App_Music_GenSelectNote 的 g->freq，不改音符表。 */
#ifndef APP_MUSIC_FREQ_SCALE
#define APP_MUSIC_FREQ_SCALE  1.5F
#endif

/* 生日歌 PCM 波形参数（所有可调旋钮集中在 app.h，一处修改）。
 * 模拟端音量 ES8388_SetVolume(30)=0dB 已是本板实测上限（33 会无声）；
 * 19:09 查手册+原理图确认：模拟输出满幅 1.0Vrms、MD8002 增益≈7.1 板上固定、
 * 数字音量/混音器/LOUT2VOL 全 0dB，软件侧只剩数字波形 RMS 这一级。
 *
 * 19:13 定版：满幅硬削顶方波（WaveShape=1），RMS 1.0 —— 数字域响度上限。
 * 19:31 续：用户仍想更响，但数字域已无增益余量（再提只会削顶/回绕），
 * 故改从"音头/频率"提主观响度（不改峰值、不改音量寄存器）：
 *   音符包络：每音符末段线性淡出 + 起始相位归零（去连续音连成一片），
 *             让每个音符起音更"脆"，主观更响；幅度仍为满幅方波。
 *   频率：FREQ_SCALE 1.5 保持（三轮实验已证 1.5 最优，勿动）。
 *   WaveShape : 0 = 带限方波（基准，0.30/0.15 谐波，RMS 0.776）
 *               1 = 满幅硬削顶方波（**当前定版**，sign(sin)，RMS 1.0）
 *   AMPLITUDE : 32767/32767 ≈ 0.00dBFS（硬方波无峰值余量问题，取满幅）
 *   H3/H5/NORM: 仅 WaveShape=0 时使用。
 *     0.30/0.15 → 峰值 0.880 → 归一 1/0.9   （基准）
 *     0.36/0.18 → 峰值 0.951 → 归一 1/0.951 （15:47 实验版，已证更差）
 * 硬方波说明：500~1750Hz 基频下失真主要落在 3/5 次谐波（听感"响而方"），
 * 顶到满幅不削顶、int16 不溢出。 */
#ifndef APP_MUSIC_WAVE_SHAPE
#define APP_MUSIC_WAVE_SHAPE  1
#endif
#ifndef APP_MUSIC_PCM_AMPLITUDE
#define APP_MUSIC_PCM_AMPLITUDE  32767.0F
#endif
#ifndef APP_MUSIC_WAVE_H3
#define APP_MUSIC_WAVE_H3  0.30F
#endif
#ifndef APP_MUSIC_WAVE_H5
#define APP_MUSIC_WAVE_H5  0.15F
#endif
#ifndef APP_MUSIC_WAVE_NORM
#define APP_MUSIC_WAVE_NORM  (1.0F / 0.9F)
#endif

/* 音符包络（19:31 新增）：每音符末段线性淡出，配合起始相位归零形成"断开
 * 的颗粒感"，是数字域 RMS 已顶满后提升主观响度/清晰度唯一安全的一招。
 * 0 = 关闭（退回 19:13 的连续方波）；12 = 淡出 12ms（约 1/3 拍，听感自然）。
 * 幅度上限不变（仍 32767），不会削顶。 */
#ifndef APP_MUSIC_NOTE_GAP_MS
#define APP_MUSIC_NOTE_GAP_MS  12U
#endif

/* 阻塞送数对照路径开关：A/B 对照已完成（DMA 路径能出声），默认关闭。
 * 需要再复刻"已验证出声的阻塞参考点"时置 1，会与 DMA 路径一起依次播放。 */
#ifndef APP_MUSIC_BEEP_BLOCKING
#define APP_MUSIC_BEEP_BLOCKING  0
#endif

/* 任务句柄（全局，供任务通知/管理使用） */
extern TaskHandle_t LCD_Task_Handler;
extern TaskHandle_t TOUCH_Task_Handler;
extern TaskHandle_t App_Beep_Task_Handler;
extern TaskHandle_t App_Music_Task_Handler;

/*===============================================================
 *  任务入口（实现在 app.c）
 *===============================================================*/
void LCD_task(void *pvParameters);
void Touch_task(void *pvParameters);
void App_Beep_Task(void *pvParameters);
void App_Music_Task(void *pvParameters);

/* 蜂鸣器业务 API（实现在 app.c） */
void App_Beep_PlayBirthday(void);
void App_Beep_RequestPlay(void);

/* ES8388 音乐播放业务 API（实现在 app.c） */
void App_Music_PlayBirthday(void);
void App_Music_RequestPlay(void);

/*===============================================================
 *  页面管理器 — 循环链表
 *===============================================================*/

typedef struct AppScreenNode
{
    uint32_t screenId;
    AppDisplayCreateFunc create;
    uint8_t isHidden;              /* 1: 前后翻页时跳过；0: 正常参与翻页 */
    struct AppScreenNode *prev;
    struct AppScreenNode *next;
} AppScreenNode;

typedef struct
{
    uint32_t screenId;
    uint8_t isHidden;
} AppScreenFactoryItem;

/* 页面 ID 与默认数量由 AppDisplay.h 统一定义 */
extern const AppScreenFactoryItem gFactoryScreens[APP_SCREEN_COUNT_DEFAULT];

/*------------------------------ 公共 API ------------------------------*/

void app_start(void);

/* 页面注册 */
BaseType_t App_RegisterScreen(AppScreenNode *pNode, uint32_t screenId, AppDisplayCreateFunc create);

/*===============================================================
 *  页面管理接口 —— 供本文件内任务调用
 *  实现在 app.c；这些是 App 层内部协作接口，不外跨层。
 *===============================================================*/
void App_RegisterDefaultScreens(void);
void App_BuildFactoryDefaultList(void);
AppScreenNode *App_FindNodeById(uint32_t screenId);
void App_SyncSwipeIndex(const AppScreenNode *pNode);
void App_ProcessScreenSwitch(uint32_t notifyValue);
BaseType_t App_SwitchBySwipe(int direction);
void OnGestureDetected(GestureType type, int x, int y);

/* 页面管理共享状态（LCD 任务与手势回调读写） */
extern AppScreenNode *gpCurrentScreen;
extern AppDisplayHandle hPublicScreen;
extern QueueHandle_t gSwitchQueueHandle;
extern QueueHandle_t AppInputQueueHandle;

#endif /* __APP_H__ */
