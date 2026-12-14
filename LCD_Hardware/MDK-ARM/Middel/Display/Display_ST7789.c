#include "GUI.h"
#include "spi.h"
#include "Inf_ST7789_LCD.h"
#include "Display_Config.h"
#include "Display_Port.h"

#if (DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7789)

/*
 * ST7789 适配层。
 *
 * 原实现每刷一行都重新发送 CASET/RASET/RAMWR 并翻转 CS，240 行会带来
 * 明显的逐行刷新感。这里改为：
 *   1. 整帧只设置一次地址窗口；
 *   2. CS 在整个帧传输期间保持低电平；
 *   3. 按块搬运转置后的数据，减少 HAL_SPI_Transmit 调用次数。
 *
 * 坐标映射保持与原代码一致：逻辑 (x, y) -> 面板 (column=y, row=x)。
 */

static uint8_t s_txBuffer[DISPLAY_FLUSH_ROWS * DISPLAY_WIDTH * 2U];

static void FillTransposedRows(const U16 *pFrame, uint16_t width,
                               uint16_t rowStart, uint16_t rows)
{
    uint8_t *pOut = s_txBuffer;
    uint16_t r;
    uint16_t c;

    for (r = 0U; r < rows; r++)
    {
        for (c = 0U; c < width; c++)
        {
            U16 color = pFrame[(uint32_t)c * width + (rowStart + r)];
            *pOut++ = (uint8_t)(color >> 8);
            *pOut++ = (uint8_t)(color & 0xFFU);
        }
    }
}

void DISPLAY_Drv_Init(void)
{
    ST7789_LCD_Init();
}

void DISPLAY_Drv_FlushFrame(const void *pFrame, uint16_t width, uint16_t height)
{
    const U16 *pSrc = (const U16 *)pFrame;
    uint16_t rowStart;

    if ((pSrc == NULL) || (width == 0U) || (height == 0U))
    {
        return;
    }

    ST7789_LCD_Address_Set(0U, 0U, (uint16_t)(width - 1U), (uint16_t)(height - 1U));

    LCD_ST7789_DCorRS_HIGH;
    LCD_ST7789_CS_LOW;
    for (rowStart = 0U; rowStart < height; rowStart += DISPLAY_FLUSH_ROWS)
    {
        uint16_t rows = height - rowStart;
        if (rows > DISPLAY_FLUSH_ROWS)
        {
            rows = DISPLAY_FLUSH_ROWS;
        }

        FillTransposedRows(pSrc, width, rowStart, rows);
        (void)HAL_SPI_Transmit(&hspi2, s_txBuffer, (uint16_t)(rows * width * 2U), 100U);
    }
    LCD_ST7789_CS_HIGH;
}

void DISPLAY_Drv_FlushRect(const void *pFrame, uint16_t width, uint16_t height,
                           uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    const U16 *pSrc = (const U16 *)pFrame;
    uint16_t row;

    if ((pSrc == NULL) || (width == 0U) || (height == 0U))
    {
        return;
    }
    if ((x0 >= width) || (y0 >= height))
    {
        return;
    }
    if (x1 >= width)
    {
        x1 = width - 1U;
    }
    if (y1 >= height)
    {
        y1 = height - 1U;
    }

    /* 逻辑 x 对应面板 row，逻辑 y 对应面板 column */
    ST7789_LCD_Address_Set(y0, x0, y1, x1);

    LCD_ST7789_DCorRS_HIGH;
    LCD_ST7789_CS_LOW;
    for (row = x0; row <= x1; row += DISPLAY_FLUSH_ROWS)
    {
        uint16_t rows = (uint16_t)(x1 - row + 1U);
        uint8_t *pOut = s_txBuffer;
        uint16_t r;
        uint16_t c;

        if (rows > DISPLAY_FLUSH_ROWS)
        {
            rows = DISPLAY_FLUSH_ROWS;
        }

        for (r = 0U; r < rows; r++)
        {
            for (c = y0; c <= y1; c++)
            {
                U16 color = pSrc[(uint32_t)c * width + (row + r)];
                *pOut++ = (uint8_t)(color >> 8);
                *pOut++ = (uint8_t)(color & 0xFFU);
            }
        }
        (void)HAL_SPI_Transmit(&hspi2, s_txBuffer,
                               (uint16_t)(rows * (y1 - y0 + 1U) * 2U), 100U);
    }
    LCD_ST7789_CS_HIGH;
}

void DISPLAY_Drv_DisplayOff(void)
{
    ST7789_LCD_DisplayOff();
}

#endif /* DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7789 */
