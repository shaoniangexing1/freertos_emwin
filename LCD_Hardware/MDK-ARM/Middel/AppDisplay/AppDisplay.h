#ifndef APPDISPLAY_H
#define APPDISPLAY_H

#include "AppDisplay_Config.h"
#include <stdint.h>

/*
 * 应用显示中间层（Application Display Abstraction）
 *
 * 设计目标：
 *   1. app.c 与页面管理器只依赖本文件的抽象接口，不再直接 include GUI.h/WM.h/DIALOG.h；
 *   2. emWin 相关调用全部收敛到 AppDisplay_EMWIN.c；
 *   3. LVGL 预留 AppDisplay_LVGL.c，后续只需在 AppDisplay_Config.h 改宏即可切换；
 *   4. 物理屏幕（ST7789/ST7785）仍由 Middel/Display 层负责，本层只调用统一刷新接口。
 */

/* 用整数承载不同框架的窗口/对象句柄：emWin 是 WM_HWIN，LVGL 是指针。 */
typedef intptr_t AppDisplayHandle;
#define APP_DISPLAY_HANDLE_INVALID  ((AppDisplayHandle)0)

typedef AppDisplayHandle (*AppDisplayCreateFunc)(void);

/*
 * 与框架无关的输入事件。
 * 保留 GUI_KEY/GUI_MODBUS 兼容宏，旧业务代码无需立即改名。
 */
typedef enum
{
    APP_DISPLAY_EVENT_KEY = 0,
    APP_DISPLAY_EVENT_MODBUS,
    APP_DISPLAY_EVENT_COUNT
} AppDisplayEventType;

typedef struct
{
    uint8_t event_status;
    AppDisplayEventType type;
    uint8_t event;      /* GestureType：短按/长按/滑动等 */
    uint8_t data_v;
    int x;
    int y;
} AppDisplayEvent;

typedef AppDisplayEvent EventMsg;
typedef AppDisplayEventType EventType;

#define GUI_KEY    APP_DISPLAY_EVENT_KEY
#define GUI_MODBUS APP_DISPLAY_EVENT_MODBUS

/*
 * 用户自定义消息号。emWin 适配层把它作为 MY_WM_KEY 发给当前窗口；
 * LVGL 适配层后续可映射为 LV_EVENT_USER 或自定义事件码。
 */
#define APP_DISPLAY_KEY_MESSAGE_ID  0x0500U

/*===============================================================
 * 页面 ID：页面管理器与应用显示层共用。
 *
 * 1/2/3 是左右滑动序列中的三个可见界面（与界面顺序编号一致）：
 *   1 = FRAME   图片页1
 *   2 = WINDOW  图片页2
 *   3 = CHINESE 文字/中文页（FontStore XBF 字库）
 * EDIT 编辑页设计上隐藏、不参与左右滑，排在最后用 4。
 * 新增页面需同步更新 gFactoryScreens[] 与左右滑的两张顺序表。
 *===============================================================*/
#define APP_SCREEN_ID_FRAME      1U
#define APP_SCREEN_ID_WINDOW     2U
#define APP_SCREEN_ID_CHINESE    3U
#define APP_SCREEN_ID_EDIT       4U
#define APP_SCREEN_COUNT_DEFAULT 4

/*===============================================================
 *  应用显示框架生命周期
 *===============================================================*/

/* 初始化 UI 框架与显示驱动绑定（emWin: GUI_Init + LCD_X_Config） */
void AppDisplay_Init(void);

/* GUI 初始化完成后的框架相关准备（emWin: 设置桌面窗口回调） */
void AppDisplay_OnReady(void);

/* 根据 screenId 返回对应框架的页面创建函数 */
AppDisplayCreateFunc AppDisplay_GetScreenCreateFunc(uint32_t screenId);

/* 处理 UI 事件/动画。pUpdated 非空时累加“本轮是否发生绘制更新” */
int AppDisplay_Process(int *pUpdated);

/* 把 UI 显存刷新到物理屏幕（内部调用 Display 层） */
void AppDisplay_Flush(void);

/*===============================================================
 *  窗口/控件操作（供页面管理器与页面代码使用）
 *===============================================================*/

void AppDisplay_DeleteWindow(AppDisplayHandle hWindow);
void AppDisplay_InvalidateWindow(AppDisplayHandle hWindow);

/* 把触摸手势转换为当前框架能识别的事件，投递给当前页面 */
void AppDisplay_SendKeyEvent(AppDisplayHandle hWindow, uint8_t event, int x, int y);

/* 局部刷新：emWin 下按控件矩形调用 DISPLAY_FlushRect */
void AppDisplay_RefreshWidgetRect(AppDisplayHandle hItem, int padding);
void AppDisplay_RefreshMultiWidgetRect(const AppDisplayHandle *pItems, int count, int padding);

#endif /* APPDISPLAY_H */
