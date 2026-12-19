#ifndef __COMGLOBAL_H__
#define __COMGLOBAL_H__

/*
 * 全局兼容头文件。
 *
 * EventType/EventMsg 已迁移到 AppDisplay.h，应用层和触摸层不再依赖 emWin；
 * 本文件保留 emWin 控件相关声明，供现有 emWin 页面代码继续使用。
 */

#include "AppDisplay.h"
#include "Display_Config.h"
#include "WM.h"
#include "FRAMEWIN.h"
#include "TEXT.h"
#include "EDIT.h"
#include "stdio.h"
#include "DIALOG.h"
#include "stm32h562xx.h"
#include "iwdg.h"
#include "FreeRTOS.h"
#include "task.h"

#define HARDWARE_VERSION               "V1.0.0"
#define SOFTWARE_VERSION               "V0.1.0"

/* 屏幕选择已统一到 Display_Config.h，兼容宏由该头文件提供 */

typedef enum{
    BMP,
    JPEG,
    GIF,
    DTA,
    PNG
}ImageType;

/* EventType / EventMsg 现在来自 AppDisplay.h */

/*********************************************************************
 *
 *  手势类型定义
 *
 *********************************************************************/
typedef enum {
    GESTURE_NONE = 0,      // 无手势
    GESTURE_SHORT_PRESS,   // 短按
    GESTURE_LONG_PRESS,    // 长按
    GESTURE_SWIPE_LEFT,    // 左滑
    GESTURE_SWIPE_RIGHT,   // 右滑
    GESTURE_SWIPE_UP,      // 上滑
    GESTURE_SWIPE_DOWN     // 下滑
} GestureType;

/* emWin 自定义消息号，数值与应用层抽象层保持一致 */
#define MY_WM_KEY  APP_DISPLAY_KEY_MESSAGE_ID

WM_HWIN EditModule_Create(void);
void Emwin_Show_Image(char* File_src,ImageType type,U8 x,U8 y);
WM_HWIN emwin_CreateFramewin_Button(void);
WM_HWIN emwin_CreateWindow_Button(void);
WM_HWIN emwin_CreateChineseDisplay(void);  /* 中文页（GUI_Chinese_Display.c），后加页面易漏此声明 */

void set_fatherwin(void);

extern GUI_CONST_STORAGE GUI_BITMAP bmbackgraund;
extern GUI_CONST_STORAGE GUI_BITMAP bmbackgraound2;

#endif /* __COMGLOBAL_H__ */
