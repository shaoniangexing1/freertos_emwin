#ifndef DISPLAY_CONFIG_H
#define DISPLAY_CONFIG_H

/*
 * 屏幕统一配置入口。
 * 更换屏幕时只改 DISPLAY_DRIVER_SELECT，业务层与 emWin 配置无需改动。
 */

#define DISPLAY_DRV_ST7789  0U   /* 240x240 RGB565 SPI 彩屏 */
#define DISPLAY_DRV_ST7785  1U   /* 128x64 单色 SPI 屏 */

#ifndef DISPLAY_DRIVER_SELECT
#define DISPLAY_DRIVER_SELECT DISPLAY_DRV_ST7789
#endif

#if (DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7789)

#define DISPLAY_WIDTH             240U
#define DISPLAY_HEIGHT            240U
#define DISPLAY_BPP               16U
#define DISPLAY_PIXEL_BYTES       2U
#define DISPLAY_GUI_DRIVER_NAME   GUIDRV_ST7789_API
#define DISPLAY_GUI_COLOR_MODE    GUICC_565

/*
 * ===== 杜邦线信号完整性相关配置 =====
 *
 * DISPLAY_SPI_PRESCALER_DIV : SPI2 时钟分频（相对 SPI2 内核时钟 125MHz）
 *   4  -> 31.25MHz  短排线/焊接，信号好时可用
 *   8  -> 15.625MHz 默认，普通杜邦线推荐值
 *   16 ->  7.8125MHz 长杜邦线/仍有雪花时改用此值
 *   页面切换雪花绝大多数是速率过高导致，优先调大此值。
 *
 * DISPLAY_FLUSH_SYNC_ROWS : 每刷新多少行重新下发一次地址窗口
 *   中途若出现字节错位，重下发地址可把错误限制在一块内，
 *   避免整屏后续数据全部错位形成雪花。
 *
 * DISPLAY_CS_SETUP_NOP : CS/DC 翻转后到 SCK 首个边沿之间的空指令数
 *   给杜邦线慢边沿留出建立时间，8~16 比较合适。
 */
#define DISPLAY_SPI_PRESCALER_DIV   16U
#define DISPLAY_FLUSH_SYNC_ROWS     16U
#define DISPLAY_CS_SETUP_NOP        24U
/* SPI 引脚驱动强度：0=LOW 1=MEDIUM 2=HIGH 3=VERY_HIGH
 * 杜邦线建议 2(HIGH)；极短排线可设 3(VERY_HIGH) 换取更快边沿 */
#define DISPLAY_SPI_GPIO_SPEED      2U
#define DISPLAY_FLUSH_ROWS          DISPLAY_FLUSH_SYNC_ROWS

#elif (DISPLAY_DRIVER_SELECT == DISPLAY_DRV_ST7785)

#define DISPLAY_WIDTH             128U
#define DISPLAY_HEIGHT            64U
#define DISPLAY_BPP               1U
#define DISPLAY_PIXEL_BYTES       1U
#define DISPLAY_GUI_DRIVER_NAME   GUIDRV_Template_API
#define DISPLAY_GUI_COLOR_MODE    GUICC_1
#define DISPLAY_FLUSH_ROWS        8U

#else
#error "DISPLAY_DRIVER_SELECT is invalid"
#endif

/* 兼容旧代码中的屏幕选择宏，旧代码无需立即修改 */
#define COM_LCD_BSP_ST7789        DISPLAY_DRV_ST7789
#define COM_LCD_BSP_ST7785        DISPLAY_DRV_ST7785
#define LCD_SELECT                DISPLAY_DRIVER_SELECT

#endif /* DISPLAY_CONFIG_H */
