#ifndef __APP_H__
#define __APP_H__

#include "Inf_ST7785_LCD.h"
#include "queue.h"
#include "ComGlobal.h"
#include "GUI.h"
#include "IWDG.h"
#include "stdio.h"
#include "WM.h"
#include "Inf_Touch_gesture.h"
#include "DIALOG.h"
#include "stm32h5xx_hal_flash.h"

extern void SPI2_Init_Set_Prescaler(uint32_t prescaler);

/*===============================================================
 *  页面管理器 — 循环链表 + Flash 持久化
 *===============================================================*/

typedef WM_HWIN (*AppScreenCreateFunc)(void);

typedef struct AppScreenNode
{
    uint32_t screenId;
    AppScreenCreateFunc create;
    uint8_t isHidden;              /* 1: 前后翻页时跳过；0: 正常参与翻页 */
    struct AppScreenNode *prev;
    struct AppScreenNode *next;
} AppScreenNode;

typedef struct
{
    uint32_t screenId;
    uint8_t isHidden;
} AppScreenFactoryItem;

/*------------------------------ Flash 布局 ------------------------------*/

#define APP_FLASH_MAGIC          0xA5C33E7BU
#define APP_FLASH_VERSION        0x0100U

#define APP_SCREEN_ID_FRAME      1U
#define APP_SCREEN_ID_WINDOW     2U
#define APP_SCREEN_ID_EDIT       3U
#define APP_SCREEN_COUNT_DEFAULT 3

typedef struct
{
    uint32_t magic;
    uint16_t version;
    uint16_t screenCount;
    uint32_t screenIds[1]; /* 至少存 1 个，后续以实际 screenCount 为准 */
} AppScreenFlashData;

#define APP_FLASH_ADDR           0x08040000UL
#define APP_FLASH_TOTAL_SIZE     0x00040000UL
#define APP_FLASH_DATA_SIZE      (sizeof(AppScreenFlashData) + 4 * (APP_SCREEN_COUNT_DEFAULT - 1))

extern const AppScreenFactoryItem gFactoryScreens[APP_SCREEN_COUNT_DEFAULT];

/*------------------------------ 公共 API ------------------------------*/

void app_start(void);

void GUI_RefreshWidgetRect(WM_HWIN hItem, int padding);
void GUI_RefreshMultiWidgetRect(const WM_HWIN *pItems, int count, int padding);

/* 页面注册与切换（供 GUI 回调使用） */
BaseType_t App_RegisterScreen(AppScreenNode *pNode, uint32_t screenId, AppScreenCreateFunc create);
BaseType_t App_SwitchToScreenById(uint32_t screenId);
BaseType_t App_SwitchToNextScreen(void);
BaseType_t App_SwitchToPrevScreen(void);

/* 运行时链表操作 */
uint32_t App_GetRegisteredCount(void);
void App_SaveCurrentToFlash(void);

/* 外部引用（由链接器提供） */
extern TaskHandle_t LCD_Task_Handler;

#define LCD_NOTIFY_SWITCH_TO_FRAME   1U
#define LCD_NOTIFY_SWITCH_TO_WINDOW  2U

#endif /* __APP_H__ */
