#include "GUI.h"
#include "LCD.h"
#include "Display_Config.h"
#include "Display_Port.h"

/*
 * 统一显存与调度入口。
 * 原来 LCDConf.c 中的显存定义搬到这里，emWin 驱动仍通过
 * gui_vram_st7789 / gui_vram 访问，兼容性保持不变。
 */
#if (DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7789)
static U16 s_frameBuffer[DISPLAY_WIDTH * DISPLAY_HEIGHT];
U16 *gui_vram_st7789 = s_frameBuffer;
U8  *gui_vram = (U8 *)s_frameBuffer;
#else
static U8 s_frameBuffer[DISPLAY_WIDTH * (DISPLAY_HEIGHT / 8U)];
U8  *gui_vram = s_frameBuffer;
U16 *gui_vram_st7789 = (U16 *)s_frameBuffer;
#endif

void DISPLAY_Init(void)
{
    DISPLAY_Drv_Init();

    LCD_SetVRAMAddrEx(0, (void *)s_frameBuffer);
    LCD_SetSizeEx(0, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    LCD_SetVSizeEx(0, DISPLAY_WIDTH, DISPLAY_HEIGHT);
}

void *DISPLAY_GetFrameBuffer(void)
{
    return (void *)s_frameBuffer;
}

uint16_t DISPLAY_GetWidth(void)
{
    return DISPLAY_WIDTH;
}

uint16_t DISPLAY_GetHeight(void)
{
    return DISPLAY_HEIGHT;
}

void DISPLAY_FlushFrame(void)
{
    DISPLAY_Drv_FlushFrame((const void *)s_frameBuffer, DISPLAY_WIDTH, DISPLAY_HEIGHT);
}

void DISPLAY_FlushRect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    if ((x0 > x1) || (y0 > y1))
    {
        return;
    }
    if (x1 >= DISPLAY_WIDTH)
    {
        x1 = DISPLAY_WIDTH - 1U;
    }
    if (y1 >= DISPLAY_HEIGHT)
    {
        y1 = DISPLAY_HEIGHT - 1U;
    }
    if ((x0 > x1) || (y0 > y1))
    {
        return;
    }

    DISPLAY_Drv_FlushRect((const void *)s_frameBuffer, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                          x0, y0, x1, y1);
}

void DISPLAY_DisplayOff(void)
{
    DISPLAY_Drv_DisplayOff();
}
