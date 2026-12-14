#include "Display_Config.h"
#include "Display_Port.h"
#include "Inf_ST7785_LCD.h"

#if (DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7785)

/*
 * 128x64 单色屏适配层。
 * 显存按页存储：page = y / 8，每页 128 字节。
 */

void DISPLAY_Drv_Init(void)
{
    LCD_Start();
    clear_screen();
}

void DISPLAY_Drv_FlushFrame(const void *pFrame, uint16_t width, uint16_t height)
{
    const uint8_t *pSrc = (const uint8_t *)pFrame;
    uint8_t page;

    if (pSrc == NULL)
    {
        return;
    }

    for (page = 0U; page < (height / 8U); page++)
    {
        uint16_t col;

        start_flag();
        transfer(0x7e);
        transfer(0x00);
        transfer(0x38);
        transfer((uint8_t)(0x40U + page));
        transfer(0xe0);
        transfer(0xf0);
        stop_flag();

        start_flag();
        transfer(0x7e);
        transfer(0x40);
        for (col = 0U; col < width; col++)
        {
            transfer(pSrc[(uint16_t)page * width + col]);
        }
        stop_flag();
    }
}

void DISPLAY_Drv_FlushRect(const void *pFrame, uint16_t width, uint16_t height,
                           uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    const uint8_t *pSrc = (const uint8_t *)pFrame;
    uint16_t pageStart = y0 / 8U;
    uint16_t pageEnd = y1 / 8U;
    uint16_t page;

    if (pSrc == NULL)
    {
        return;
    }
    if (pageEnd >= (height / 8U))
    {
        pageEnd = (height / 8U) - 1U;
    }
    if (x1 >= width)
    {
        x1 = width - 1U;
    }
    if ((pageStart > pageEnd) || (x0 > x1))
    {
        return;
    }

    for (page = pageStart; page <= pageEnd; page++)
    {
        uint16_t col;

        start_flag();
        transfer(0x7e);
        transfer(0x00);
        transfer(0x38);
        transfer((uint8_t)(0x40U + page));
        transfer((uint8_t)(0xe0U | (x0 & 0x0FU)));
        transfer((uint8_t)(0xf0U | ((x0 >> 4) & 0x0FU)));
        stop_flag();

        start_flag();
        transfer(0x7e);
        transfer(0x40);
        for (col = x0; col <= x1; col++)
        {
            transfer(pSrc[page * width + col]);
        }
        stop_flag();
    }
}

void DISPLAY_Drv_DisplayOff(void)
{
    /* 单色屏无独立显示开关命令，保持空实现以统一接口 */
    (void)0;
}

#endif /* DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7785 */
