#include "GUI.h"
#include "spi.h"
#include "Inf_ST7789_LCD.h"
#include "Display_Config.h"
#include "Display_Port.h"

#if (DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7789)

/*
 * ST7789 适配层（杜邦线信号完整性优化版）。
 *
 * 坐标映射保持原样：逻辑 (x, y) -> 面板 (column=y, row=x)。
 *
 * 时序要点（实测结论，勿随意合并命令）：
 *   1. CASET/RASET/RAMWR 之间必须各自 CS 拉高一次作为命令结束标志。
 *      曾尝试把三条命令合并到单次 CS 事务，结果花屏从"偶发"变成"必发"，
 *      说明该模块依赖 CS 上升沿锁存命令，合并会破坏协议解析。
 *   2. 每个 CS/DC 翻转后插入 NOP 建立时间，消除杜邦线慢边沿造成的偶发误码。
 *   3. 像素数据阶段 CS 保持低、DC 保持高，连续发完一个分块。
 */

static uint8_t s_txBuffer[DISPLAY_FLUSH_ROWS * DISPLAY_WIDTH * 2U];

/* 把配置里的分频数值映射成 HAL 宏，避免在头文件依赖 HAL 定义 */
static uint32_t ST7789_GetPrescaler(uint32_t div)
{
    switch (div)
    {
    case 2U:  return SPI_BAUDRATEPRESCALER_2;
    case 4U:  return SPI_BAUDRATEPRESCALER_4;
    case 8U:  return SPI_BAUDRATEPRESCALER_8;
    case 16U: return SPI_BAUDRATEPRESCALER_16;
    case 32U: return SPI_BAUDRATEPRESCALER_32;
    case 64U: return SPI_BAUDRATEPRESCALER_64;
    default:  return SPI_BAUDRATEPRESCALER_8;
    }
}

/* CS/DC 翻转后的建立时间，杜邦线长线时不可省 */
static void ST7789_LineSettle(void)
{
    uint32_t i;
    for (i = 0U; i < DISPLAY_CS_SETUP_NOP; i++)
    {
        __NOP();
    }
}

/* 发送一条命令：每条命令单独占用一次 CS 事务，边沿后留建立时间 */
static void ST7789_SendCmd(uint8_t cmd)
{
    LCD_ST7789_CS_HIGH;
    ST7789_LineSettle();
    LCD_ST7789_DCorRS_LOW;
    ST7789_LineSettle();
    LCD_ST7789_CS_LOW;
    ST7789_LineSettle();
    (void)HAL_SPI_Transmit(&hspi2, &cmd, 1U, 100U);
    ST7789_LineSettle();
    LCD_ST7789_CS_HIGH;
    ST7789_LineSettle();
}

/* 发送一个 16 位参数：CASET/RASET 的每个参数单独一次 CS 事务 */
static void ST7789_SendData16(uint16_t dat)
{
    uint8_t param[2];

    param[0] = (uint8_t)(dat >> 8);
    param[1] = (uint8_t)(dat & 0xFFU);

    LCD_ST7789_CS_HIGH;
    ST7789_LineSettle();
    LCD_ST7789_DCorRS_HIGH;
    ST7789_LineSettle();
    LCD_ST7789_CS_LOW;
    ST7789_LineSettle();
    (void)HAL_SPI_Transmit(&hspi2, param, 2U, 100U);
    ST7789_LineSettle();
    LCD_ST7789_CS_HIGH;
    ST7789_LineSettle();
}

/* 设置地址窗口：面板列=逻辑 y，面板行=逻辑 x */
static void ST7789_SetWindow(uint16_t col0, uint16_t row0,
                             uint16_t col1, uint16_t row1)
{
    ST7789_SendCmd(0x2AU);
    ST7789_SendData16(col0);
    ST7789_SendData16(col1);
    ST7789_SendCmd(0x2BU);
    ST7789_SendData16(row0);
    ST7789_SendData16(row1);
    ST7789_SendCmd(0x2CU);
}

/* 开始数据阶段：RAMWR 之后 CS 拉低、DC=1，连续写像素 */
static void ST7789_BeginData(void)
{
    LCD_ST7789_DCorRS_HIGH;
    ST7789_LineSettle();
    LCD_ST7789_CS_LOW;
    ST7789_LineSettle();
}

static void ST7789_EndData(void)
{
    ST7789_LineSettle();
    LCD_ST7789_CS_HIGH;
    ST7789_LineSettle();
}

/* 按面板列优先顺序填充转置缓冲：面板 (col=c, row=r) <- 逻辑 (x=r, y=c) */
static void FillTransposedRows(const U16 *pFrame, uint16_t width,
                               uint16_t rowStart, uint16_t rows,
                               uint16_t colStart, uint16_t cols)
{
    uint8_t *pOut = s_txBuffer;
    uint16_t r;
    uint16_t c;

    for (r = 0U; r < rows; r++)
    {
        for (c = 0U; c < cols; c++)
        {
            /* 面板 (column=colStart+c, row=rowStart+r) 对应
             * 显存下标 column*width + row，维持原有 XY 互换映射 */
            U16 color = pFrame[(uint32_t)(colStart + c) * width + (rowStart + r)];
            *pOut++ = (uint8_t)(color >> 8);
            *pOut++ = (uint8_t)(color & 0xFFU);
        }
    }
}

/* 降低 SPI2 引脚驱动强度：杜邦线无阻抗匹配，VERY_HIGH 边沿会振铃产生随机错位 */
static void ST7789_TuneSpiGpioSpeed(void)
{
    GPIO_InitTypeDef gpio;
    uint32_t speed;

    switch (DISPLAY_SPI_GPIO_SPEED)
    {
    case 0U:  speed = GPIO_SPEED_FREQ_LOW;    break;
    case 1U:  speed = GPIO_SPEED_FREQ_MEDIUM; break;
    case 2U:  speed = GPIO_SPEED_FREQ_HIGH;   break;
    case 3U:  speed = GPIO_SPEED_FREQ_VERY_HIGH; break;
    default:  speed = GPIO_SPEED_FREQ_HIGH;   break;
    }

    gpio.Pin       = GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = speed;
    gpio.Alternate = GPIO_AF5_SPI2;
    HAL_GPIO_Init(GPIOB, &gpio);
}

void DISPLAY_Drv_Init(void)
{
    /* 必须在屏幕初始化前降速：初始化命令也走 SPI2 */
    SPI2_Init_Set_Prescaler(ST7789_GetPrescaler(DISPLAY_SPI_PRESCALER_DIV));
    ST7789_TuneSpiGpioSpeed();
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

    for (rowStart = 0U; rowStart < height; rowStart += DISPLAY_FLUSH_SYNC_ROWS)
    {
        uint16_t rows = height - rowStart;
        if (rows > DISPLAY_FLUSH_SYNC_ROWS)
        {
            rows = DISPLAY_FLUSH_SYNC_ROWS;
        }

        /* 每块重设窗口：逻辑 x=面板 row，逻辑 y=面板 column */
        ST7789_SetWindow(0U, rowStart,
                         (uint16_t)(width - 1U), (uint16_t)(rowStart + rows - 1U));
        FillTransposedRows(pSrc, width, rowStart, rows, 0U, width);
        ST7789_BeginData();
        (void)HAL_SPI_Transmit(&hspi2, s_txBuffer,
                               (uint16_t)(rows * width * 2U), 100U);
        ST7789_EndData();
    }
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
    for (row = x0; row <= x1; row += DISPLAY_FLUSH_SYNC_ROWS)
    {
        uint16_t rows = (uint16_t)(x1 - row + 1U);
        uint16_t cols = (uint16_t)(y1 - y0 + 1U);

        if (rows > DISPLAY_FLUSH_SYNC_ROWS)
        {
            rows = DISPLAY_FLUSH_SYNC_ROWS;
        }

        ST7789_SetWindow(y0, row, y1, (uint16_t)(row + rows - 1U));
        FillTransposedRows(pSrc, width, row, rows, y0, cols);
        ST7789_BeginData();
        (void)HAL_SPI_Transmit(&hspi2, s_txBuffer,
                               (uint16_t)(rows * cols * 2U), 100U);
        ST7789_EndData();
    }
}

void DISPLAY_Drv_DisplayOff(void)
{
    ST7789_LCD_DisplayOff();
}

#endif /* DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7789 */
