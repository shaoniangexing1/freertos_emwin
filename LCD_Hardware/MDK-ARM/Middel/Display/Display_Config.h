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
#define DISPLAY_FLUSH_ROWS        16U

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
