#ifndef APPDISPLAY_CONFIG_H
#define APPDISPLAY_CONFIG_H

/*
 * 应用层显示框架统一配置入口。
 *
 * 注意与 Display_Config.h 的区别：
 *   - Display_Config.h  : 选择物理屏幕（ST7789 / ST7785），属于硬件显示层
 *   - AppDisplay_Config.h: 选择应用显示框架（emWin / LVGL），属于应用中间层
 *
 * 更换 UI 框架时只需要修改 APP_DISPLAY_SELECT，app.c / 页面管理器骨架无需改动。
 */

#define APP_DISPLAY_EMWIN  0U   /* 当前默认：SEGGER emWin */
#define APP_DISPLAY_LVGL   1U   /* 预留：LVGL，当前仅提供编译通过的空适配层 */

#ifndef APP_DISPLAY_SELECT
#define APP_DISPLAY_SELECT APP_DISPLAY_EMWIN
#endif

#if (APP_DISPLAY_SELECT != APP_DISPLAY_EMWIN) && (APP_DISPLAY_SELECT != APP_DISPLAY_LVGL)
#error "APP_DISPLAY_SELECT is invalid"
#endif

/*
 * 外部字库（FontStore / W25Q128）开关。
 * 1 = GUI 初始化后创建 XBF 字库并按需写入 W25Q128；
 * 0 = 不初始化外部字库（不使用中文 XBF 时设 0 可省去 OCTOSPI 初始化）。
 */
#ifndef APP_FONT_STORE_ENABLE
#define APP_FONT_STORE_ENABLE 1
#endif

#endif /* APPDISPLAY_CONFIG_H */
