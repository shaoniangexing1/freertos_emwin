#ifndef __COMGLOBAL_H__
#define __COMGLOBAL_H__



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


#define COM_LCD_BSP_ST7789  0 //240*240电容屏
#define COM_LCD_BSP_ST7785  1 //128*64单色屏

#define LCD_SELECT  COM_LCD_BSP_ST7789

typedef enum{
    BMP,
    JPEG,
    GIF,
    DTA,
    PNG
}ImageType;

typedef enum{
	GUI_KEY,
	GUI_MODBUS
}EventType;

// 事件结构体
typedef struct {
		uint8_t event_status;
    EventType type;
    uint8_t event;  //事件，长按短按，接受发送等  
	  uint8_t data_v;
    int x;             // 触摸X
    int y;             // 触摸Y
} EventMsg;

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

#define MY_WM_KEY  (WM_USER+0x100)

WM_HWIN EditModule_Create(void);
void Emwin_Show_Image(char* File_src,ImageType type,U8 x,U8 y);
WM_HWIN emwin_CreateFramewin_Button(void);
WM_HWIN emwin_CreateWindow_Button(void);


void set_fatherwin(void);


extern GUI_CONST_STORAGE GUI_BITMAP bmbackgraund;

extern GUI_CONST_STORAGE GUI_BITMAP bmbackgraound2;



#endif /* __COMGLOBAL_H__ */
