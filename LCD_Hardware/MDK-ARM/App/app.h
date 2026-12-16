#ifndef __APP_H__
#define __APP_H__

/*
 * 页面管理器头文件。
 *
 * 应用框架依赖已收敛到 AppDisplay.h：
 *   本文件不再 include GUI.h / WM.h / DIALOG.h，
 *   因此切换 emWin/LVGL 不需要修改 app.h。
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
 *  页面管理器 — 循环链表 + Flash 持久化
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


/* 外部引用（由链接器提供） */
extern TaskHandle_t LCD_Task_Handler;


#endif /* __APP_H__ */
