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

/* 任务句柄（全局，供任务通知/管理使用） */
extern TaskHandle_t LCD_Task_Handler;
extern TaskHandle_t TOUCH_Task_Handler;
extern TaskHandle_t App_Beep_Task_Handler;

/*===============================================================
 *  任务入口（实现在 app.c）
 *===============================================================*/
void LCD_task(void *pvParameters);
void Touch_task(void *pvParameters);
void App_Beep_Task(void *pvParameters);

/* 蜂鸣器业务 API（实现在 app.c） */
void App_Beep_PlayBirthday(void);
void App_Beep_RequestPlay(void);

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
