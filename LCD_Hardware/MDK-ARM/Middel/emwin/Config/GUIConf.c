#include "GUI.h"
#include "ComGlobal.h"
#include "stdlib.h"
#include "Display_Config.h"

/*
 * emWin 内存与显示驱动绑定。
 * 驱动类型和颜色格式由 Display_Config.h 统一给出，切换屏幕无需改本文件。
 */

extern const GUI_DEVICE_API DISPLAY_GUI_DRIVER_NAME;

#define USE_EXRAM 0

void GUI_X_Config(void)
{
    static U32 aMemory[GUI_NUMBYTES / 4];
    GUI_ALLOC_AssignMemory(aMemory, GUI_NUMBYTES);

    GUI_DEVICE_CreateAndLink(&DISPLAY_GUI_DRIVER_NAME, DISPLAY_GUI_COLOR_MODE, 0, 0);
    LCD_SetSizeEx(0, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    LCD_SetVSizeEx(0, DISPLAY_WIDTH, DISPLAY_HEIGHT);
}
