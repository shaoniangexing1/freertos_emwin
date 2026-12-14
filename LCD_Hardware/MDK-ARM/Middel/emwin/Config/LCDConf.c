#include "GUI.h"
#include "LCD.h"
#include "GUIConf.h"
#include "LCDConf.h"
#include "Display_Config.h"
#include "Display_Port.h"

/*
 * emWin 与显示抽象层之间的胶水层。
 * 具体屏幕初始化、显存和刷新均由 Display 层负责，
 * 本文件不再包含任何针对某块屏幕的 #if 分支。
 */

void LCD_X_Config(void)
{
    DISPLAY_Init();
}

int LCD_X_DisplayDriver(unsigned LayerIndex, unsigned Cmd, void *pData)
{
    (void)LayerIndex;
    (void)pData;

    switch (Cmd)
    {
    case LCD_X_INITCONTROLLER:
        return 0;

    case LCD_X_SHOWBUFFER:
        DISPLAY_FlushFrame();
        return 0;

    case LCD_X_OFF:
        DISPLAY_DisplayOff();
        return 0;

    default:
        return -1;
    }
}
